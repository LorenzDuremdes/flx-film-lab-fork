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
        // Drawn in depth slices, the blur's passes read further around a
        // pixel than the gather alone (SliceReach::margin). A tile made with
        // less could draw the blur beside its edges from too few points.
        const SliceReach spread = sliceReach(s, l);
        int gather = int(std::ceil(radius * std::max(stretch * (1 + 0.25 * l.profile.z),
                                                     l.effects.x > 0 ? 2.0 : 1.0))) + 64;
        if (s.atlas) {
            const double bokeh = std::max(double(l.character.y), 0.01);
            const double reach = std::max({double(l.character.z), radius, radius / bokeh}) * stretch;
            gather = int(std::ceil(reach)) + 256; // two texels of the deepest ray prefilter
        }
        return spread.slices ? spread.margin(gather) : gather;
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

// One stage over the whole frame, a tile of its grid at a time, so that what
// asks for it can stop between tiles or let other work at the GPU.
class StageRun
{
public:
    StageRun(QRhi *rhi, Stage stage, const RenderSetup &s, QSize size, const std::vector<float> &src,
             const std::vector<float> *original, qint64 budget, int tileEdge)
        : m_rhi(rhi), m_stage(stage), m_s(s), m_size(size), m_src(src), m_original(original), m_out(src.size()),
          m_graph(std::make_unique<TileGraph>(rhi))
    {
        // Reserve space for previous layouts, uploads and readback, in addition to
        // this stage's live textures. An allocation error is retried on a smaller tile.
        const int bytesPerPixel = stage == Stage::Diffraction || stage == Stage::Finish ? 224 : 128;
        m_pixels = std::max<qint64>(1, budget / bytesPerPixel);
        m_limit = rhi->resourceLimit(QRhi::TextureSizeMax);
        m_halo = haloFor(stage, s);
        m_align = stage == Stage::Finish ? 1 : 128;
        const QSize tile = tileFor(size, tileEdge);
        for (int y = 0; y < size.height(); y += tile.height())
            for (int x = 0; x < size.width(); x += tile.width())
                m_tiles.emplace_back(x, y, std::min(tile.width(), size.width() - x),
                                     std::min(tile.height(), size.height() - y));
    }

    bool done() const { return m_next >= m_tiles.size(); }
    double fraction() const { return double(m_next) / double(std::max<size_t>(m_tiles.size(), 1)); }
    // the next tile of the grid
    void step()
    {
        if (!done())
            draw(m_tiles[m_next++]);
    }
    // the stage's frame, once done; its textures let go before the next stage makes its own
    std::vector<float> finish()
    {
        m_graph.reset();
        flushGpuReleases(m_rhi);
        return std::move(m_out);
    }

private:
    // The grid's tile. A tile is made from a box that reaches the halo around
    // it, so with a halo wider than half a tile most of every box is halo:
    // a blur of 927 px drawn in depth slices has a halo of 2951 px, and each
    // 1536 px tile of a 40 MP frame was made from nearly the whole frame,
    // 47 times over (86 s where the frame at once takes about 2 s). The tile
    // is then the one whose boxes come to the fewest pixels in all, among
    // those whose box the budget holds: larger, and as wide or as high as the
    // frame where the halo passes its edges anyway. A smaller halo keeps the
    // tile asked for, and with it short steps between which other work runs.
    QSize tileFor(QSize frame, int tileEdge) const
    {
        const QSize asked(tileEdge, tileEdge);
        if (2 * m_halo <= tileEdge)
            return asked;
        const auto edges = [](int whole) {
            std::vector<int> e;
            for (int v = 128; v < whole; v += 128)
                e.push_back(v);
            e.push_back(whole);
            return e;
        };
        const auto box = [this](int tile, int whole) { return std::min(tile + 2 * m_halo + m_align, whole); };
        QSize best = asked;
        double least = -1;
        for (int h : edges(frame.height()))
            for (int w : edges(frame.width())) {
                const qint64 bw = box(w, frame.width()), bh = box(h, frame.height());
                if (bw * bh > m_pixels || bw > m_limit || bh > m_limit)
                    continue;
                const double tiles = std::ceil(double(frame.width()) / w) * std::ceil(double(frame.height()) / h);
                const double all = tiles * double(bw) * double(bh);
                if (least < 0 || all < least) {
                    least = all;
                    best = QSize(w, h);
                }
            }
        return best;
    }

    void draw(const QRect &tile)
    {
        const QRect frame(QPoint(), m_size);
        QRect box = tile.adjusted(-m_halo, -m_halo, m_halo, m_halo).intersected(frame);
        box.setLeft(box.left() / m_align * m_align);
        box.setTop(box.top() / m_align * m_align);
        const bool fits = qint64(box.width()) * box.height() <= m_pixels && box.width() <= m_limit && box.height() <= m_limit;
        if (fits) {
            try {
                auto data = m_graph->render(m_stage, m_s, box, m_size.width(), m_src, m_original);
                for (int y = 0; y < tile.height(); ++y) {
                    const size_t from = size_t(tile.y() - box.y() + y) * box.width() + tile.x() - box.x();
                    const size_t to = size_t(tile.y() + y) * m_size.width() + tile.x();
                    std::memcpy(m_out.data() + to * 4, data.data() + from * 4, size_t(tile.width()) * 16);
                }
                return;
            } catch (const GpuError &) {
                if (tile.size() == QSize(1, 1) || m_rhi->isDeviceLost())
                    throw;
                m_graph.reset();
                m_graph = std::make_unique<TileGraph>(m_rhi);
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
        draw(first);
        draw(second);
    }

    QRhi *m_rhi;
    Stage m_stage;
    const RenderSetup &m_s;
    QSize m_size;
    const std::vector<float> &m_src;
    const std::vector<float> *m_original;
    std::vector<float> m_out;
    std::unique_ptr<TileGraph> m_graph;
    std::vector<QRect> m_tiles;
    size_t m_next = 0;
    qint64 m_pixels = 1;
    int m_limit = 0, m_halo = 0, m_align = 1;
};

std::vector<float> renderStage(QRhi *rhi, Stage stage, const RenderSetup &s, QSize size,
                               const std::vector<float> &src, const std::vector<float> *original, qint64 budget, int tileEdge,
                               const std::function<void(double)> &progress = {})
{
    StageRun run(rhi, stage, s, size, src, original, budget, tileEdge);
    while (!run.done()) {
        run.step();
        if (progress)
            progress(run.fraction());
    }
    return run.finish();
}

} // namespace

struct TiledLensJob::State {
    QRhi *rhi;
    const Dump &frame;
    RenderSetup setup;
    qint64 budget;
    int tileEdge;
    std::vector<Stage> stages;
    size_t stage = 0;
    std::vector<float> made;            // the last stage done, the next one's source
    std::unique_ptr<StageRun> run;
};

TiledLensJob::TiledLensJob(QRhi *rhi, const Dump &frame, const RenderSetup &setup, qint64 budget, int tileEdge)
    : d(new State{rhi, frame, setup, budget, tileEdge, {}, 0, {}, {}})
{
    d->stages.push_back(Stage::Bokeh);
    if (setup.lensDiffractionActive)
        d->stages.push_back(Stage::Diffraction);
    if (setup.lensCharacterActive)
        d->stages.push_back(Stage::Character);
}

TiledLensJob::~TiledLensJob()
{
    if (!d->run)
        return;
    // its textures go now, not at a later frame
    d->run.reset();
    try {
        flushGpuReleases(d->rhi);
    } catch (const std::exception &) {
    }
}

bool TiledLensJob::done() const
{
    return d->stage >= d->stages.size();
}

double TiledLensJob::fraction() const
{
    const double within = d->run ? d->run->fraction() : 0;
    return std::min(1.0, (double(d->stage) + within) / double(d->stages.size()));
}

bool TiledLensJob::advance()
{
    if (done())
        return true;
    if (!d->run) {
        const Stage stage = d->stages[d->stage];
        const QSize size(d->frame.width, d->frame.height);
        const std::vector<float> &source = d->stage == 0 ? d->frame.floats : d->made;
        const bool stars = stage == Stage::Diffraction && d->setup.lensDiffraction.star.x > 0.5f;
        d->run = std::make_unique<StageRun>(d->rhi, stage, d->setup, size, source, stars ? &d->frame.floats : nullptr,
                                            d->budget, d->tileEdge);
    }
    d->run->step();
    if (d->run->done()) {
        std::vector<float> made = d->run->finish();
        d->run.reset();
        d->made = std::move(made);
        ++d->stage;
    }
    return done();
}

Dump TiledLensJob::take()
{
    Dump out{d->frame.width, d->frame.height, d->frame.channels, {}, {}};
    out.floats = std::move(d->made);
    return out;
}

Dump renderTiledLens(QRhi *rhi, const Dump &frame, const RenderSetup &s, qint64 budget, int tileEdge,
                     const StageProgress &progress)
{
    TiledLensJob job(rhi, frame, s, budget, tileEdge);
    while (!job.advance())
        if (progress)
            progress(job.fraction());
    if (progress)
        progress(1);
    return job.take();
}

void finishTiledPrint(QRhi *rhi, std::vector<float> &print, QSize size, const RenderSetup &s, qint64 budget,
                      int tileEdge, const StageProgress &progress)
{
    if (s.effects.active() || !s.printCurves.empty())
        print = renderStage(rhi, Stage::Finish, s, size, print, nullptr, budget, tileEdge, progress);
}
