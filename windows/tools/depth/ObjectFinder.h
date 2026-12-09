#pragma once

// The object model behind an object mask's Find object strokes (FocusMask
// in engine/LensSimulation.h): SAM 2.1 (Ravi et al., Meta, Apache 2.0) as
// samexporter exports it to ONNX, an encoder that reads the picture once and
// a decoder that answers each stroke in a fraction of a second.
//
// Encoder: input `image` (1 x 3 x 1024 x 1024: the frame squeezed to a
// square, RGB 0..1 less ImageNet's mean over its deviation); outputs
// `high_res_feats_0`, `high_res_feats_1` and `image_embed`.
// Decoder: those three, `point_coords` (1 x N x 2, pixels of the 1024
// square), `point_labels` (1 x N: 1 on the object, 0 off it, 2 and 3 the
// corners of a box around it), `mask_input` (1 x 1 x 256 x 256) and
// `has_mask_input` (1); outputs `masks` (1 x 3 x 256 x 256, logits of three
// readings of the prompt: a part, the thing, the thing and what it is part
// of) and `iou_predictions` (1 x 3, how good the model thinks each is).

#include "DepthPipeline.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace objectfinder {

constexpr int kSide = 1024;      // the encoder's square
constexpr int kMaskSide = 256;   // the decoder's masks

// One point of a prompt, in fractions of the frame.
struct Point {
    double x = 0, y = 0;
    int label = 1;   // 1 on the object, 0 off it, 2 a box's top left, 3 its bottom right
};

// What the encoder read from the picture, kept for every stroke after.
struct Reading {
    std::vector<float> embed, feats0, feats1;
    std::vector<int64_t> embedShape, feats0Shape, feats1Shape;
    bool empty() const { return embed.empty(); }
};

// The encoder's input from an 8-bit RGB picture.
inline std::vector<float> encoderInput(const std::vector<uint8_t> &rgb, int width, int height)
{
    std::vector<float> full(rgb.size());
    for (size_t i = 0; i < full.size(); ++i)
        full[i] = rgb[i] / 255.0f;
    const std::vector<float> square = depthmap::resize(full, width, height, 3, kSide, kSide, depthmap::areaTaps);
    constexpr float mean[3] = {0.485f, 0.456f, 0.406f}, deviation[3] = {0.229f, 0.224f, 0.225f};
    const size_t pixels = size_t(kSide) * kSide;
    std::vector<float> planes(3 * pixels);
    for (size_t i = 0; i < pixels; ++i)
        for (int c = 0; c < 3; ++c)
            planes[c * pixels + i] = (square[3 * i + c] - mean[c]) / deviation[c];
    return planes;
}

inline std::vector<float> copyOut(Ort::Value &value, std::vector<int64_t> &shape)
{
    const auto info = value.GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
        throw std::runtime_error("the object model's outputs are not 32-bit floats");
    shape = info.GetShape();
    const float *data = value.GetTensorData<float>();
    return std::vector<float>(data, data + info.GetElementCount());
}

inline Reading read(Ort::Session &encoder, const std::vector<uint8_t> &rgb, int width, int height)
{
    std::vector<float> planes = encoderInput(rgb, width, height);
    const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t shape[4] = {1, 3, kSide, kSide};
    Ort::Value input = Ort::Value::CreateTensor<float>(memory, planes.data(), planes.size(), shape, 4);
    const char *inputNames[1] = {"image"};
    const char *outputNames[3] = {"high_res_feats_0", "high_res_feats_1", "image_embed"};
    std::vector<Ort::Value> outputs = encoder.Run(Ort::RunOptions{nullptr}, inputNames, &input, 1, outputNames, 3);
    Reading reading;
    reading.feats0 = copyOut(outputs[0], reading.feats0Shape);
    reading.feats1 = copyOut(outputs[1], reading.feats1Shape);
    reading.embed = copyOut(outputs[2], reading.embedShape);
    return reading;
}

// Which of the decoder's three readings the stroke meant: the one that
// takes in the points the brush went over, keeps within the box around the
// stroke, and the model trusts. A stroke over a shirt is the shirt, not the
// button under its middle nor the whole person, unless it went beyond the
// shirt.
inline int choose(const float *masks, const float *scores, int count, const std::vector<Point> &prompt)
{
    double boxX0 = 0, boxY0 = 0, boxX1 = 1, boxY1 = 1;
    for (const Point &p : prompt) {
        if (p.label == 2) { boxX0 = p.x; boxY0 = p.y; }
        if (p.label == 3) { boxX1 = p.x; boxY1 = p.y; }
    }
    // a tenth of the box's size beside it still counts as inside
    const double padX = 0.1 * (boxX1 - boxX0), padY = 0.1 * (boxY1 - boxY0);
    int best = 0;
    double bestScore = -1e9;
    for (int m = 0; m < count; ++m) {
        const float *mask = masks + size_t(m) * kMaskSide * kMaskSide;
        int on = 0, positives = 0;
        for (const Point &p : prompt) {
            if (p.label != 1)
                continue;
            ++positives;
            const int x = std::clamp(int(p.x * kMaskSide), 0, kMaskSide - 1), y = std::clamp(int(p.y * kMaskSide), 0, kMaskSide - 1);
            on += mask[size_t(y) * kMaskSide + x] > 0;
        }
        size_t area = 0, outside = 0;
        for (int y = 0; y < kMaskSide; ++y) {
            const double fy = (y + 0.5) / kMaskSide;
            for (int x = 0; x < kMaskSide; ++x) {
                if (mask[size_t(y) * kMaskSide + x] <= 0)
                    continue;
                ++area;
                const double fx = (x + 0.5) / kMaskSide;
                outside += fx < boxX0 - padX || fx > boxX1 + padX || fy < boxY0 - padY || fy > boxY1 + padY;
            }
        }
        if (area == 0)
            continue;
        const double score = 2.0 * on / std::max(positives, 1) - 1.5 * double(outside) / area + scores[m];
        if (score > bestScore) {
            bestScore = score;
            best = m;
        }
    }
    return best;
}

// The object the prompt points at, 0..1 at width x height of the frame.
inline std::vector<float> find(Ort::Session &decoder, Reading &reading, const std::vector<Point> &prompt, int width,
                               int height, double &score)
{
    if (reading.empty())
        throw std::runtime_error("no picture read yet");
    if (prompt.empty())
        throw std::runtime_error("an empty prompt");
    std::vector<float> coords, labels;
    for (const Point &p : prompt) {
        coords.push_back(float(std::clamp(p.x, 0.0, 1.0) * kSide));
        coords.push_back(float(std::clamp(p.y, 0.0, 1.0) * kSide));
        labels.push_back(float(p.label));
    }
    std::vector<float> maskInput(size_t(kMaskSide) * kMaskSide, 0.0f);
    float hasMask = 0;
    const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t n = int64_t(prompt.size());
    const int64_t coordShape[3] = {1, n, 2}, labelShape[2] = {1, n}, maskShape[4] = {1, 1, kMaskSide, kMaskSide};
    const int64_t hasShape[1] = {1};
    Ort::Value inputs[7] = {
        Ort::Value::CreateTensor<float>(memory, reading.embed.data(), reading.embed.size(), reading.embedShape.data(), reading.embedShape.size()),
        Ort::Value::CreateTensor<float>(memory, reading.feats0.data(), reading.feats0.size(), reading.feats0Shape.data(), reading.feats0Shape.size()),
        Ort::Value::CreateTensor<float>(memory, reading.feats1.data(), reading.feats1.size(), reading.feats1Shape.data(), reading.feats1Shape.size()),
        Ort::Value::CreateTensor<float>(memory, coords.data(), coords.size(), coordShape, 3),
        Ort::Value::CreateTensor<float>(memory, labels.data(), labels.size(), labelShape, 2),
        Ort::Value::CreateTensor<float>(memory, maskInput.data(), maskInput.size(), maskShape, 4),
        Ort::Value::CreateTensor<float>(memory, &hasMask, 1, hasShape, 1)};
    const char *inputNames[7] = {"image_embed", "high_res_feats_0", "high_res_feats_1", "point_coords",
                                 "point_labels", "mask_input", "has_mask_input"};
    const char *outputNames[2] = {"masks", "iou_predictions"};
    std::vector<Ort::Value> outputs = decoder.Run(Ort::RunOptions{nullptr}, inputNames, inputs, 7, outputNames, 2);
    std::vector<int64_t> masksShape, scoresShape;
    const std::vector<float> masks = copyOut(outputs[0], masksShape);
    const std::vector<float> scores = copyOut(outputs[1], scoresShape);
    if (masksShape.size() != 4 || masksShape[2] != kMaskSide || masksShape[3] != kMaskSide || masksShape[1] < 1)
        throw std::runtime_error("the object model's masks are not 256 x 256");
    const int count = int(masksShape[1]);
    const int chosen = choose(masks.data(), scores.data(), count, prompt);
    score = scores[size_t(chosen)];
    // The logits brought up linearly to the frame's size (the square was
    // the frame squeezed), then each pixel's chance of being the object.
    std::vector<float> logits(masks.begin() + ptrdiff_t(chosen) * kMaskSide * kMaskSide,
                              masks.begin() + ptrdiff_t(chosen + 1) * kMaskSide * kMaskSide);
    std::vector<float> made = depthmap::resize(logits, kMaskSide, kMaskSide, 1, width, height, depthmap::linearTaps);
    for (float &v : made)
        v = 1.0f / (1.0f + std::exp(-v));
    return made;
}

} // namespace objectfinder
