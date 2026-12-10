#include "GpuGraph.h"
#include "DepthMap.h"
#include "FocusField.h"
#include "PsfAtlas.h"

#include <algorithm>
#include <cmath>

QRhiTexture *GpuGraph::depthPlane(const RenderSetup &s, const LensBlock &lens, QSize size)
{
    const bool mapped = s.depth && lens.depth.x > 0.5f;
    // The picture's focus masks travel in the same texture, as two more
    // values beside each pixel's depth: the kernels read them at the pixel
    // they read the depth at, through the sampler they already have.
    const bool masked = s.focusField && lens.masks.x > 0.5f;
    const uint64_t map = mapped ? s.depth->id : 0;
    const uint64_t masks = masked ? s.focusField->id : 0;
    // the box of the frame these passes run over (lens.frame: the frame's size, the box's origin)
    const QRect box = mapped || masked ? QRect(QPoint(int(lens.frame.z), int(lens.frame.w)), size) : QRect(0, 0, 1, 1);
    if (m_depthPlane && m_depthPlaneMap == map && m_depthPlaneMasks == masks && m_depthPlaneBox == box)
        return m_depthPlane;
    // QRhi has no four-channel 16-bit format: with masks the plane is float,
    // which holds the map's 16-bit depths exactly.
    m_depthPlane = texture(masked ? QRhiTexture::RGBA32F : QRhiTexture::R16, box.size(), false);
    m_depthPlaneMap = map;
    m_depthPlaneMasks = masks;
    m_depthPlaneBox = box;
    std::vector<uint16_t> plane;
    if (mapped) {
        plane = s.depth->plane(int(lens.frame.x), int(lens.frame.y), box.x(), box.y(), box.width(), box.height());
        const auto [least, most] = std::minmax_element(plane.begin(), plane.end());
        m_depthPlaneLeast = plane.empty() ? 0 : *least;
        m_depthPlaneMost = plane.empty() ? 65535 : *most;
    } else {
        m_depthPlaneLeast = m_depthPlaneMost = 0;
    }
    if (masked) {
        // depth as the 16-bit plane reads in a kernel (0 to 1), the masks'
        // gain, their offset, and a value nothing reads
        std::vector<float> both(size_t(box.width()) * box.height() * 4, 0.0f);
        for (size_t i = 0; i < plane.size(); ++i)
            both[i * 4] = float(plane[i]) / 65535.0f;
        s.focusField->plane(int(lens.frame.x), int(lens.frame.y), box.x(), box.y(), box.width(), box.height(),
                            both.data(), 4);
        upload(m_depthPlane, both.data(), both.size() * sizeof(float));
    } else if (mapped) {
        upload(m_depthPlane, plane.data(), plane.size() * sizeof(uint16_t));
    } else {
        const uint16_t none = 0;
        upload(m_depthPlane, &none, sizeof none);
    }
    return m_depthPlane;
}

// The diffraction stars' weight over the whole frame (RenderSetup::starWeight),
// a single 1 where there is none; once per layout.
QRhiTexture *GpuGraph::starWeight(const RenderSetup &s)
{
    if (m_starWeight && m_starWeightOf == s.starWeight.get())
        return m_starWeight;
    const bool any = s.starWeight && !s.starWeight->empty();
    const QSize size = any ? QSize(s.starWeightWidth, s.starWeightHeight) : QSize(1, 1);
    m_starWeight = texture(QRhiTexture::R32F, size, false);
    m_starWeightOf = s.starWeight.get();
    const float one = 1;
    upload(m_starWeight, any ? s.starWeight->data() : &one, size_t(size.width()) * size.height() * sizeof(float));
    return m_starWeight;
}

// The depth slices' blur, as the passes below and their kernels spread it.
SliceReach sliceReach(const RenderSetup &s, const LensBlock &lens)
{
    SliceReach r;
    r.slices = s.depth && lens.depth.x > 0.5f
               && (lens.mask.z <= 1.5f || (lens.mask.z > 2.5f && lens.mask.z < 4.5f));
    r.frame = std::max({double(lens.frame.x), double(lens.frame.y), 1.0});
    // The blur's radius at full defocus, and the widest spot a point in
    // focus has through an optical profile (its aberrations), in pixels.
    double reach = lens.aperture.x, spot = 0, slope = 0;
    double squeeze = std::sqrt(std::max(double(lens.profile.w), 1e-6));
    squeeze = std::max(squeeze, 1 / squeeze);
    const bool profile = s.atlas && lens.effects.y > 0;
    r.profile = profile;
    if (profile && s.atlas->data.size() > 2) {
        const auto &data = s.atlas->data;
        const size_t fields = size_t(data[0].x), defocus = size_t(data[0].y), azimuths = size_t(data[1].y);
        const size_t cells = 1 + fields + defocus + (azimuths > 1 ? azimuths : 0);
        // the defocus nodes around the focus, and the last one, the furthest in front
        size_t below = 0, above = defocus ? defocus - 1 : 0;
        for (size_t d = 0; d < defocus && 1 + fields + d < data.size(); ++d)
            if (data[1 + fields + d].x <= 0)
                below = d;
        for (size_t d = defocus; d-- > 0;)
            if (1 + fields + d < data.size() && data[1 + fields + d].x >= 0)
                above = d;
        double support = 0, inFocus = 0;
        for (size_t a = 0; a < std::max<size_t>(azimuths, 1); ++a)
            for (size_t f = 0; f < fields; ++f) {
                const size_t cell = cells + (a * fields + f) * defocus;
                if (cell + defocus - 1 < data.size()) {
                    support = std::max(support, double(data[cell + defocus - 1].x));
                    inFocus = std::max({inFocus, double(data[cell + below].x), double(data[cell + above].x)});
                }
            }
        const double bokeh = std::max(double(lens.character.y), 0.01);
        const double unit = lens.aperture.x / bokeh;
        // as lens_bokeh.comp's profileRadiance limits the blur: it grows with
        // the lens's own unit, character.w times aperture.x's, up to that
        const double over = std::max(double(lens.character.w), 1.0);
        reach = std::min(unit, unit * over * support) * std::max(bokeh, 1.0);
        slope = over > 1 ? unit * over * support * std::max(bokeh, 1.0) : reach;
        // as lens_bokeh.comp's profileRadiance scales the in-focus spot
        spot = (lens.character.z > 0 ? double(lens.character.z) : unit) * inFocus * squeeze;
    } else {
        reach *= 1 + std::max(0.0001, 0.25 * double(lens.profile.z));
    }
    reach *= squeeze;
    r.reach = reach;
    r.slope = std::max(slope * squeeze, reach);
    r.spot = spot;
    r.squeeze = squeeze;
    r.widest = std::max(reach, double(lens.aperture.x) * squeeze) + (profile ? std::max(4.0, spot + 2) : 1.0);
    return r;
}

// What a pixel's blur depends on lies within this many pixels of it, where
// the gather alone (lens_bokeh.comp: the blur's radius and the texels of the
// levels its taps read) reaches `gather` pixels. The blur a pixel takes of a
// slice (lens_near.comp) is read between two blocks of 8 pixels, evened and
// counted over the blur's spot, a little wider than it is, from the nearest
// block of the slice as far as the widest blur and a block and a half, by
// rows and then by columns. Both read points that lie behind something
// nearer, which are found as far as the widest blur again and a little
// beyond (lens_behind.comp).
int SliceReach::margin(int gather) const
{
    const double block = 8;
    // lens_near.comp counts over 1.1 times the blur found: the blur at full
    // defocus, or the widest drawn where it stops growing before that
    const double spotted = slope > reach ? widest : reach;
    const double counted = std::max(std::ceil((1.1 * spotted + 4) / block) + 1, std::ceil(0.5 * (widest + 12) / block));
    const double found = block * (2 + counted + std::ceil((widest + 12) / block));
    const double beyond = std::max(4.0, 0.0016 * frame);
    return int(std::ceil(std::max(found, double(gather)) + widest + beyond)) + 8;
}

QRhiTexture *GpuGraph::lensBokeh(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source,
                                 QRhiTexture *destination, QRhiTexture *scratch)
{
    // a picture with focus masks runs the kernels compiled with MASKS (CMakeLists.txt)
    const bool focusMasks = s.focusField && lens.masks.x > 0.5f;
    const QSize size = source->pixelSize();
    QRhiTexture *depthMap = depthPlane(s, lens, size);
    const Vec4 empty{};
    auto *atlas = s.atlas ? storage(s.atlas->data.data(), s.atlas->data.size()*sizeof(Vec4))
                         : storage(&empty, sizeof(empty));
    // The boosted light a gather reads, in eight levels. Box-filtered
    // before aperture sampling: the small levels avoid sparse dots from a
    // single hot pixel at large radii. Every level is built: the shader
    // reads level i with texels 2^i apart, so a level left out (once aliased
    // to the one below) put the picture at half its coordinates into the
    // blur. An optical profile picks each tap's level from its ray spacing
    // and the in-focus spot, which Blur strength does not bound: at a low
    // Bokeh, a large Bokeh or with a wide ray spacing (Trioplan) taps read
    // such levels and drew misplaced pieces of the picture, most visibly in
    // the corners.
    QRhiTexture *levels[8] = {};
    const auto reduce = [&] {
        for (int i = 1; i < 8; ++i) {
            const QSize prev = levels[i - 1]->pixelSize();
            m_passSize = QSize((prev.width() + 1) / 2, (prev.height() + 1) / 2);
            if (!levels[i])
                levels[i] = texture(QRhiTexture::RGBA32F, m_passSize, true);
            pass("lens_reduce", {input(0, levels[i - 1]), B::imageStore(1, kCompute, levels[i], 0)});
        }
        m_passSize = size;
    };
    const auto level = [&](int i) { return B::sampledTexture(i < 6 ? 3 + i : 4 + i, kCompute, levels[i], m_linear); };
    const auto depth = [&](int binding) { return B::sampledTexture(binding, kCompute, depthMap, m_linear); };
    const bool masked = lens.mask.z <= 1.5f;
    // A depth map beside a focus shape draws the scene in depth slices, below.
    const bool slices = s.depth && lens.depth.x > 0.5f && (masked || (lens.mask.z > 2.5f && lens.mask.z < 4.5f));
    if (!slices) {
        // A focus mask needs the premultiplied radiance even without a boost:
        // it keeps the sharp region out of the blur gathered around it.
        if (masked || lens.light.x != 0 || lens.light.w != 1) {
            levels[0] = scratch ? scratch : texture(QRhiTexture::RGBA32F, size, true);
            pass(focusMasks ? "lens_highlights_masks" : "lens_highlights", {input(0, source), B::imageStore(1, kCompute, levels[0], 0),
                                     B::uniformBuffer(2, kCompute, uniform(lens)), depth(3)});
        } else {
            levels[0] = source;
        }
        reduce();
        pass(focusMasks ? "lens_bokeh_masks" : "lens_bokeh", {input(0, source), B::imageStore(1, kCompute, destination, 0),
                            B::uniformBuffer(2, kCompute, uniform(lens)), level(0), level(1), level(2),
                            level(3), level(4), level(5), B::bufferLoad(9, kCompute, atlas), level(6), level(7),
                            depth(12)});
        return destination;
    }

    // With a depth map the scene is drawn in slices of its depth, the
    // nearest first (lens_bokeh.comp compiled with SLICE, the kernel
    // lens_slice). A slice holds the points whose defocus lies in its range
    // and is gathered like the focus shape alone, every tap counting alike,
    // so its blur is as even; each pixel then takes of a slice what the
    // nearer ones left open. Weighing each tap by the depth at its centre,
    // as one gather over all depths must, drew a copy of every depth edge
    // for every ray of the profile: lines a ray's spacing apart along the
    // outlines of blurred things.

    // The blur's radius at full defocus, and the widest spot a point in
    // focus has through an optical profile (its aberrations), in pixels.
    const SliceReach spread = sliceReach(s, lens);
    const double reach = spread.reach, spot = spread.spot, squeeze = spread.squeeze;
    const bool profile = spread.profile;
    // How far a point's blur reaches, for lens_near.comp and lens_behind.comp.
    // A profile's blur is not in proportion to the defocus near the focus:
    // its aberrations add to it, half more at most and the in-focus spot.
    // The Custom Lens's disc is in proportion, but for its soft rim.
    // Where Maximum radius limits a profile's blur it grows by the lens's own
    // unit per defocus and stops at the maximum (aperture.y): taken as
    // growing by the maximum per defocus, the blur found for a point stopped
    // well short of the blur drawn, which cut a blurred thing off along the
    // blocks, and the slices were cut where the blur no longer changes.
    LensBlock reaching = lens;
    reaching.aperture.x = float(spread.slope);
    reaching.aperture.z = profile ? 1.5f : 1.1f;
    reaching.aperture.w = profile ? float(std::max(4.0, spot + 2)) : 1.0f;
    reaching.aperture.y = float(std::max(reach, double(lens.aperture.x) * squeeze)) + reaching.aperture.w;

    // The slices' ranges of defocus. The one at the focus holds both sides
    // up to a blur of 6 pixels; from there each side's reach half as far
    // again as the one before, so the blurs within a slice differ little.
    // More than 12 a side are spread wider instead.
    // Bokeh below 100 % draws a profile's blur at that share of the defocus.
    // Past the defocus at which the blur has reached Maximum radius it is
    // the same everywhere: one slice holds all of that.
    const double perDefocus = spread.slope * (profile ? std::clamp(double(lens.character.y), 0.01, 1.0) : 1.0);
    std::vector<double> edge{0.0};
    const double first = 6.0 / std::max(perDefocus, 1e-3);
    const double full = std::min(1.0, reach / std::max(perDefocus, 1e-3));
    if (first < full) {
        const double ratio = std::max(1.5, std::pow(full / first, 1.0 / 12));
        for (double e = first; e < full; e *= ratio)
            edge.push_back(e);
    }
    edge.push_back(1.01);
    // The depths this box holds bound the slices that can hold anything: the
    // defocus of the nearest and of the furthest point, as the shaders work
    // it out (the focus shape only lessens it, field curvature adds a share).
    const auto defocusOf = [&](uint16_t inverse) {
        return std::clamp((inverse / 65535.0 / std::max(double(lens.depth.z), 1e-9) - 1) * lens.depth.y, -1.0, 1.0);
    };
    const double curved = 1 + std::abs(double(lens.field.z));
    const double inFront = std::max(defocusOf(m_depthPlaneMost), 0.0) * curved + 1e-4;
    const double behind = std::max(-defocusOf(m_depthPlaneLeast), 0.0) * curved + 1e-4;
    struct Slice { double from, to, side; };
    std::vector<Slice> order;
    for (size_t i = edge.size() - 1; i-- > 1;)
        if (edge[i] < inFront)
            order.push_back({edge[i], edge[i + 1], 1});
    order.push_back({0, edge[1], 0});
    for (size_t i = 1; i + 1 < edge.size(); ++i)
        if (edge[i] < behind)
            order.push_back({edge[i], edge[i + 1], -1});

    // What lies behind each blurred pixel: a slice holds that too, so the
    // blurred outline of something nearer lets it show through.
    QRhiTexture *hidden = texture(QRhiTexture::RGBA32F, size, true);
    pass(focusMasks ? "lens_behind_masks" : "lens_behind", {input(0, source), B::imageStore(1, kCompute, hidden, 0),
                         B::uniformBuffer(2, kCompute, uniform(reaching)), depth(3)});

    // blocks of 8 pixels on the whole frame's grid, from the one this box starts in
    const QSize blocks((int(lens.frame.z) % 8 + size.width() + 7) / 8, (int(lens.frame.w) % 8 + size.height() + 7) / 8);
    QRhiTexture *nearest[4];
    for (QRhiTexture *&t : nearest)
        t = texture(QRhiTexture::RGBA32F, blocks, true);
    levels[0] = scratch ? scratch : texture(QRhiTexture::RGBA32F, size, true);
    // drawn into in turn: the slices so far, and in alpha how much of each pixel they cover
    QRhiTexture *drawn = texture(QRhiTexture::RGBA32F, size, true), *next = destination;
    bool any = false;
    for (const Slice &slice : order) {
        LensBlock block = lens;
        block.depth.x = 7;
        block.slice = {float(slice.from), float(slice.to), float(slice.side), any ? 1.0f : 2.0f};
        // The blur each pixel takes of this slice: that of the slice's
        // nearest point, as far as that point's blur reaches (lens_near.comp).
        LensBlock finding = reaching;
        finding.slice = block.slice;
        m_passSize = blocks;
        for (int step = 0; step < 4; ++step) {
            finding.depth.x = float(4 + step);
            pass(focusMasks ? "lens_near_masks" : "lens_near", {B::sampledTexture(0, kCompute, step ? nearest[step - 1] : depthMap, m_linear),
                               B::imageStore(1, kCompute, nearest[step], 0), B::uniformBuffer(2, kCompute, uniform(finding)),
                               depth(3), input(4, hidden)});
        }
        m_passSize = size;
        pass(focusMasks ? "lens_slicelight_masks" : "lens_slicelight", {input(0, source), B::imageStore(1, kCompute, levels[0], 0),
                                 B::uniformBuffer(2, kCompute, uniform(block)), depth(3), input(4, hidden)});
        reduce();
        pass(focusMasks ? "lens_slice_masks" : "lens_slice", {input(0, any ? drawn : source), B::imageStore(1, kCompute, next, 0),
                            B::uniformBuffer(2, kCompute, uniform(block)), level(0), level(1), level(2),
                            level(3), level(4), level(5), B::bufferLoad(9, kCompute, atlas), level(6), level(7),
                            depth(12), B::sampledTexture(13, kCompute, nearest[3], m_linear)});
        std::swap(drawn, next);
        any = true;
    }
    // the slices together, brought to the whole of each pixel
    pass("lens_resolve", {input(0, drawn), B::imageStore(1, kCompute, next, 0), input(3, source)});
    return next;
}

QRhiTexture *GpuGraph::lensDiffraction(const RenderSetup &s, const LensBlock &lens, QRhiTexture *source,
                                       QRhiTexture *original)
{
    // a picture with focus masks runs the kernels compiled with MASKS (CMakeLists.txt)
    const bool focusMasks = s.focusField && lens.masks.x > 0.5f;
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
        pass(focusMasks ? "lens_starsource_masks" : "lens_starsource", {input(0, original), B::imageStore(1, kCompute, extra[0], 0),
                                 B::uniformBuffer(2, kCompute, uniform(diffraction)),
                                 B::uniformBuffer(3, kCompute, uniform(lens)),
                                 B::sampledTexture(4, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear),
                                 B::sampledTexture(5, kCompute, starWeight(s), m_linear)});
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
    pass(focusMasks ? "lens_diffraction_masks" : "lens_diffraction", {B::sampledTexture(0, kCompute, source, m_linear),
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
    // a picture with focus masks runs the kernels compiled with MASKS (CMakeLists.txt)
    const bool focusMasks = s.focusField && lens.masks.x > 0.5f;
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
    pass(focusMasks ? "lens_character_masks" : "lens_character", {input(0, source), B::imageStore(1, kCompute, shaped, 0),
                            B::uniformBuffer(2, kCompute, uniform(character)),
                            B::sampledTexture(3, kCompute, glare, m_linear),
                            B::uniformBuffer(4, kCompute, uniform(lens)),
                            B::sampledTexture(5, kCompute, depthPlane(s, lens, source->pixelSize()), m_linear)});
    return shaped;
}
