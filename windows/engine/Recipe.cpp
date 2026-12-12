#include "Recipe.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <QUuid>

namespace {

void read(const QJsonObject &o, const char *key, double &out)
{
    if (o.value(key).isDouble())
        out = o.value(key).toDouble();
}

void read(const QJsonObject &o, const char *key, bool &out)
{
    if (o.value(key).isBool())
        out = o.value(key).toBool();
}

void read(const QJsonObject &o, const char *key, std::string &out)
{
    if (o.value(key).isString())
        out = o.value(key).toString().toStdString();
}

void read(const QJsonObject &o, const char *key, RGBTrim &out)
{
    const QJsonObject t = o.value(key).toObject();
    read(t, "red", out.red);
    read(t, "green", out.green);
    read(t, "blue", out.blue);
}

void read(const QJsonObject &o, const char *key, CMYOffset &out)
{
    const QJsonObject t = o.value(key).toObject();
    read(t, "cyan", out.cyan);
    read(t, "magenta", out.magenta);
    read(t, "yellow", out.yellow);
}

// Glow's decoder: each value where it is present and valid, else its default.
GlowLook glowLookFromJson(const QJsonObject &o)
{
    GlowLook g;
    const QJsonObject b = o.value("bloom").toObject();
    read(b, "enabled", g.bloom.enabled);
    read(b, "amount", g.bloom.amount);
    read(b, "size", g.bloom.size);
    read(b, "threshold", g.bloom.threshold);
    read(b, "softness", g.bloom.softness);
    read(b, "blend", g.bloom.blend);
    if (g.bloom.blend != "lighten" && g.bloom.blend != "screen" && g.bloom.blend != "add")
        g.bloom.blend = "lighten";
    read(b, "haze", g.bloom.haze);
    const QJsonObject w = o.value("glow").toObject();
    read(w, "enabled", g.glow.enabled);
    read(w, "amount", g.glow.amount);
    read(w, "size", g.glow.size);
    read(w, "threshold", g.glow.threshold);
    const QJsonObject h = o.value("halation").toObject();
    read(h, "enabled", g.halation.enabled);
    read(h, "amount", g.halation.amount);
    read(h, "size", g.halation.size);
    read(h, "threshold", g.halation.threshold);
    if (h.value("tint").isObject()) {
        const QJsonObject t = h.value("tint").toObject();
        if (t.value("r").isDouble() && t.value("g").isDouble() && t.value("b").isDouble())
            g.halation.tint[0] = t.value("r").toDouble(), g.halation.tint[1] = t.value("g").toDouble(),
            g.halation.tint[2] = t.value("b").toDouble();
    }
    read(h, "haloOnly", g.halation.haloOnly);
    return g;
}

QJsonObject glowLookToJson(const GlowLook &g)
{
    return {{"bloom", QJsonObject{{"enabled", g.bloom.enabled},
                                  {"amount", g.bloom.amount},
                                  {"size", g.bloom.size},
                                  {"threshold", g.bloom.threshold},
                                  {"softness", g.bloom.softness},
                                  {"blend", QString::fromStdString(g.bloom.blend)},
                                  {"haze", g.bloom.haze}}},
            {"glow", QJsonObject{{"enabled", g.glow.enabled},
                                 {"amount", g.glow.amount},
                                 {"size", g.glow.size},
                                 {"threshold", g.glow.threshold}}},
            {"halation", QJsonObject{{"enabled", g.halation.enabled},
                                     {"amount", g.halation.amount},
                                     {"size", g.halation.size},
                                     {"threshold", g.halation.threshold},
                                     {"tint", QJsonObject{{"r", g.halation.tint[0]},
                                                          {"g", g.halation.tint[1]},
                                                          {"b", g.halation.tint[2]}}},
                                     {"haloOnly", g.halation.haloOnly}}}};
}

} // namespace

std::optional<double> ovalWeight(double px, double py, double ux, double uy, double vx, double vy, double feather,
                                 bool inverted)
{
    const double det = ux * vy - uy * vx;
    if (std::abs(det) <= 1e-6)
        return std::nullopt;
    // the point in the oval's own axes, where the oval is the unit circle
    const double a = (px * vy - py * vx) / det;
    const double b = (ux * py - uy * px) / det;
    const double r = std::sqrt(a * a + b * b);
    const double inner = 1 - std::clamp(feather, 0.0, 1.0);
    const double t = std::clamp((r - inner) / std::max(1 - inner, 1e-4), 0.0, 1.0);
    const double w = 1 - t * t * (3 - 2 * t);
    return inverted ? 1 - w : w;
}

double ExposureGradient::exposureAt(double x, double y, double width, double height) const
{
    if (!isActive())
        return 0;
    const double px = ax * width, py = ay * height;
    const double dx = bx * width - px, dy = by * height - py;
    if (isOval()) {
        const auto w = ovalWeight(x - px, y - py, dx, dy, cx * width - px, cy * height - py, featherAmount(),
                                  isInverted());
        return w ? exposureEV * *w : 0;
    }
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared <= 1e-9)
        return 0;
    const double t = std::clamp(((x - px) * dx + (y - py) * dy) / lengthSquared, 0.0, 1.0);
    return exposureEV * (1 - t * t * (3 - 2 * t));
}

double blurSigmaFraction(double slider)
{
    return 0.001 * std::pow(50.0, std::clamp(slider, 0.0, 100.0) / 100);
}

Recipe recipeFromJson(const QJsonObject &o)
{
    Recipe r;
    read(o, "filmStock", r.filmStock);
    read(o, "printStock", r.printStock);
    read(o, "exposureEV", r.exposureEV);
    read(o, "autoExposure", r.autoExposure);
    if (o.value("lensFilter").isString())
        r.lensFilter = o.value("lensFilter").toString().toStdString();
    for (const QJsonValue &v : o.value("exposureGradients").toArray()) {
        const QJsonObject g = v.toObject();
        ExposureGradient e;
        const QJsonArray points = g.value("points").toArray();     // CGPoint: [x, y]
        e.points = int(points.size());
        if (points.size() >= 2) {
            e.ax = points[0].toArray()[0].toDouble();
            e.ay = points[0].toArray()[1].toDouble();
            e.bx = points[1].toArray()[0].toDouble();
            e.by = points[1].toArray()[1].toDouble();
        }
        if (points.size() >= 3) {
            e.cx = points[2].toArray()[0].toDouble();
            e.cy = points[2].toArray()[1].toDouble();
        }
        read(g, "id", e.id);
        read(g, "name", e.name);
        read(g, "exposureEV", e.exposureEV);
        read(g, "enabled", e.enabled);
        const QString shape = g.value("shape").toString();
        if (shape == QLatin1String("oval"))
            e.shape = GradientShape::Oval;
        else if (shape == QLatin1String("linear"))
            e.shape = GradientShape::Linear;
        if (g.value("feather").isDouble())
            e.feather = g.value("feather").toDouble();
        if (g.value("inverted").isBool())
            e.inverted = g.value("inverted").toBool();
        r.gradients.push_back(e);
    }
    // FrameGeometry is left out of the file at its identity.
    if (o.value("frameGeometry").isObject())
        r.geometry = frameGeometryFromJson(o.value("frameGeometry").toObject());
    r.shaped = !r.geometry.isIdentity();


    read(o, "brightness", r.brightness);
    read(o, "density", r.density);
    read(o, "autoDensity", r.autoDensity);
    read(o, "grade", r.grade);
    read(o, "autoGrade", r.autoGrade);
    read(o, "shadowGrade", r.shadowGrade);
    read(o, "highlightGrade", r.highlightGrade);
    read(o, "shadows", r.shadows);
    read(o, "highlights", r.highlights);
    read(o, "toe", r.toe);
    read(o, "shoulder", r.shoulder);
    read(o, "toeWidth", r.toeWidth);
    read(o, "shoulderWidth", r.shoulderWidth);
    read(o, "snap", r.snap);
    read(o, "gradeTrim", r.gradeTrim);
    read(o, "toeTrim", r.toeTrim);
    read(o, "shoulderTrim", r.shoulderTrim);
    read(o, "snapTrim", r.snapTrim);
    read(o, "filterShiftY", r.filterShiftY);
    read(o, "filterShiftM", r.filterShiftM);
    read(o, "shadowCMY", r.shadowCMY);
    read(o, "highlightCMY", r.highlightCMY);
    read(o, "preflashExposure", r.preflashExposure);
    read(o, "preflashY", r.preflashY);
    read(o, "preflashM", r.preflashM);

    read(o, "densityCurveGamma", r.densityCurveGamma);
    read(o, "couplersEnabled", r.couplersEnabled);
    read(o, "couplersAmount", r.couplersAmount);
    read(o, "couplersDiffusion", r.couplersDiffusion);
    read(o, "halationEnabled", r.halationEnabled);
    read(o, "halationAmount", r.halationAmount);
    read(o, "halationScale", r.halationScale);
    read(o, "halationLamps", r.halationLamps);
    read(o, "halationThreshold", r.halationThreshold);
    read(o, "scatterAmount", r.scatterAmount);
    read(o, "scatterScale", r.scatterScale);
    if (o.value("cameraSharpness").isBool())
        r.cameraSharpness = o.value("cameraSharpness").toBool();
    if (o.value("plateBacked").isBool())
        r.plateBacked = o.value("plateBacked").toBool();
    if (o.value("contactPrint").isBool())
        r.contactPrint = o.value("contactPrint").toBool();
    read(o, "plateIntensification", r.plateIntensification);
    read(o, "plateAgeing", r.plateAgeing);
    read(o, "plateStrayLight", r.plateStrayLight);
    read(o, "plateSmoothing", r.plateSmoothing);
    read(o, "plateSmoothingUm", r.plateSmoothingUm);
    read(o, "plateSmoothingEdge", r.plateSmoothingEdge);
    read(o, "plateSmoothingColour", r.plateSmoothingColour);
    read(o, "plateSmoothingColourEdge", r.plateSmoothingColourEdge);
    read(o, "plateSmoothingPasses", r.plateSmoothingPasses);
    read(o, "plateClump", r.plateClump);
    read(o, "plateClumpUm", r.plateClumpUm);
    if (o.value("plateClumpCarbon").isDouble())
        r.plateClumpCarbon = o.value("plateClumpCarbon").toDouble();
    // the earlier switch: Intensified was the default, None a plain plate
    if (o.value("plateIntensified").isBool() && !o.value("plateIntensified").toBool())
        r.plateIntensification = 1;
    if (o.value("plateFormat").isString())
        r.plateFormat = o.value("plateFormat").toString().toStdString();
    read(o, "grainEnabled", r.grainEnabled);
    read(o, "grainAmount", r.grainAmount);
    read(o, "grainScale", r.grainScale);
    read(o, "glareEnabled", r.glareEnabled);
    read(o, "glareAmount", r.glareAmount);
    for (const QJsonValue &v : o.value("masks").toArray()) {
        const QJsonObject j = v.toObject();
        LocalMask m;
        read(j, "id", m.id);
        read(j, "name", m.name);
        std::string shape;
        read(j, "shape", shape);
        m.shape = shape == "oval" ? MaskShape::Oval : shape == "gradient" ? MaskShape::Gradient : MaskShape::Polygon;
        for (const QJsonValue &p : j.value("points").toArray())     // CGPoint: [x, y]
            m.points.push_back({p.toArray()[0].toDouble(), p.toArray()[1].toDouble()});
        read(j, "stops", m.stops);
        read(j, "feather", m.feather);
        read(j, "grade", m.grade);
        read(j, "inverted", m.inverted);
        read(j, "enabled", m.enabled);
        r.masks.push_back(m);
    }
    const auto lens = o.value("lensSimulation").toObject();
    for (const LensControl &p : lensControls) {
        const double value = lens.value(p.key).toDouble(r.lens.*p.member);
        if (std::isfinite(value))
            r.lens.*p.member = std::clamp(p.member == &LensSimulation::blades ? std::round(value) : value, p.low, p.high);
    }
    // Edits saved before the vignetting control keep their original look.
    if (!lens.isEmpty() && !lens.contains("vignetting"))
        r.lens.vignetting = 0;
    // Edits saved before the soft-focus ring were rendered at its softest.
    if (!lens.isEmpty() && !lens.contains("softFocus"))
        r.lens.softFocus = 100;
    read(lens, "enabled", r.lens.enabled);
    read(lens, "inverted", r.lens.inverted);
    read(lens, "guides", r.lens.guides);
    // Edits from before the single Highlight boost slider keep their EV,
    // threshold and knee. New and reset edits start in simple mode at 100 %.
    if (!lens.isEmpty() && !lens.contains("highlightBoost") && !lens.contains("advancedHighlights"))
        r.lens.advancedHighlights = true;
    read(lens, "advancedHighlights", r.lens.advancedHighlights);
    read(lens, "highlightFollowsPrint", r.lens.highlightFollowsPrint);
    // Edits from before the Diffraction stars switch drew stars wherever
    // their slider was above 0; they keep them.
    if (!lens.isEmpty() && !lens.contains("stars"))
        r.lens.stars = r.lens.starGain > 0;
    read(lens, "stars", r.lens.stars);
    read(lens, "addBlur", r.lens.addBlur);
    read(lens, "falloffLocked", r.lens.falloffLocked);
    read(lens, "focusShapeOn", r.lens.focusShapeOn);
    r.lens.falloffMode = std::clamp(lens.value("falloffShape").toInt(), 0, 1);
    r.lens.sharpFrom = std::clamp(lens.value("sharpAreaFrom").toInt(), 0, 1);
    for (const QJsonValue &v : lens.value("focusMasks").toArray()) {
        const QJsonObject j = v.toObject();
        FocusMask m;
        read(j, "id", m.id);
        read(j, "name", m.name);
        std::string shape;
        read(j, "shape", shape);
        m.shape = shape == "polygon" ? 0 : shape == "gradient" ? 2 : shape == "brush" ? 3 : shape == "range" ? 4 : 1;
        for (const QJsonValue &p : j.value("points").toArray())
            m.points.push_back({p.toArray()[0].toDouble(), p.toArray()[1].toDouble()});
        for (const QJsonValue &v : j.value("strokes").toArray()) {
            const QJsonObject k = v.toObject();
            FocusBrushStroke stroke;
            for (const QJsonValue &p : k.value("points").toArray())
                stroke.points.push_back({p.toArray()[0].toDouble(), p.toArray()[1].toDouble()});
            read(k, "radius", stroke.radius);
            stroke.radius = std::clamp(stroke.radius, 0.001, 0.5);
            read(k, "subtract", stroke.subtract);
            read(k, "findObject", stroke.smart);
            read(k, "autoMask", stroke.autoMask);
            // what the object model found: its bytes, zlib-packed (qCompress), in base 64
            const QJsonObject found = k.value("found").toObject();
            const int width = found.value("width").toInt(), height = found.value("height").toInt();
            const QByteArray packed = QByteArray::fromBase64(found.value("values").toString().toLatin1());
            const QByteArray values = packed.isEmpty() ? QByteArray() : qUncompress(packed);
            if (width > 0 && height > 0 && width <= 4096 && height <= 4096 && values.size() == qsizetype(width) * height) {
                stroke.found.width = width;
                stroke.found.height = height;
                stroke.found.values.assign(values.begin(), values.end());
            }
            if (!stroke.points.empty())
                m.strokes.push_back(std::move(stroke));
        }
        read(j, "feather", m.feather);
        read(j, "gradientFeather", m.gradientFeather);
        m.gradientFeather = std::clamp(m.gradientFeather, 0.0, 0.25);
        read(j, "featherAlong", m.featherAlong);
        read(j, "objectTolerance", m.objectTolerance);
        m.objectTolerance = std::clamp(m.objectTolerance, 0.0, 100.0);
        // Feather along object's area, packed as a stroke's found is
        if (j.contains("featherArea")) {
            const QJsonObject area = j.value("featherArea").toObject();
            const int width = area.value("width").toInt(), height = area.value("height").toInt();
            const QByteArray packed = QByteArray::fromBase64(area.value("values").toString().toLatin1());
            const QByteArray values = packed.isEmpty() ? QByteArray() : qUncompress(packed);
            if (width > 0 && height > 0 && width <= 4096 && height <= 4096 && values.size() == qsizetype(width) * height) {
                m.featherArea.width = width;
                m.featherArea.height = height;
                m.featherArea.values.assign(values.begin(), values.end());
                read(area, "for", m.featherFor);
            }
        }
        read(j, "inverted", m.inverted);
        read(j, "enabled", m.enabled);
        if (j.contains("amount")) {
            read(j, "amount", m.amount);
            read(j, "respectFocus", m.respectFocus);
            // "respect" was Respect fall-off's key before Respect focus area was split from it
            if (!j.contains("respectFalloff"))
                read(j, "respect", m.respectFalloff);
            read(j, "respectFalloff", m.respectFalloff);
            read(j, "adaptive", m.adaptive);
            read(j, "searchRadius", m.searchRadius);
            read(j, "fromPoint", m.fromPoint);
            read(j, "pointX", m.pointX);
            read(j, "pointY", m.pointY);
            read(j, "twoPoints", m.twoPoints);
            read(j, "point2X", m.point2X);
            read(j, "point2Y", m.point2Y);
            read(j, "pointWeight", m.pointWeight);
        } else {
            // Masks saved with Blur 0..100 % and Keep focus area sharp. Kept:
            // Blur's share of the shape's own blur is the deblur side (exact).
            // Not kept: Blur set by itself, inside the focus area as well,
            // which ran from sharp to the full blur: mapped across the whole
            // slider, respecting neither the focus area nor the fall-off.
            double blur = 0;
            bool kept = true;
            read(j, "blur", blur);
            read(j, "keepFocusArea", kept);
            const double root = std::pow(std::clamp(blur, 0.0, 100.0) / 100, 1 / 2.5);
            m.amount = kept ? -100 * (1 - root) : 200 * root - 100;
            m.respectFocus = m.respectFalloff = kept ? 100 : 0;
        }
        // Range (colour and/or lightness) and what it keeps, packed as a stroke's found is
        if (j.contains("range")) {
            const QJsonObject k = j.value("range").toObject();
            read(k, "colour", m.rangeColour);
            read(k, "luminance", m.rangeLuminance);
            for (const QJsonValue &c : k.value("colours").toArray()) {
                const QJsonArray a = c.toArray();
                if (a.size() >= 5)
                    m.rangeColours.push_back({a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toDouble(),
                                              a[4].toDouble(), a.size() >= 6 ? a[5].toInt() : -1});
            }
            read(k, "amount", m.rangeAmount);
            read(k, "low", m.rangeLow);
            read(k, "high", m.rangeHigh);
            read(k, "smooth", m.rangeSmooth);
            m.rangeAmount = std::clamp(m.rangeAmount, 0.0, 100.0);
            m.rangeLow = std::clamp(m.rangeLow, 0.0, 100.0);
            m.rangeHigh = std::clamp(m.rangeHigh, 0.0, 100.0);
            m.rangeSmooth = std::clamp(m.rangeSmooth, 0.0, 100.0);
            const QJsonObject area = k.value("area").toObject();
            const int width = area.value("width").toInt(), height = area.value("height").toInt();
            const QByteArray packed = QByteArray::fromBase64(area.value("values").toString().toLatin1());
            const QByteArray values = packed.isEmpty() ? QByteArray() : qUncompress(packed);
            if (width > 0 && height > 0 && width <= 4096 && height <= 4096 && values.size() == qsizetype(width) * height) {
                m.rangeArea.width = width;
                m.rangeArea.height = height;
                m.rangeArea.values.assign(values.begin(), values.end());
                read(k, "for", m.rangeFor);
            }
        }
        m.amount = std::clamp(m.amount, -100.0, 100.0);
        m.respectFocus = std::clamp(m.respectFocus, 0.0, 100.0);
        m.respectFalloff = std::clamp(m.respectFalloff, 0.0, 100.0);
        m.searchRadius = std::clamp(m.searchRadius, 1.0, 2000.0);
        m.pointX = std::clamp(m.pointX, 0.0, 1.0);
        m.pointY = std::clamp(m.pointY, 0.0, 1.0);
        m.point2X = std::clamp(m.point2X, 0.0, 1.0);
        m.point2Y = std::clamp(m.point2Y, 0.0, 1.0);
        m.pointWeight = std::clamp(m.pointWeight, -100.0, 100.0);
        r.lens.masks.push_back(m);
    }
    // Edits from before the lens format keep their Blur strength, Maximum
    // radius and the profile's own format.
    if (!lens.isEmpty() && !lens.contains("advancedBlur")) {
        r.lens.advancedBlur = true;
        r.lens.format = "native";
    }
    read(lens, "advancedBlur", r.lens.advancedBlur);
    // Edits saved in advanced mode before these flags keep their values.
    r.lens.advancedBlurSet = r.lens.advancedBlur;
    r.lens.advancedHighlightsSet = r.lens.advancedHighlights;
    read(lens, "advancedBlurSet", r.lens.advancedBlurSet);
    read(lens, "advancedHighlightsSet", r.lens.advancedHighlightsSet);
    read(lens, "format", r.lens.format);
    if (r.lens.format != "native" && !lensFormat(r.lens.format)) r.lens.format.clear();
    read(lens, "profileId", r.lens.profileId);
    read(lens, "followFilm", r.lens.followFilm);
    // Without a saved mode the lens keeps its default, Entire image.
    if (lens.contains("mode")) {
        const int renderMode = std::clamp(lens.value("mode").toInt(), 0, 2);
        r.lens.wholeImage = renderMode == 2;
        r.lens.mode = r.lens.wholeImage ? std::clamp(lens.value("focusShape").toInt(), 0, 1) : renderMode;
    }
    // Background / foreground skips the band around zero, where nothing
    // outside the focus mask would blur.
    r.lens.signedDefocus = LensSimulation::withoutDeadZone(r.lens.signedDefocus, -1);
    r.lens.shape = std::clamp(lens.value("shape").toInt(), 0, 1);
    r.lens.preset = std::clamp(lens.value("preset").toInt(), 0, 8);
    if (o.value("effects").isObject())
        r.effects = glowLookFromJson(o.value("effects").toObject());
    if (o.value("curves").isObject())
        r.curves = printCurvesFromJson(o.value("curves").toObject());
    if (o.value("scanFilm").isBool())
        r.scanFilm = o.value("scanFilm").toBool();
    read(o, "normalizeToBase", r.normalizeToBase);
    read(o, "lensOnly", r.lensOnly);
    read(o, "outputColorSpace", r.outputColorSpace);
    read(o, "outputColorSpaceChosen", r.outputColorSpaceChosen);
    read(o, "gamutCompress", r.gamutCompress);
    read(o, "filmFormat", r.filmFormat);
    if (o.value("processingTemperature").isDouble())
        r.processingTemperature = o.value("processingTemperature").toDouble();
    return r;
}

namespace {

QJsonObject trim(const RGBTrim &t)
{
    return {{"red", t.red}, {"green", t.green}, {"blue", t.blue}};
}

QJsonObject cmy(const CMYOffset &c)
{
    return {{"cyan", c.cyan}, {"magenta", c.magenta}, {"yellow", c.yellow}};
}

QJsonArray masks(const std::vector<LocalMask> &all)
{
    QJsonArray out;
    for (const LocalMask &m : all) {
        QJsonArray points;
        for (const PointD &p : m.points)
            points.append(QJsonArray{p.x, p.y});
        out.append(QJsonObject{{"id", QString::fromStdString(m.id.empty() ? newIdentifier() : m.id)},
                               {"name", QString::fromStdString(m.name)},
                               {"shape", QString::fromStdString(maskShapeName(m.shape))},
                               {"points", points},
                               {"stops", m.stops},
                               {"feather", m.feather},
                               {"grade", m.grade},
                               {"inverted", m.inverted},
                               {"enabled", m.enabled}});
    }
    return out;
}

} // namespace

std::string maskShapeName(MaskShape shape)
{
    return shape == MaskShape::Oval ? "oval" : shape == MaskShape::Gradient ? "gradient" : "polygon";
}

std::string newIdentifier()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper().toStdString();
}

QJsonObject recipeToJson(const Recipe &r)
{
    auto str = [](const std::string &s) { return QString::fromStdString(s); };
    QJsonObject o{
        {"filmStock", str(r.filmStock)},
        {"printStock", str(r.printStock)},
        {"exposureEV", r.exposureEV},
        {"autoExposure", r.autoExposure},
        {"brightness", r.brightness},
        {"density", r.density},
        {"autoDensity", r.autoDensity},
        {"grade", r.grade},
        {"autoGrade", r.autoGrade},
        {"shadowGrade", r.shadowGrade},
        {"highlightGrade", r.highlightGrade},
        {"shadows", r.shadows},
        {"highlights", r.highlights},
        {"toe", r.toe},
        {"shoulder", r.shoulder},
        {"toeWidth", r.toeWidth},
        {"shoulderWidth", r.shoulderWidth},
        {"snap", r.snap},
        {"gradeTrim", trim(r.gradeTrim)},
        {"toeTrim", trim(r.toeTrim)},
        {"shoulderTrim", trim(r.shoulderTrim)},
        {"snapTrim", trim(r.snapTrim)},
        {"filterShiftY", r.filterShiftY},
        {"filterShiftM", r.filterShiftM},
        {"shadowCMY", cmy(r.shadowCMY)},
        {"highlightCMY", cmy(r.highlightCMY)},
        {"preflashExposure", r.preflashExposure},
        {"preflashY", r.preflashY},
        {"preflashM", r.preflashM},
        {"densityCurveGamma", r.densityCurveGamma},
        {"couplersEnabled", r.couplersEnabled},
        {"couplersAmount", r.couplersAmount},
        {"couplersDiffusion", r.couplersDiffusion},
        {"halationEnabled", r.halationEnabled},
        {"halationAmount", r.halationAmount},
        {"halationScale", r.halationScale},
        {"halationLamps", r.halationLamps},
        {"halationThreshold", r.halationThreshold},
        {"scatterAmount", r.scatterAmount},
        {"scatterScale", r.scatterScale},
        {"grainEnabled", r.grainEnabled},
        {"grainAmount", r.grainAmount},
        {"grainScale", r.grainScale},
        {"glareEnabled", r.glareEnabled},
        {"glareAmount", r.glareAmount},
        {"masks", masks(r.masks)},
        {"normalizeToBase", r.normalizeToBase},
        {"outputColorSpace", str(r.outputColorSpace)},
        {"gamutCompress", r.gamutCompress},
        {"filmFormat", str(r.filmFormat)},
    };
    if (r.lensOnly)
        o.insert("lensOnly", true);
    if (r.outputColorSpaceChosen)
        o.insert("outputColorSpaceChosen", true);
    if (r.lensFilter)
        o.insert("lensFilter", str(*r.lensFilter));
    if (!r.gradients.empty()) {
        QJsonArray gradients;
        for (const ExposureGradient &g : r.gradients) {
            QJsonArray points;
            if (g.points >= 2)
                points = {QJsonArray{g.ax, g.ay}, QJsonArray{g.bx, g.by}};
            if (g.points >= 3)
                points.append(QJsonArray{g.cx, g.cy});
            QJsonObject o{{"id", str(g.id.empty() ? newIdentifier() : g.id)},
                          {"name", str(g.name)},
                          {"points", points},
                          {"exposureEV", g.exposureEV},
                          {"enabled", g.enabled}};
            // the optionals only where they are set, as the Mac's encoder
            if (g.shape)
                o.insert("shape", *g.shape == GradientShape::Oval ? "oval" : "linear");
            if (g.feather)
                o.insert("feather", *g.feather);
            if (g.inverted)
                o.insert("inverted", *g.inverted);
            gradients.append(o);
        }
        o.insert("exposureGradients", gradients);
    }
    if (r.cameraSharpness)
        o.insert("cameraSharpness", *r.cameraSharpness);
    if (r.plateBacked)
        o.insert("plateBacked", *r.plateBacked);
    if (r.contactPrint)
        o.insert("contactPrint", *r.contactPrint);
    o.insert("plateIntensification", r.plateIntensification);
    o.insert("plateAgeing", r.plateAgeing);
    if (r.plateStrayLight != 0)
        o.insert("plateStrayLight", r.plateStrayLight);
    if (r.plateSmoothing != 0 || r.plateSmoothingColour != 0)
        for (const auto &[key, value] : {std::pair{"plateSmoothing", r.plateSmoothing},
                                         std::pair{"plateSmoothingUm", r.plateSmoothingUm},
                                         std::pair{"plateSmoothingEdge", r.plateSmoothingEdge},
                                         std::pair{"plateSmoothingColour", r.plateSmoothingColour},
                                         std::pair{"plateSmoothingColourEdge", r.plateSmoothingColourEdge},
                                         std::pair{"plateSmoothingPasses", r.plateSmoothingPasses}})
            o.insert(QLatin1StringView(key), value);
    if (r.plateClump != 0 || r.plateClumpCarbon.value_or(0) != 0) {
        o.insert("plateClump", r.plateClump);
        o.insert("plateClumpUm", r.plateClumpUm);
    }
    if (r.plateClumpCarbon)
        o.insert("plateClumpCarbon", *r.plateClumpCarbon);
    if (r.plateFormat)
        o.insert("plateFormat", QString::fromStdString(*r.plateFormat));
    if (r.scanFilm)
        o.insert("scanFilm", *r.scanFilm);
    if (r.processingTemperature)
        o.insert("processingTemperature", *r.processingTemperature);
    // left out at its identity, as the Mac's
    if (!r.geometry.isIdentity())
        o.insert("frameGeometry", frameGeometryToJson(r.geometry));
    // The simple Highlight boost's reading of the frame is runtime-only.
    LensSimulation saved = r.lens;
    saved.scene.reset();
    saved.photoFocal35 = 0;
    saved.sceneFocusMetres = 0;
    saved.photoShutter = saved.photoIso = saved.photoFNumber = 0;
    saved.photoWidestAperture = saved.photoSensorDiagonalMm = 0;
    saved.printContrastRatio = 0;
    if (saved != LensSimulation{}) {
        QJsonObject lens{{"enabled", r.lens.enabled}, {"mode", r.lens.renderMode()}, {"shape", r.lens.shape},
                         {"inverted", r.lens.inverted}, {"guides", r.lens.guides}, {"preset", r.lens.preset},
                         {"advancedHighlights", r.lens.advancedHighlights},
                         {"highlightFollowsPrint", r.lens.highlightFollowsPrint},
                         {"stars", r.lens.stars},
                         {"addBlur", r.lens.addBlur},
                         {"falloffLocked", r.lens.falloffLocked},
                         {"focusShapeOn", r.lens.focusShapeOn},
                         {"falloffShape", r.lens.falloffMode},
                         {"sharpAreaFrom", r.lens.sharpFrom},
                         {"advancedBlur", r.lens.advancedBlur},
                         {"advancedBlurSet", r.lens.advancedBlurSet},
                         {"advancedHighlightsSet", r.lens.advancedHighlightsSet}};
        if (!r.lens.format.empty()) lens.insert("format", QString::fromStdString(r.lens.format));
        for (const LensControl &p : lensControls)
            lens.insert(p.key, r.lens.*p.member);
        if (r.lens.wholeImage) lens.insert("focusShape", r.lens.mode);
        if (!r.lens.profileId.empty()) lens.insert("profileId", QString::fromStdString(r.lens.profileId));
        if (r.lens.followFilm) lens.insert("followFilm", true);
        if (!r.lens.masks.empty()) {
            QJsonArray focusMasks;
            for (const FocusMask &m : r.lens.masks) {
                QJsonArray points;
                for (const FocusMaskPoint &p : m.points)
                    points.append(QJsonArray{p.x, p.y});
                QJsonArray strokes;
                for (const FocusBrushStroke &stroke : m.strokes) {
                    QJsonArray line;
                    for (const FocusMaskPoint &p : stroke.points)
                        line.append(QJsonArray{p.x, p.y});
                    QJsonObject k{{"points", line}, {"radius", stroke.radius}, {"subtract", stroke.subtract},
                                  {"findObject", stroke.smart}};
                    if (stroke.autoMask)
                        k.insert("autoMask", true);
                    if ((stroke.smart || stroke.autoMask) && !stroke.found.empty()) {
                        const QByteArray values(reinterpret_cast<const char *>(stroke.found.values.data()),
                                                qsizetype(stroke.found.values.size()));
                        k.insert("found", QJsonObject{{"width", stroke.found.width},
                                                      {"height", stroke.found.height},
                                                      {"values", QString::fromLatin1(qCompress(values, 9).toBase64())}});
                    }
                    strokes.append(k);
                }
                QJsonObject mask{{"id", QString::fromStdString(m.id.empty() ? newIdentifier() : m.id)},
                                              {"name", QString::fromStdString(m.name)},
                                              {"shape", m.shape == 0 ? "polygon" : m.shape == 2 ? "gradient" : m.shape == 3 ? "brush" : m.shape == 4 ? "range" : "oval"},
                                              {"points", points},
                                              {"amount", m.amount},
                                              {"respectFocus", m.respectFocus},
                                              {"respectFalloff", m.respectFalloff},
                                              {"adaptive", m.adaptive}, {"searchRadius", m.searchRadius},
                                              {"fromPoint", m.fromPoint}, {"pointX", m.pointX}, {"pointY", m.pointY},
                                              {"feather", m.feather},
                                              {"inverted", m.inverted},
                                              {"enabled", m.enabled}};
                if (!strokes.isEmpty())
                    mask.insert("strokes", strokes);
                if (m.twoPoints) {
                    mask.insert("twoPoints", true);
                    mask.insert("point2X", m.point2X);
                    mask.insert("point2Y", m.point2Y);
                    mask.insert("pointWeight", m.pointWeight);
                }
                if (m.gradientFeather > 0)
                    mask.insert("gradientFeather", m.gradientFeather);
                if (m.featherAlong || m.objectTolerance != FocusMask{}.objectTolerance) {
                    mask.insert("featherAlong", m.featherAlong);
                    mask.insert("objectTolerance", m.objectTolerance);
                }
                if (m.featherAlong && !m.featherArea.empty() && !m.featherFor.empty()) {
                    const QByteArray values(reinterpret_cast<const char *>(m.featherArea.values.data()),
                                            qsizetype(m.featherArea.values.size()));
                    mask.insert("featherArea", QJsonObject{{"width", m.featherArea.width}, {"height", m.featherArea.height},
                                                           {"values", QString::fromLatin1(qCompress(values, 9).toBase64())},
                                                           {"for", QString::fromStdString(m.featherFor)}});
                }
                if (m.ranged() || !m.rangeColours.empty()) {
                    QJsonArray colours;
                    for (const FocusRangeColour &c : m.rangeColours)
                        colours.append(QJsonArray{c.l, c.a, c.b, c.x, c.y, c.shown});
                    QJsonObject range{{"colour", m.rangeColour}, {"luminance", m.rangeLuminance}, {"colours", colours},
                                      {"amount", m.rangeAmount}, {"low", m.rangeLow}, {"high", m.rangeHigh},
                                      {"smooth", m.rangeSmooth}};
                    if (!m.rangeArea.empty() && !m.rangeFor.empty()) {
                        const QByteArray values(reinterpret_cast<const char *>(m.rangeArea.values.data()),
                                                qsizetype(m.rangeArea.values.size()));
                        range.insert("area", QJsonObject{{"width", m.rangeArea.width}, {"height", m.rangeArea.height},
                                                         {"values", QString::fromLatin1(qCompress(values, 9).toBase64())}});
                        range.insert("for", QString::fromStdString(m.rangeFor));
                    }
                    mask.insert("range", range);
                }
                focusMasks.append(mask);
            }
            lens.insert("focusMasks", focusMasks);
        }
        o.insert("lensSimulation", lens);
    }
    if (r.effects)
        o.insert("effects", glowLookToJson(*r.effects));
    if (r.curves)
        o.insert("curves", printCurvesToJson(*r.curves));
    return o;
}

std::string Recipe::plateFormatKey() const
{
    for (const PlateFormat &f : plateFormats)
        if (plateFormat && *plateFormat == f.key)
            return f.key;
    return "4x5";
}

std::pair<double, double> Recipe::plateFrameMM() const
{
    const std::string key = plateFormatKey();
    for (const PlateFormat &f : plateFormats)
        if (key == f.key)
            return {f.longMM, f.shortMM};
    return {120, 96};
}

double Recipe::plateGlassMM() const
{
    const std::string key = plateFormatKey();
    for (const PlateFormat &f : plateFormats)
        if (key == f.key)
            return f.glassMM;
    return 1.5;
}
