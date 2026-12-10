#pragma once

#include "Setup.h"

#include <QRect>
#include <rhi/qrhi.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// What the GPU stages share (the film renderer, Motion's frame pipeline): a
// layout of compute passes, laid out again for each setup and kept for the
// next where it asks for the same: the kernels, built once; buffers and small
// textures by their place in the order the layout makes them and their size;
// bindings by kernel and what they bind. A layout's uploads go with the next
// frame. And Glow's effects, which both lay on their finished picture.

// FLX_GPU_STATS: each texture of 10 MB or more as it is made, to see where
// the GPU's memory goes.
inline void noteTexture(const char *what, QSize size, QRhiTexture::Format format)
{
    static const bool on = qEnvironmentVariableIsSet("FLX_GPU_STATS");
    const int bytes = format == QRhiTexture::RGBA32F ? 16 : format == QRhiTexture::RGBA16F ? 8
        : format == QRhiTexture::R32F ? 4 : format == QRhiTexture::RGBA8 ? 4 : 4;
    const double mb = double(size.width()) * size.height() * bytes / 1e6;
    if (on && mb >= 10)
        std::fprintf(stderr, "texture %s %dx%d %.0f MB\n", what, size.width(), size.height(), mb);
}

// The blur drawn in depth slices (GpuGraph::lensBokeh): whether a setup draws
// it, how far it spreads, and how far around a pixel its passes read, so that
// a part of a frame or a tile is made with all that its pixels depend on.
struct SliceReach {
    bool slices = false;    // a depth map beside a focus shape: the blur is drawn in depth slices
    bool profile = false;   // through an optical profile, else the Custom Lens's disc
    double reach = 0;       // the blur's radius at full defocus, in pixels
    double slope = 0;       // the radius a unit of defocus adds near the focus: more than reach where
                            // Maximum radius stops an optical profile's blur before full defocus
    double spot = 0;        // the widest spot a point in focus has through a profile
    double squeeze = 1;     // the longer of an anamorphic blur's axes, in radii
    double widest = 0;      // the largest blur drawn: lens_near.comp's aperture.y
    double frame = 1;       // the whole frame's long edge, in pixels
    // the pixels around a pixel that its blur depends on, where the gather alone reads `gather`
    int margin(int gather) const;
};
SliceReach sliceReach(const RenderSetup &s, const LensBlock &lens);

class GpuGraph
{
public:
    explicit GpuGraph(QRhi *rhi);
    virtual ~GpuGraph();

protected:
    struct Pass {
        QRhiComputePipeline *pipeline;
        QRhiShaderResourceBindings *bindings;
        QSize size;                 // the pixels it runs over
    };
    struct Uniform {
        QRhiBuffer *buffer;
        std::vector<char> data;
    };
    using B = QRhiShaderResourceBinding;
    static constexpr auto kCompute = QRhiShaderResourceBinding::ComputeStage;

    // Laying out passes: everything the last layout made goes unused until
    // asked for again, and what isn't goes at the end.
    void beginLayout();
    void endLayout();
    // The passes and bindings gone, as when the textures they bind go.
    void clearLayout();

    QRhiTexture *texture(QRhiTexture::Format format, QSize size, bool loadStore);
    QRhiBuffer *storage(const void *data, size_t bytes);
    template<typename Block>
    QRhiBuffer *uniform(const Block &block);
    void upload(QRhiTexture *texture, const void *data, size_t bytes);
    // a texture a kernel only reads, by texelFetch
    B input(int binding, QRhiTexture *texture) const;
    // a kernel run once a pixel of m_passSize
    void pass(const char *kernel, std::initializer_list<B> bindings);

    // The depth map's box under a lens pass of this size, for the kernels'
    // depthMap; a single texel where the focus shape sets the defocus. With
    // focus masks (RenderSetup::focusField) four values a pixel: the depth,
    // the masks' gain and offset on the focus shape's share of the blur. One
    // upload serves a layout's lens passes over the same box.
    QRhiTexture *depthPlane(const RenderSetup &s, const LensBlock &lens, QSize size);
    QRhiTexture *starWeight(const RenderSetup &s);
    QRhiTexture *lensBokeh(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source,
                           QRhiTexture *destination, QRhiTexture *scratch = nullptr);
    QRhiTexture *lensDiffraction(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source, QRhiTexture *original);
    QRhiTexture *lensCharacter(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source);
    void applyPrintCurves(QRhiTexture *printed, const RenderSetup &s);

    // a Gaussian over all four channels, through `temp`; none below 0.3
    QRhiTexture *blurAll(QRhiTexture *from, QRhiTexture *to, QRhiTexture *temp, float sigma);
    // Glow's bloom, haze, glow and halation on `print`, in textures of its
    // size (`working` the format of all but the result, which is float32);
    // the print with them (GlowPipeline.apply)
    QRhiTexture *applyEffects(QRhiTexture *print, const EffectsParams &e, QRhiTexture::Format working);

    // Runs the passes from `first`, the layout's uploads before them and the
    // readbacks after, of textures and of storage buffers; the wall time, in
    // seconds.
    double run(const std::vector<std::pair<QRhiTexture *, QRhiReadbackResult *>> &readbacks, size_t first = 0,
               const std::vector<std::pair<QRhiBuffer *, QRhiReadbackResult *>> &buffers = {});
    // a float readback as float32, from half precision where it is
    std::vector<float> floats(const QRhiReadbackResult &r, QRhiTexture *texture) const;

    [[noreturn]] static void fail(const QString &what);

    QRhi *m_rhi;
    QRhiSampler *m_nearest = nullptr, *m_linear = nullptr;
    QRhiResourceUpdateBatch *m_batch = nullptr;     // during a layout
    QSize m_passSize;                               // what the passes laid out next run over
    QRhiTexture *m_depthPlane = nullptr;            // this layout's (depthPlane), with what it holds
    uint64_t m_depthPlaneMap = 0;
    uint64_t m_depthPlaneMasks = 0;
    QRect m_depthPlaneBox;
    uint16_t m_depthPlaneLeast = 0, m_depthPlaneMost = 0;
    QRhiTexture *m_starWeight = nullptr;            // this layout's (starWeight), and whose
    const void *m_starWeightOf = nullptr;   // the furthest and the nearest value it holds
    std::vector<Pass> m_passes;
    std::vector<std::unique_ptr<QRhiResource>> m_kept; // the kernels, their layouts, the samplers

private:
    void retireUnused();

    template<typename R>
    struct Cached {
        std::unique_ptr<R> resource;
        bool used = false;
    };
    std::vector<Cached<QRhiBuffer>> m_storageCache, m_uniformCache;
    std::vector<Cached<QRhiTexture>> m_textureCache;
    struct CachedBindings {
        std::string kernel;
        std::vector<QRhiShaderResourceBinding> bindings;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
        bool used = false;
    };
    std::vector<CachedBindings> m_bindingsCache;
    size_t m_storageNext = 0, m_uniformNext = 0, m_textureNext = 0;
    std::vector<std::unique_ptr<QRhiResource>> m_retired;   // replaced during a layout
    QRhiResourceUpdateBatch *m_pending = nullptr;           // a layout's uploads, for the next frame
    std::map<std::string, QRhiComputePipeline *> m_pipelines;
    std::vector<Uniform> m_uniforms;
    // the effects' textures at the print's size: six working, and the result
    // in float32, as the Mac's effectsOut
    std::vector<std::unique_ptr<QRhiResource>> m_effectResources;
    QRhiTexture *m_effect[6] = {}, *m_effectOut = nullptr;
};

// Dynamic, as QRhi's Direct3D backends require of every uniform buffer, and
// written at the start of each frame.
template<typename Block>
QRhiBuffer *GpuGraph::uniform(const Block &block)
{
    const size_t i = m_uniformNext++;
    QRhiBuffer *b = nullptr;
    if (i < m_uniformCache.size() && m_uniformCache[i].resource->size() == quint32(sizeof block)) {
        b = m_uniformCache[i].resource.get();
        m_uniformCache[i].used = true;
    } else {
        auto made = std::unique_ptr<QRhiBuffer>(
            m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof block));
        if (!made->create())
            fail(QStringLiteral("cannot make a uniform buffer"));
        b = made.get();
        if (i < m_uniformCache.size())
            m_retired.push_back(std::move(m_uniformCache[i].resource));
        else
            m_uniformCache.emplace_back();
        m_uniformCache[i] = {std::move(made), true};
    }
    const char *bytes = reinterpret_cast<const char *>(&block);
    m_uniforms.push_back({b, std::vector<char>(bytes, bytes + sizeof block)});
    return b;
}
