// flx-depth: runs a depth model on a picture and writes the scene's depth map.
//
//   flx-depth --model model.onnx --image frame.ppm --out depth.pgm [--long-side 1036] [--tokens 2500] [--cpu]
//
// A program of its own, apart from the app: it is the only part that loads
// ONNX Runtime and DirectML, and a model that fails, or a graphics driver
// that fails under it, takes this program down and not the app.
//
// The picture is a binary PPM (P6, 8 bits) of the upright uncropped frame in
// sRGB. The map is a binary PGM (P5, 16 bits, most significant byte first)
// of the same size: inverse depth, 0 at infinity and 65535 at the nearest
// point (engine/DepthMap.h). On standard output, a line each:
//   provider DirectML | CPU
//   model <width> <height>         the size the model saw the picture at
//   nearest_metres <metres>        the distance of the value 65535, as the model judges it
//   seconds <load> <run> <map>
// A failure writes what failed to standard error and returns 1.
//
// The model is MoGe-2 (Wang et al., MIT licence) as its authors exported it
// to ONNX: inputs `image` (1 x 3 x height x width, RGB 0..1, each side a
// multiple of 14) and `num_tokens`; outputs `points` (the scene's point at
// each pixel), `mask` (where there is a surface) and `metric_scale`.

#include "DepthPipeline.h"

#include <onnxruntime_cxx_api.h>
#ifdef _WIN32
#include <dml_provider_factory.h>
#endif

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

using Path = std::filesystem::path;

struct Picture {
    int width = 0, height = 0;
    std::vector<uint8_t> rgb;
};

// The next number of a PPM's header, past blanks and comments.
int headerNumber(std::istream &in)
{
    for (;;) {
        const int c = in.peek();
        if (c == '#') {
            std::string comment;
            std::getline(in, comment);
        } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            in.get();
        } else {
            break;
        }
    }
    int value = 0;
    if (!(in >> value))
        throw std::runtime_error("the picture is not a PPM");
    return value;
}

Picture readPicture(const Path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("the picture cannot be opened");
    char magic[2] = {};
    in.read(magic, 2);
    if (magic[0] != 'P' || magic[1] != '6')
        throw std::runtime_error("the picture is not a binary PPM (P6)");
    Picture picture;
    picture.width = headerNumber(in);
    picture.height = headerNumber(in);
    const int most = headerNumber(in);
    in.get();   // the one blank before the pixels
    if (picture.width < 16 || picture.height < 16 || picture.width > 32768 || picture.height > 32768 || most != 255)
        throw std::runtime_error("the picture must be 8-bit and between 16 and 32768 pixels a side");
    picture.rgb.resize(size_t(picture.width) * picture.height * 3);
    in.read(reinterpret_cast<char *>(picture.rgb.data()), std::streamsize(picture.rgb.size()));
    if (size_t(in.gcount()) != picture.rgb.size())
        throw std::runtime_error("the picture is cut short");
    return picture;
}

// The map as 16-bit values over its nearest one; returns that one's distance in metres.
double writeMap(const Path &path, const depthmap::Map &map)
{
    const float nearest = *std::max_element(map.inverse.begin(), map.inverse.end());
    if (!(nearest > 0))
        throw std::runtime_error("the model found no surface in this picture");
    std::vector<uint8_t> bytes(map.inverse.size() * 2);
    for (size_t i = 0; i < map.inverse.size(); ++i) {
        const long value = std::clamp(std::lround(double(map.inverse[i]) / nearest * 65535), 0L, 65535L);
        bytes[2 * i] = uint8_t(value >> 8);
        bytes[2 * i + 1] = uint8_t(value & 255);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "P5\n" << map.width << ' ' << map.height << "\n65535\n";
    out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    out.close();
    if (!out)
        throw std::runtime_error("the map cannot be written");
    return 1.0 / nearest;
}

double since(std::chrono::steady_clock::time_point then)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count();
}

struct Options {
    Path model, image, out;
    int longSide = 1036;
    int64_t tokens = 2500;
    bool cpu = false;
};

// A session on the graphics card through DirectML where there is one, else on the processor.
Ort::Session openModel(Ort::Env &env, const Options &options, std::string &provider)
{
#ifdef _WIN32
    if (!options.cpu) {
        try {
            Ort::SessionOptions onCard;
            // DirectML needs both: no memory pattern, one operator at a time
            onCard.DisableMemPattern();
            onCard.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
            onCard.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(onCard, 0));
            Ort::Session session(env, options.model.c_str(), onCard);
            provider = "DirectML";
            return session;
        } catch (const std::exception &e) {
            std::cerr << "DirectML: " << e.what() << "; running on the processor instead" << std::endl;
        }
    }
#endif
    Ort::SessionOptions onProcessor;
    onProcessor.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    provider = "CPU";
    return Ort::Session(env, options.model.c_str(), onProcessor);
}

// The model's reading of `picture`.
depthmap::ModelOutput run(Ort::Session &session, const Picture &picture, const Options &options)
{
    depthmap::ModelOutput made;
    depthmap::modelSize(picture.width, picture.height, options.longSide, made.width, made.height);
    const size_t pixels = size_t(made.width) * made.height;
    std::vector<float> full(picture.rgb.size());
    for (size_t i = 0; i < full.size(); ++i) full[i] = picture.rgb[i] / 255.0f;
    const std::vector<float> seen = depthmap::resize(full, picture.width, picture.height, 3, made.width, made.height, depthmap::areaTaps);
    full = {};
    std::vector<float> planes(3 * pixels);
    for (size_t i = 0; i < pixels; ++i)
        for (int c = 0; c < 3; ++c)
            planes[c * pixels + i] = seen[3 * i + c];

    const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t shape[4] = {1, 3, made.height, made.width};
    int64_t tokens = options.tokens;
    Ort::Value inputs[2] = {Ort::Value::CreateTensor<float>(memory, planes.data(), planes.size(), shape, 4),
                            Ort::Value::CreateTensor<int64_t>(memory, &tokens, 1, nullptr, 0)};
    const char *inputNames[2] = {"image", "num_tokens"};
    const char *outputNames[3] = {"points", "mask", "metric_scale"};
    std::vector<Ort::Value> outputs = session.Run(Ort::RunOptions{nullptr}, inputNames, inputs, 2, outputNames, 3);

    const auto values = [](Ort::Value &value, std::vector<int64_t> &dims) {
        const auto info = value.GetTensorTypeAndShapeInfo();
        if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
            throw std::runtime_error("the model's outputs are not 32-bit floats");
        dims = info.GetShape();
        return value.GetTensorData<float>();
    };
    std::vector<int64_t> dims;
    const float *points = values(outputs[0], dims);
    // the points as (height, width, 3) or (3, height, width), with or without a leading 1
    if (!dims.empty() && dims.front() == 1 && dims.size() == 4) dims.erase(dims.begin());
    if (dims.size() != 3)
        throw std::runtime_error("the model's points do not have three dimensions");
    made.z.resize(pixels);
    if (dims[2] == 3 && dims[0] == made.height && dims[1] == made.width) {
        for (size_t i = 0; i < pixels; ++i) made.z[i] = points[3 * i + 2];
    } else if (dims[0] == 3 && dims[1] == made.height && dims[2] == made.width) {
        std::copy_n(points + 2 * pixels, pixels, made.z.begin());
    } else {
        throw std::runtime_error("the model's points are not the size of its input");
    }
    const float *mask = values(outputs[1], dims);
    size_t count = 1;
    for (int64_t d : dims) count *= size_t(d);
    if (count != pixels)
        throw std::runtime_error("the model's mask is not the size of its input");
    made.mask.assign(mask, mask + pixels);
    const float *scale = values(outputs[2], dims);
    made.metricScale = scale[0];
    if (!std::isfinite(made.metricScale) || made.metricScale <= 0)
        made.metricScale = 1;
    return made;
}

int work(const Options &options)
{
    const Picture picture = readPicture(options.image);
    Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "flx-depth");
    auto clock = std::chrono::steady_clock::now();
    std::string provider;
    Ort::Session session = openModel(env, options, provider);
    const double loading = since(clock);
    std::cout << "provider " << provider << std::endl;

    clock = std::chrono::steady_clock::now();
    const depthmap::ModelOutput model = run(session, picture, options);
    const double running = since(clock);
    std::cout << "model " << model.width << ' ' << model.height << std::endl;

    clock = std::chrono::steady_clock::now();
    const depthmap::Map map = depthmap::toMap(model, picture.rgb, picture.width, picture.height);
    const double nearest = writeMap(options.out, map);
    char line[160];
    std::snprintf(line, sizeof line, "nearest_metres %.4f\nseconds %.2f %.2f %.2f", nearest, loading, running, since(clock));
    std::cout << line << std::endl;
    return 0;
}

template <typename Char>
int start(int argc, Char **argv)
{
    Options options;
    const auto is = [&](int i, const char *name) {
        const std::basic_string<Char> argument = argv[i];
        return argument == std::basic_string<Char>(name, name + std::strlen(name));
    };
    try {
        for (int i = 1; i < argc; ++i) {
            if (is(i, "--cpu")) {
                options.cpu = true;
            } else if (i + 1 >= argc) {
                throw std::runtime_error("flx-depth --model model.onnx --image frame.ppm --out depth.pgm [--long-side 1036] [--tokens 2500] [--cpu]");
            } else if (is(i, "--model")) {
                options.model = Path(argv[++i]);
            } else if (is(i, "--image")) {
                options.image = Path(argv[++i]);
            } else if (is(i, "--out")) {
                options.out = Path(argv[++i]);
            } else if (is(i, "--long-side")) {
                options.longSide = std::stoi(std::basic_string<Char>(argv[++i]));
            } else if (is(i, "--tokens")) {
                options.tokens = std::stoll(std::basic_string<Char>(argv[++i]));
            } else {
                throw std::runtime_error("an option flx-depth does not know");
            }
        }
        if (options.model.empty() || options.image.empty() || options.out.empty())
            throw std::runtime_error("flx-depth --model model.onnx --image frame.ppm --out depth.pgm [--long-side 1036] [--tokens 2500] [--cpu]");
        if (options.longSide < 140 || options.longSide > 4096 || options.tokens < 1)
            throw std::runtime_error("--long-side must lie between 140 and 4096");
        return work(options);
    } catch (const std::exception &e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    return start(argc, argv);
}
#else
int main(int argc, char **argv)
{
    return start(argc, argv);
}
#endif
