#include "GpuGraph.h"
#include "DepthMap.h"
#include "PsfAtlas.h"

#include <algorithm>
#include <cmath>

QRhiTexture *GpuGraph::depthPlane(const RenderSetup &s, const LensBlock &lens, QSize size)
{
    const bool mapped = s.depth && lens.depth.x > 0.5f;
    const uint64_t map = mapped ? s.depth->id : 0;
    // the box of the frame these passes run over (lens.frame: the frame's size, the box's origin)
    const QRect box = mapped ? QRect(QPoint(int(lens.frame.z), int(lens.frame.w)), size) : QRect(0, 0, 1, 1);
    if (m_depthPlane && m_depthPlaneMap == map && m_depthPlaneBox == box)
        return m_depthPlane;
    m_depthPlane = texture(QRhiTexture::R16, box.size(), false);
    m_depthPlaneMap = map;
    m_depthPlaneBox = box;
    if (mapped) {
        const std::vector<uint16_t> plane = s.depth->plane(int(lens.frame.x), int(lens.frame.y), box.x(), box.y(),
                                                           box.width(), box.height());
        upload(m_depthPlane, plane.data(), plane.size() * sizeof(uint16_t));
    } else {
        const uint16_t none = 0;
        upload(m_depthPlane, &none, sizeof none);
    }
    return m_depthPlane;
}

QRhiTexture *GpuGraph::lensBokeh(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source,
                                 QRhiTexture *destination, QRhiTexture *scratch)
{
    const auto depth = [&](int binding) {
        return B::sampledTexture(binding, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear);
    };
    QRhiTexture *radiance = source;
    // A focus mask needs the premultiplied radiance even without a boost:
    // it keeps the sharp region out of the blur gathered around it.
    const bool masked = lens.mask.z <= 1.5f;
    if (masked || lens.light.x != 0 || lens.light.w != 1) {
        radiance = scratch ? scratch : texture(QRhiTexture::RGBA32F, source->pixelSize(), true);
        pass("lens_highlights", {input(0, source), B::imageStore(1, kCompute, radiance, 0),
                                 B::uniformBuffer(2, kCompute, uniform(lens)), depth(3)});
    }

    // Box-filter the boosted radiance before aperture sampling. The small
    // levels avoid sparse dots from a single hot pixel at large radii.
    // Every level is built: the shader reads level i with texels 2^i
    // apart, so a level left out (once aliased to the one below) put the
    // picture at half its coordinates into the blur. An optical profile
    // picks each tap's level from its ray spacing and the in-focus spot,
    // which Blur strength does not bound: at a low Bokeh, a large Bokeh
    // or with a wide ray spacing (Trioplan) taps read such levels and
    // drew misplaced pieces of the picture, most visibly in the corners.
    QRhiTexture *levels[8] = {radiance};
    for (int i = 1; i < 8; ++i) {
        const QSize prev = levels[i - 1]->pixelSize();
        m_passSize = QSize((prev.width() + 1) / 2, (prev.height() + 1) / 2);
        levels[i] = texture(QRhiTexture::RGBA32F, m_passSize, true);
        pass("lens_reduce", {input(0, levels[i - 1]), B::imageStore(1, kCompute, levels[i], 0)});
    }
    m_passSize = source->pixelSize();
    auto level = [&](int i) { return B::sampledTexture(i < 6 ? 3 + i : 4 + i, kCompute, levels[i], m_linear); };
    const Vec4 empty{};
    auto *atlas = s.atlas ? storage(s.atlas->data.data(), s.atlas->data.size()*sizeof(Vec4))
                         : storage(&empty, sizeof(empty));
    pass("lens_bokeh", {input(0, source), B::imageStore(1, kCompute, destination, 0),
                        B::uniformBuffer(2, kCompute, uniform(lens)), level(0), level(1), level(2),
                        level(3), level(4), level(5), B::bufferLoad(9, kCompute, atlas), level(6), level(7),
                        depth(12)});
    return destination;
}

QRhiTexture *GpuGraph::lensDiffraction(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source,
                                       QRhiTexture *original)
{
    // Diffraction at the iris: the Airy pattern and the blade spikes,
    // gathered from a pyramid of the blurred light.
    LensDiffractionBlock diffraction = s.lensDiffraction;
    diffraction.frame.z = lens.frame.z;
    diffraction.frame.w = lens.frame.w;
    diffraction.params.w = lens.shading.y;
    QRhiTexture *pyramid[6] = {source};
    for (int i = 1; i < 6; ++i) {
        const QSize prev = pyramid[i - 1]->pixelSize();
        m_passSize = QSize((prev.width() + 1) / 2, (prev.height() + 1) / 2);
        pyramid[i] = texture(QRhiTexture::RGBA32F, m_passSize, true);
        pass("lens_reduce", {input(0, pyramid[i - 1]), B::imageStore(1, kCompute, pyramid[i], 0)});
    }
    m_passSize = source->pixelSize();
    // The clipped lamp cores' extra light and its pyramid, deep
    // enough to blur it as far as the widest bokeh.
    QRhiTexture *extra[8] = {source, source, source, source, source, source, source, source};
    if (diffraction.star.x > 0.5f) {
        extra[0] = texture(QRhiTexture::RGBA32F, source->pixelSize(), true);
        pass("lens_starsource", {input(0, original), B::imageStore(1, kCompute, extra[0], 0),
                                 B::uniformBuffer(2, kCompute, uniform(diffraction)),
                                 B::uniformBuffer(3, kCompute, uniform(lens)),
                                 B::sampledTexture(4, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear)});
        auto reduce = [&](QRhiTexture **chain) {
            for (int i = 1; i < 8; ++i) {
                const QSize prev = chain[i - 1]->pixelSize();
                m_passSize = QSize((prev.width() + 1) / 2, (prev.height() + 1) / 2);
                chain[i] = texture(QRhiTexture::RGBA32F, m_passSize, true);
                pass("lens_reduce", {input(0, chain[i - 1]), B::imageStore(1, kCompute, chain[i], 0)});
            }
            m_passSize = source->pixelSize();
        };
        reduce(extra);
        if (diffraction.star.x > 1.5f) {
            // Where in each clipped core its lamp sits: the core's
            // middle, with weights and coverage in one pyramid.
            QRhiTexture *centre[8] = {texture(QRhiTexture::RGBA32F, source->pixelSize(), true)};
            pass("lens_starcentre", {B::sampledTexture(0, kCompute, extra[0], m_linear),
                                     B::imageStore(1, kCompute, centre[0], 0),
                                     B::uniformBuffer(2, kCompute, uniform(diffraction)),
                                     B::sampledTexture(3, kCompute, extra[1], m_linear),
                                     B::sampledTexture(4, kCompute, extra[2], m_linear),
                                     B::sampledTexture(5, kCompute, extra[3], m_linear),
                                     B::sampledTexture(6, kCompute, extra[4], m_linear),
                                     B::sampledTexture(7, kCompute, extra[5], m_linear),
                                     B::sampledTexture(8, kCompute, extra[6], m_linear),
                                     B::sampledTexture(9, kCompute, extra[7], m_linear)});
            reduce(centre);
            // Each lamp's light from the size of its clipped area,
            // gathered at the core's middle.
            QRhiTexture *scaled[8] = {texture(QRhiTexture::RGBA32F, source->pixelSize(), true)};
            pass("lens_starscale", {B::sampledTexture(0, kCompute, extra[0], m_linear),
                                    B::imageStore(1, kCompute, scaled[0], 0),
                                    B::uniformBuffer(2, kCompute, uniform(diffraction)),
                                    B::sampledTexture(3, kCompute, centre[1], m_linear),
                                    B::sampledTexture(4, kCompute, centre[2], m_linear),
                                    B::sampledTexture(5, kCompute, centre[3], m_linear),
                                    B::sampledTexture(6, kCompute, centre[4], m_linear),
                                    B::sampledTexture(7, kCompute, centre[5], m_linear),
                                    B::sampledTexture(8, kCompute, centre[6], m_linear),
                                    B::sampledTexture(9, kCompute, centre[7], m_linear),
                                    B::sampledTexture(10, kCompute, original, m_linear),
                                    B::sampledTexture(11, kCompute, centre[0], m_linear)});
            reduce(scaled);
            for (int i = 0; i < 8; ++i) extra[i] = scaled[i];
        }
    }
    QRhiTexture *diffracted = texture(QRhiTexture::RGBA32F, source->pixelSize(), true);
    pass("lens_diffraction", {B::sampledTexture(0, kCompute, source, m_linear),
                              B::imageStore(1, kCompute, diffracted, 0),
                              B::uniformBuffer(2, kCompute, uniform(diffraction)),
                              B::sampledTexture(3, kCompute, pyramid[1], m_linear),
                              B::sampledTexture(4, kCompute, pyramid[2], m_linear),
                              B::sampledTexture(5, kCompute, pyramid[3], m_linear),
                              B::sampledTexture(6, kCompute, pyramid[4], m_linear),
                              B::sampledTexture(7, kCompute, pyramid[5], m_linear),
                              B::uniformBuffer(8, kCompute, uniform(lens)),
                              B::sampledTexture(9, kCompute, extra[0], m_linear),
                              B::sampledTexture(10, kCompute, extra[1], m_linear),
                              B::sampledTexture(11, kCompute, extra[2], m_linear),
                              B::sampledTexture(12, kCompute, extra[3], m_linear),
                              B::sampledTexture(13, kCompute, extra[4], m_linear),
                              B::sampledTexture(14, kCompute, extra[5], m_linear),
                              B::sampledTexture(15, kCompute, extra[6], m_linear),
                              B::sampledTexture(16, kCompute, extra[7], m_linear),
                              B::sampledTexture(17, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear)});
    return diffracted;
}

QRhiTexture *GpuGraph::lensCharacter(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source)
{
    // The lens's image-plane character, still before the film. The
    // local glare reads a level about a quarter of its radius per texel.
    LensCharacterBlock character = s.lensCharacter;
    character.frame.z = lens.frame.z;
    character.frame.w = lens.frame.w;
    QRhiTexture *glare = source;
    const float reach = character.geometry.w;
    for (int i = 1; i < 6 && character.gains.z > 0 && reach > 4.0f * float(1 << i); ++i) {
        const QSize prev = glare->pixelSize();
        m_passSize = QSize((prev.width() + 1) / 2, (prev.height() + 1) / 2);
        QRhiTexture *next = texture(QRhiTexture::RGBA32F, m_passSize, true);
        pass("lens_reduce", {input(0, glare), B::imageStore(1, kCompute, next, 0)});
        glare = next;
    }
    m_passSize = source->pixelSize();
    QRhiTexture *shaped = texture(QRhiTexture::RGBA32F, source->pixelSize(), true);
    pass("lens_character", {input(0, source), B::imageStore(1, kCompute, shaped, 0),
                            B::uniformBuffer(2, kCompute, uniform(character)),
                            B::sampledTexture(3, kCompute, glare, m_linear),
                            B::uniformBuffer(4, kCompute, uniform(lens)),
                            B::sampledTexture(5, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear)});
    return shaped;
}
