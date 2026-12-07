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
    const QSize size = source->pixelSize();
    QRhiTexture *depthMap = depthPlane(s, lens, size);
    const Vec4 empty{};
    auto *atlas = s.atlas ? storage(s.atlas->data.data(), s.atlas->data.size()*sizeof(Vec4))
                         : storage(&empty, sizeof(empty));
    // One layer of the picture through the aperture: `light` is what the
    // gather reads, `under` the picture it is drawn over, `spread` the front
    // layer's reach (lens_near), null for the layer behind and for the focus
    // shape alone. The front layer is lens_bokeh.comp compiled with
    // FRONT_LAYER, the kernel lens_front.
    const auto layer = [&](const LensBlock &block, QRhiTexture *light, QRhiTexture *under, QRhiTexture *to,
                           QRhiTexture *radiance, bool premultiplied, QRhiTexture *spread) {
        const auto depth = [&](int binding) { return B::sampledTexture(binding, kCompute, depthMap, m_linear); };
        // A focus mask needs the premultiplied radiance even without a boost:
        // it keeps the sharp region out of the blur gathered around it.
        if (premultiplied || block.light.x != 0 || block.light.w != 1) {
            if (!radiance)
                radiance = texture(QRhiTexture::RGBA32F, size, true);
            pass("lens_highlights", {input(0, light), B::imageStore(1, kCompute, radiance, 0),
                                     B::uniformBuffer(2, kCompute, uniform(block)), depth(3)});
        } else {
            radiance = light;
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
        m_passSize = size;
        auto level = [&](int i) { return B::sampledTexture(i < 6 ? 3 + i : 4 + i, kCompute, levels[i], m_linear); };
        if (spread)
            pass("lens_front", {input(0, under), B::imageStore(1, kCompute, to, 0),
                                B::uniformBuffer(2, kCompute, uniform(block)), level(0), level(1), level(2),
                                level(3), level(4), level(5), B::bufferLoad(9, kCompute, atlas), level(6), level(7),
                                depth(12), B::sampledTexture(13, kCompute, spread, m_linear)});
        else
            pass("lens_bokeh", {input(0, under), B::imageStore(1, kCompute, to, 0),
                                B::uniformBuffer(2, kCompute, uniform(block)), level(0), level(1), level(2),
                                level(3), level(4), level(5), B::bufferLoad(9, kCompute, atlas), level(6), level(7),
                                depth(12)});
    };
    const bool masked = lens.mask.z <= 1.5f;
    // A depth map beside a focus shape draws the scene in two layers
    // (lens_bokeh.comp): what lies at and behind the focus, then what lies
    // in front of it, spread over the first by its own blur.
    const bool layers = s.depth && lens.depth.x > 0.5f && (masked || (lens.mask.z > 2.5f && lens.mask.z < 4.5f));
    if (!layers) {
        layer(lens, source, source, destination, scratch, masked, nullptr);
        return destination;
    }
    LensBlock behind = lens;
    behind.depth.x = 2;
    QRhiTexture *base = texture(QRhiTexture::RGBA32F, size, true);
    // premultiplied in Entire image too: sharp things must not glow into the blur
    layer(behind, source, source, base, scratch, true, nullptr);

    // Where the front layer spreads to: each block's largest defocus in
    // front, carried as far as that blur reaches (lens_near.comp).
    LensBlock reaching = lens;
    // The blur's radius at full defocus in front of the focus, in pixels.
    double reach = lens.aperture.x;
    double squeeze = std::sqrt(std::max(double(lens.profile.w), 1e-6));
    squeeze = std::max(squeeze, 1 / squeeze);
    if (s.atlas && lens.effects.y > 0 && s.atlas->data.size() > 2) {
        const auto &data = s.atlas->data;
        const size_t fields = size_t(data[0].x), defocus = size_t(data[0].y), azimuths = size_t(data[1].y);
        const size_t cells = 1 + fields + defocus + (azimuths > 1 ? azimuths : 0);
        // the widest spot at the profile's last defocus node, the furthest in front
        double support = 0;
        for (size_t a = 0; a < std::max<size_t>(azimuths, 1); ++a)
            for (size_t f = 0; f < fields; ++f) {
                const size_t cell = cells + (a * fields + f) * defocus + defocus - 1;
                if (cell < data.size())
                    support = std::max(support, double(data[cell].x));
            }
        const double bokeh = std::max(double(lens.character.y), 0.01);
        const double unit = lens.aperture.x / bokeh;
        reach = std::min(unit, unit * std::max(double(lens.character.w), 1.0) * support) * std::max(bokeh, 1.0);
    } else {
        reach *= 1 + std::max(0.0001, 0.25 * double(lens.profile.z));
    }
    reach *= squeeze;
    reaching.aperture.x = float(reach);
    reaching.aperture.y = float(std::max(reach, double(lens.aperture.x) * squeeze));
    // A profile's blur is not in proportion to the defocus near the focus
    // (its aberrations add to it): half more and a few pixels. The Custom
    // Lens's disc is, but for its soft rim.
    const bool profile = s.atlas && lens.effects.y > 0;
    reaching.aperture.z = profile ? 1.5f : 1.1f;
    reaching.aperture.w = profile ? 4.0f : 1.0f;
    // blocks of 8 pixels on the whole frame's grid, from the one this box starts in
    const QSize blocks((int(lens.frame.z) % 8 + size.width() + 7) / 8, (int(lens.frame.w) % 8 + size.height() + 7) / 8);
    QRhiTexture *spread[3];
    m_passSize = blocks;
    for (int step = 0; step < 3; ++step) {
        reaching.depth.x = float(4 + step);
        spread[step] = texture(QRhiTexture::RGBA32F, blocks, true);
        pass("lens_near", {B::sampledTexture(0, kCompute, step ? spread[step - 1] : depthMap, m_linear),
                           B::imageStore(1, kCompute, spread[step], 0), B::uniformBuffer(2, kCompute, uniform(reaching)),
                           B::sampledTexture(3, kCompute, depthMap, m_linear)});
    }
    m_passSize = size;

    LensBlock front = lens;
    front.depth.x = 3;
    layer(front, source, base, destination, nullptr, true, spread[2]);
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
