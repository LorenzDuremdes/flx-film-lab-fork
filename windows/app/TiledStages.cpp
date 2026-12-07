#include "TiledStages.h"

#include "Filters.h"
#include "GpuError.h"
#include "GpuGraph.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <cstring>

namespace {

enum class Stage { Bokeh, Diffraction, Character, Finish };

int haloFor(Stage stage, const RenderSetup &s)
{
    if (stage == Stage::Bokeh) {
        const LensBlock &l = s.lens;
        const double squeeze = std::sqrt(double(l.profile.w));
        const double stretch = std::max(squeeze, 1 / squeeze);
        const double radius = l.aperture.x;
        if (s.atlas) {
            const double bokeh = std::max(double(l.character.y), 0.01);
            const double reach = std::max({double(l.character.z), radius, radius / bokeh}) * stretch;
            return int(std::ceil(reach)) + 256; // two texels of the deepest ray prefilter
        }
        return int(std::ceil(radius * std::max(stretch * (1 + 0.25 * l.profile.z),
                                               l.effects.x > 0 ? 2.0 : 1.0))) + 64;
    }
    if (stage == Stage::Diffraction) {
        // Adaptive spikes also read the original clipped cores, their centroid,
        // and the pyramid of scaled lamp energy before the final gather.
        return int(std::ceil(s.lensDiffractionReach)) + (s.lensDiffraction.star.x > 1.5f ? 1024 :
                                                        s.lensDiffraction.star.x > 0.5f ? 256 : 0);
    }
    if (stage == Stage::Character) {
        const LensCharacterBlock &c = s.lensCharacter;
        double shift = 0;
        for (int i = 0; i < int(c.geometry.z); ++i) {
            const double scale = 1 + double(c.gains.x) * c.nodes[i].y;
            if (scale <= 0)
                return int(std::ceil(2 * c.geometry.x));
            shift = std::max(shift, std::abs(c.geometry.y / scale - 1) +
                                 std::abs(c.gains.y * c.geometry.y) *
                                 std::max(std::abs(c.nodes[i].z), std::abs(c.nodes[i].w)));
        }
        // Glare and the warp both read the same input.
        return int(std::ceil(std::max(shift * c.geometry.x + 2, c.gains.z > 0 ? double(c.geometry.w) + 64 : 0.0)));
    }
    const auto blur = [](float sigma) { return sigma < 0.3f ? 0 : int(gaussianTaps(sigma).size() / 2); };
    const EffectsParams &e = s.effects;
    return std::max({(e.bloom ? blur(e.bloomSigma) : 0) + (e.haze > 0 ? blur(e.hazeSigma) : 0),
                     e.glow ? blur(e.glowSigma) : 0, e.halation ? blur(e.halationSigma) : 0});
}

class TileGraph : public GpuGraph
{
public:
    using GpuGraph::GpuGraph;

    std::vector<float> render(Stage stage, const RenderSetup &s, const QRect &box, int stride,
                              const std::vector<float> &src, const std::vector<float> *original)
    {
        beginLayout();
        m_passSize = box.size();
        const auto uploadBox = [&](const std::vector<float> &pixels) {
            std::vector<float> rows(size_t(box.width()) * box.height() * 4);
            for (int y = 0; y < box.height(); ++y)
                std::memcpy(rows.data() + size_t(y) * box.width() * 4,
                            pixels.data() + (size_t(box.y() + y) * stride + box.x()) * 4, size_t(box.width()) * 16);
            auto *t = texture(QRhiTexture::RGBA32F, box.size(), true);
            upload(t, rows.data(), rows.size() * sizeof(float));
            return t;
        };
        QRhiTexture *source = uploadBox(src);
        LensBlock lens = s.lens;
        lens.frame.z = float(box.x());
        lens.frame.w = float(box.y());
        QRhiTexture *result = nullptr;
        switch (stage) {
        case Stage::Bokeh:
            result = lensBokeh(s, lens, source, texture(QRhiTexture::RGBA32F, box.size(), true));
            break;
        case Stage::Diffraction:
            result = lensDiffraction(s, lens, source, original ? uploadBox(*original) : source);
            break;
        case Stage::Character:
            result = lensCharacter(s, lens, source);
            break;
        case Stage::Finish:
            result = s.effects.active() ? applyEffects(source, s.effects, qint64(s.width) * s.height > 12'000'000 ?
                                                      QRhiTexture::RGBA16F : QRhiTexture::RGBA32F) : source;
            applyPrintCurves(result, s);
            break;
        }
        endLayout();
        QRhiReadbackResult readback;
        run({{result, &readback}});
        return floats(readback, result);
    }
};

std::vector<float> renderStage(QRhi *rhi, Stage stage, const RenderSetup &s, QSize size,
                               const std::vector<float> &src, const std::vector<float> *original, qint64 budget, int tileEdge,
                               const std::function<void(double)> &progress = {})
{
    // Reserve space for previous layouts, uploads and readback, in addition to
    // this stage's live textures. An allocation error is retried on a smaller tile.
    const int bytesPerPixel = stage == Stage::Diffraction || stage == Stage::Finish ? 224 : 128;
    const qint64 pixels = std::max<qint64>(1, budget / bytesPerPixel);
    const int limit = rhi->resourceLimit(QRhi::TextureSizeMax);
    const int halo = haloFor(stage, s);
    const int align = stage == Stage::Finish ? 1 : 128;
    const QRect frame(QPoint(), size);
    std::vector<float> out(src.size());
    auto graph = std::make_unique<TileGraph>(rhi);
    const auto draw = [&](auto &&self, const QRect &tile) -> void {
        QRect box = tile.adjusted(-halo, -halo, halo, halo).intersected(frame);
        box.setLeft(box.left() / align * align);
        box.setTop(box.top() / align * align);
        const bool fits = qint64(box.width()) * box.height() <= pixels && box.width() <= limit && box.height() <= limit;
        if (fits) {
            try {
                auto data = graph->render(stage, s, box, size.width(), src, original);
                for (int y = 0; y < tile.height(); ++y) {
                    const size_t from = size_t(tile.y() - box.y() + y) * box.width() + tile.x() - box.x();
                    const size_t to = size_t(tile.y() + y) * size.width() + tile.x();
                    std::memcpy(out.data() + to * 4, data.data() + from * 4, size_t(tile.width()) * 16);
                }
                return;
            } catch (const GpuError &) {
                if (tile.size() == QSize(1, 1) || rhi->isDeviceLost())
                    throw;
                graph.reset();
                graph = std::make_unique<TileGraph>(rhi);
            }
        }
        if (tile.size() == QSize(1, 1))
            throw GpuError("The GPU cannot hold the input neighbourhood of one pixel of this stage.");
        QRect first = tile, second = tile;
        if (tile.width() >= tile.height()) {
            first.setWidth(tile.width() / 2);
            second.setLeft(first.right() + 1);
        } else {
            first.setHeight(tile.height() / 2);
            second.setTop(first.bottom() + 1);
        }
        self(self, first);
        self(self, second);
    };
    const int tiles = ((size.width() + tileEdge - 1) / tileEdge) * ((size.height() + tileEdge - 1) / tileEdge);
    int done = 0;
    for (int y = 0; y < size.height(); y += tileEdge)
        for (int x = 0; x < size.width(); x += tileEdge) {
            draw(draw, QRect(x, y, std::min(tileEdge, size.width() - x), std::min(tileEdge, size.height() - y)));
            if (progress)
                progress(double(++done) / std::max(tiles, 1));
        }
    // this stage's textures let go before the next stage makes its own
    graph.reset();
    flushGpuReleases(rhi);
    return out;
}

} // namespace

Dump renderTiledLens(QRhi *rhi, const Dump &frame, const RenderSetup &s, qint64 budget, int tileEdge,
                     const StageProgress &progress)
{
    const QSize size(frame.width, frame.height);
    // each stage an equal share of the progress
    const int stages = 1 + int(s.lensDiffractionActive) + int(s.lensCharacterActive);
    int stage = 0;
    const auto share = [&]() -> std::function<void(double)> {
        if (!progress)
            return {};
        const int at = stage++;
        return [&progress, at, stages](double done) { progress((at + done) / stages); };
    };
    Dump out{frame.width, frame.height, frame.channels, {}, {}};
    out.floats = renderStage(rhi, Stage::Bokeh, s, size, frame.floats, nullptr, budget, tileEdge, share());
    if (s.lensDiffractionActive)
        out.floats = renderStage(rhi, Stage::Diffraction, s, size, out.floats,
                                 s.lensDiffraction.star.x > 0.5f ? &frame.floats : nullptr, budget, tileEdge, share());
    if (s.lensCharacterActive)
        out.floats = renderStage(rhi, Stage::Character, s, size, out.floats, nullptr, budget, tileEdge, share());
    return out;
}

void finishTiledPrint(QRhi *rhi, std::vector<float> &print, QSize size, const RenderSetup &s, qint64 budget,
                      int tileEdge, const StageProgress &progress)
{
    if (s.effects.active() || !s.printCurves.empty())
        print = renderStage(rhi, Stage::Finish, s, size, print, nullptr, budget, tileEdge, progress);
}
