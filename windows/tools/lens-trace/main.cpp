// flxlens-trace: the optical profile generator in C++ (engine/LensTracer),
// checked against the profiles tools/optics/generate.py wrote.
//
//   flxlens-trace [--designs FILE] [--profiles DIR] [--output DIR] [--check]
//                 [--threads N] [DESIGN_ID ...]
//
// --designs   the prescriptions (default tools/optics/designs.json)
// --manifest  the SHA-256 of each traced lens's atlas, as generate.py wrote it
//             (default tools/optics/atlas-manifest.json)
// --check     regenerate each design and require the manifest's SHA-256;
//             exit 1 on any difference
// --output    write the regenerated profiles to this directory
// --threads   threads per lens (default: every core)
// Without design IDs every design in the file is traced.

#include "LensTracer.h"

#include <QByteArray>
#include <QCryptographicHash>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {
std::string readAll(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}
}

int main(int argc, char **argv)
{
    std::filesystem::path designsPath = "tools/optics/designs.json";
    std::filesystem::path manifestPath = "tools/optics/atlas-manifest.json";
    std::filesystem::path output;
    bool check = false;
    int threads = 0;
    std::vector<std::string> only;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", arg.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (arg == "--designs") designsPath = value();
        else if (arg == "--manifest") manifestPath = value();
        else if (arg == "--output") output = value();
        else if (arg == "--threads") threads = std::stoi(value());
        else if (arg == "--check") check = true;
        else if (arg.rfind("--", 0) == 0) { std::fprintf(stderr, "unknown option %s\n", arg.c_str()); return 2; }
        else only.push_back(arg);
    }
    if (!check && output.empty()) {
        std::fprintf(stderr, "flxlens-trace: give --check, --output DIR or both\n");
        return 2;
    }
    try {
        const auto all = lenstrace::designs(readAll(designsPath));
        lenstrace::Json manifest;
        if (check) manifest = lenstrace::parse(readAll(manifestPath));
        if (!output.empty()) std::filesystem::create_directories(output);
        int failures = 0, done = 0;
        double totalSeconds = 0;
        for (const auto &[id, design] : all) {
            if (!only.empty() && std::find(only.begin(), only.end(), id) == only.end()) continue;
            const auto start = std::chrono::steady_clock::now();
            const std::string bytes = lenstrace::generate(design, threads);
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            totalSeconds += seconds;
            ++done;
            std::string verdict;
            if (check) {
                const QByteArray digest =
                    QCryptographicHash::hash(QByteArray::fromStdString(bytes), QCryptographicHash::Sha256).toHex();
                const lenstrace::Json *expected = manifest.find(id);
                if (expected && expected->text == digest.toStdString()) {
                    verdict = "identical";
                } else {
                    verdict = "DIFFERS: SHA-256 " + digest.toStdString() + ", manifest " +
                              (expected ? expected->text : std::string("has no entry"));
                    ++failures;
                }
            }
            if (!output.empty()) {
                std::ofstream out(output / (id + ".flxpsf"), std::ios::binary);
                out << bytes;
                if (!out) throw std::runtime_error("cannot write " + (output / (id + ".flxpsf")).string());
            }
            std::printf("%-28s %7.2f s  %9zu bytes  %s\n", id.c_str(), seconds, bytes.size(), verdict.c_str());
            std::fflush(stdout);
        }
        if (only.size() && done != int(only.size())) {
            std::fprintf(stderr, "flxlens-trace: some design IDs are not in %s\n", designsPath.string().c_str());
            return 2;
        }
        std::printf("%d profile(s) in %.2f s%s\n", done, totalSeconds,
                    check ? (failures ? (", " + std::to_string(failures) + " differ").c_str() : ", all as atlas-manifest.json")
                          : "");
        return failures ? 1 : 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "flxlens-trace: %s\n", error.what());
        return 1;
    }
}
