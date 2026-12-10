// Brush masks and the object model: the Document's part of a focus mask
// painted with a brush (FocusMask shape 3, LensSimulation.h).
//
// A freehand stroke is drawn by the engine itself (FocusField::brushCoverage).
// A Find object stroke asks the object model, SAM 2.1, for the thing it was
// drawn over. The model runs in flx-depth (tools/depth, ObjectFinder.h), a
// program of its own as for the depth map, kept running while pictures are
// brushed: it reads a picture once (a second or two) and then answers each
// stroke in a fraction of a second. What it found goes into the stroke, and
// so into the picture's settings: a picture opens with its objects without
// the model, and the same on any computer.

#include "Document.h"
#include "Duplicates.h"
#include "AppleRendering.h"
#include "AppSettings.h"
#include "DebugLog.h"
#include "DepthSwitch.h"
#include "FocusField.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QThreadPool>

#include <algorithm>
#include <cmath>

namespace {

// The frame the model reads: it squeezes it to 1024 pixels a side, so a
// little more than that is all it needs.
constexpr int kObjectFrameLongEdge = 1536;

// The object model: SAM 2.1 (Hiera large) as samexporter exports it, an
// encoder and a decoder. Where the environment variable FLX_OBJECT_MODEL
// says, else beside the app (models\sam2.1-hiera-large, where the
// installer's optional step unpacks it), else in the app's data folder
// (Models\sam2.1-hiera-large, where the app's own download unpacks it).
// The files are encoder.onnx and decoder.onnx, or as the published zip
// names them (sam2.1_hiera_large.encoder.onnx, ...) in that folder or one
// below it.
struct ObjectModel
{
    QString encoder, decoder;
};

ObjectModel objectModelIn(const QString &folder)
{
    ObjectModel found;
    QDirIterator files(folder, {QStringLiteral("*encoder.onnx"), QStringLiteral("*decoder.onnx")}, QDir::Files,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString file = files.next();
        // no deeper than one folder below
        if (QDir(folder).relativeFilePath(file).count(QLatin1Char('/')) > 1)
            continue;
        QString &slot = file.endsWith(QStringLiteral("encoder.onnx")) ? found.encoder : found.decoder;
        // encoder.onnx itself before a longer name
        if (slot.isEmpty() || QFileInfo(file).fileName().size() < QFileInfo(slot).fileName().size())
            slot = file;
    }
    return found;
}

ObjectModel objectModel()
{
    const QString name = QStringLiteral("sam2.1-hiera-large");
    const QString elsewhere = qEnvironmentVariable("FLX_OBJECT_MODEL");
    QStringList folders;
    if (!elsewhere.isEmpty())
        folders << elsewhere;
    else
        folders << QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("models/") + name)
                << QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("Models/") + name);
    for (const QString &folder : folders) {
        const ObjectModel m = objectModelIn(folder);
        if (!m.encoder.isEmpty() && !m.decoder.isEmpty())
            return m;
    }
    return {};
}

// A stroke's place in what was found: the picture and the line it was drawn
// along. Whether it adds or takes away does not change what it is over.
QString objectKey(const QString &picture, const FocusBrushStroke &stroke)
{
    QByteArray line;
    for (const FocusMaskPoint &p : stroke.points)
        line += QByteArray::number(p.x, 'g', 9) + ',' + QByteArray::number(p.y, 'g', 9) + ';';
    line += QByteArray::number(stroke.radius, 'g', 9);
    return picture + QLatin1Char('#')
           + QString::fromLatin1(QCryptographicHash::hash(line, QCryptographicHash::Sha1).toHex());
}

// What the model is told of a stroke: a box around all the brush went over,
// and up to eight points along its line on the thing. A stroke over a thing
// is taken to cover most of it, as in Lightroom's object selection.
QString prompt(const FocusBrushStroke &stroke, int frameWidth, int frameHeight)
{
    const double shortSide = std::min(frameWidth, frameHeight);
    const double rx = stroke.radius * shortSide / std::max(frameWidth, 1);
    const double ry = stroke.radius * shortSide / std::max(frameHeight, 1);
    double x0 = 1, y0 = 1, x1 = 0, y1 = 0;
    for (const FocusMaskPoint &p : stroke.points) {
        x0 = std::min(x0, p.x - rx);
        y0 = std::min(y0, p.y - ry);
        x1 = std::max(x1, p.x + rx);
        y1 = std::max(y1, p.y + ry);
    }
    x0 = std::clamp(x0, 0.0, 1.0);
    y0 = std::clamp(y0, 0.0, 1.0);
    x1 = std::clamp(x1, 0.0, 1.0);
    y1 = std::clamp(y1, 0.0, 1.0);
    // points spread evenly along the line, by its length on the frame
    std::vector<double> along{0};
    for (size_t i = 1; i < stroke.points.size(); ++i)
        along.push_back(along.back() + std::hypot((stroke.points[i].x - stroke.points[i - 1].x) * frameWidth,
                                                  (stroke.points[i].y - stroke.points[i - 1].y) * frameHeight));
    const int count = stroke.points.size() < 2 || along.back() <= 0 ? 1 : 8;
    QStringList words;
    words << QStringLiteral("%1 %2 2").arg(x0, 0, 'f', 6).arg(y0, 0, 'f', 6)
          << QStringLiteral("%1 %2 3").arg(x1, 0, 'f', 6).arg(y1, 0, 'f', 6);
    for (int k = 0; k < count; ++k) {
        const double at = count == 1 ? 0 : along.back() * (k + 0.5) / count;
        size_t i = 1;
        while (i < along.size() - 1 && along[i] < at)
            ++i;
        double x = stroke.points.front().x, y = stroke.points.front().y;
        if (stroke.points.size() > 1) {
            const double span = along[i] - along[i - 1];
            const double t = span > 0 ? (at - along[i - 1]) / span : 0;
            x = stroke.points[i - 1].x + (stroke.points[i].x - stroke.points[i - 1].x) * t;
            y = stroke.points[i - 1].y + (stroke.points[i].y - stroke.points[i - 1].y) * t;
        }
        words << QStringLiteral("%1 %2 1").arg(x, 0, 'f', 6).arg(y, 0, 'f', 6);
    }
    return QString::number(words.size()) + QLatin1Char(' ') + words.join(QLatin1Char(' '));
}

// CIELAB (D65) of an 8-bit sRGB colour.
void toLab(uint8_t r8, uint8_t g8, uint8_t b8, float *lab)
{
    const auto linear = [](uint8_t v) {
        const double c = v / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double r = linear(r8), g = linear(g8), b = linear(b8);
    const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    const auto f = [](double t) { return t > 216.0 / 24389 ? std::cbrt(t) : (24389.0 / 27 * t + 16) / 116; };
    lab[0] = float(116 * f(y) - 16);
    lab[1] = float(500 * (f(x) - f(y)));
    lab[2] = float(200 * (f(y) - f(z)));
}

// Auto Mask: what the brush went over that has about the colour of the
// line under the brush's middle where it passed, and is joined to that
// line through such colour: a stroke along an edge stays on its side. A
// difference in colour of up to 10 (CIE76) counts in full, from 20 not at
// all; the brush's own edge is a pixel soft.
FocusObject autoMaskArea(const FocusBrushStroke &stroke, const std::vector<float> &lab, int width, int height)
{
    FocusObject out;
    out.width = width;
    out.height = height;
    out.values.assign(size_t(width) * height, 0);
    if (stroke.points.empty() || lab.size() != size_t(width) * height * 3)
        return out;
    const double radius = std::max(stroke.radius * std::min(width, height), 0.5);
    std::vector<std::pair<double, double>> line;
    for (const FocusMaskPoint &p : stroke.points)
        line.push_back({p.x * width, p.y * height});
    if (line.size() == 1)
        line.push_back(line.front());
    double x0 = width, y0 = height, x1 = 0, y1 = 0;
    for (const auto &[x, y] : line) {
        x0 = std::min(x0, x - radius - 1);
        y0 = std::min(y0, y - radius - 1);
        x1 = std::max(x1, x + radius + 1);
        y1 = std::max(y1, y + radius + 1);
    }
    const int bx0 = std::max(int(x0), 0), by0 = std::max(int(y0), 0);
    const int bx1 = std::min(int(std::ceil(x1)), width - 1), by1 = std::min(int(std::ceil(y1)), height - 1);
    if (bx1 < bx0 || by1 < by0)
        return out;
    const int bw = bx1 - bx0 + 1, bh = by1 - by0 + 1;
    // the colour of the line at a point of it: the pixel there alone (the
    // map is already a mean of the picture's pixels; a wider mean at an
    // edge mixed both sides into a colour neither has)
    const auto colourAt = [&](double fx, double fy, float *c) {
        const int cx = std::clamp(int(fx), 0, width - 1), cy = std::clamp(int(fy), 0, height - 1);
        const float *v = &lab[(size_t(cy) * width + cx) * 3];
        c[0] = v[0];
        c[1] = v[1];
        c[2] = v[2];
    };
    std::vector<float> disc(size_t(bw) * bh, 0.0f), alike(size_t(bw) * bh, 0.0f);
    std::vector<uint8_t> onLine(size_t(bw) * bh, 0);
    for (int y = by0; y <= by1; ++y) {
        for (int x = bx0; x <= bx1; ++x) {
            const double px = x + 0.5, py = y + 0.5;
            double best = 1e30, nx = line.front().first, ny = line.front().second;
            for (size_t s = 0; s + 1 < line.size(); ++s) {
                const auto [ax, ay] = line[s];
                const auto [qx, qy] = line[s + 1];
                const double dx = qx - ax, dy = qy - ay, length2 = dx * dx + dy * dy;
                const double t = length2 > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / length2, 0.0, 1.0) : 0.0;
                const double d2 = (px - ax - t * dx) * (px - ax - t * dx) + (py - ay - t * dy) * (py - ay - t * dy);
                if (d2 < best) {
                    best = d2;
                    nx = ax + t * dx;
                    ny = ay + t * dy;
                }
            }
            const double distance = std::sqrt(best);
            const size_t i = size_t(y - by0) * bw + (x - bx0);
            disc[i] = float(std::clamp(radius - distance + 0.5, 0.0, 1.0));
            if (disc[i] <= 0)
                continue;
            float reference[3];
            colourAt(nx, ny, reference);
            const float *v = &lab[(size_t(y) * width + x) * 3];
            const double difference = std::sqrt((v[0] - reference[0]) * (v[0] - reference[0])
                                                + (v[1] - reference[1]) * (v[1] - reference[1])
                                                + (v[2] - reference[2]) * (v[2] - reference[2]));
            alike[i] = float(std::clamp((20 - difference) / 10, 0.0, 1.0));
            onLine[i] = distance <= 1.0;
        }
    }
    // joined to the line through what is alike
    std::vector<uint8_t> reached(size_t(bw) * bh, 0);
    std::vector<int> todo;
    for (size_t i = 0; i < onLine.size(); ++i)
        if (onLine[i] && alike[i] > 0.3f) {
            reached[i] = 1;
            todo.push_back(int(i));
        }
    while (!todo.empty()) {
        const int i = todo.back();
        todo.pop_back();
        const int x = i % bw, y = i / bw;
        const int next[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (const auto &n : next) {
            if (n[0] < 0 || n[1] < 0 || n[0] >= bw || n[1] >= bh)
                continue;
            const int j = n[1] * bw + n[0];
            if (!reached[size_t(j)] && disc[size_t(j)] > 0 && alike[size_t(j)] > 0.3f) {
                reached[size_t(j)] = 1;
                todo.push_back(j);
            }
        }
    }
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x) {
            const size_t i = size_t(y) * bw + x;
            if (reached[i])
                out.values[size_t(y + by0) * width + (x + bx0)] = uint8_t(std::lround(disc[i] * alike[i] * 255));
        }
    return out;
}

// A map at twice the field's size brought to the field's: each pixel the
// mean of the four it covers, so an edge that runs through it counts by how
// much of it lies inside.
FocusObject halved(const FocusObject &twice, int width, int height)
{
    FocusObject out;
    out.width = width;
    out.height = height;
    out.values.assign(size_t(width) * height, 0);
    if (twice.width != 2 * width || twice.height != 2 * height)
        return out;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const auto v = [&](int xx, int yy) { return int(twice.values[size_t(yy) * twice.width + xx]); };
            out.values[size_t(y) * width + x] =
                uint8_t((v(2 * x, 2 * y) + v(2 * x + 1, 2 * y) + v(2 * x, 2 * y + 1) + v(2 * x + 1, 2 * y + 1) + 2) / 4);
        }
    return out;
}

} // namespace

bool Document::rangePicking() const
{
    if (!m_rangePicking || m_selected.empty())
        return false;
    return std::any_of(m_edits.recipe.lens.masks.begin(), m_edits.recipe.lens.masks.end(),
                       [&](const FocusMask &m) { return m.id == m_selected; });
}

void Document::setRangePicking(bool on)
{
    if (on == m_rangePicking)
        return;
    m_rangePicking = on;
    if (on) {
        m_brushing = false;
        m_blurPicking = false;
        // the picture in CIELAB, read once, so the first click has its colour at once
        if (m_loaded && m_loaded->key.path == duplicates::file(m_file)) {
            int fieldWidth = 0, fieldHeight = 0;
            FocusField::fieldSizeOf(m_loaded->width, m_loaded->height, fieldWidth, fieldHeight);
            readAutoFrame(m_file, 2 * fieldWidth, 2 * fieldHeight);
        }
    }
    emit changed();
}

bool Document::blurPicking() const
{
    if (!m_blurPicking || m_selected.empty())
        return false;
    return std::any_of(m_edits.recipe.lens.masks.begin(), m_edits.recipe.lens.masks.end(),
                       [&](const FocusMask &m) { return m.id == m_selected; });
}

void Document::setBlurPicking(bool on, int point)
{
    if (on == m_blurPicking && (!on || point == m_blurPickingPoint))
        return;
    m_blurPicking = on;
    m_blurPickingPoint = point == 2 ? 2 : 1;
    if (on) {
        m_brushing = false;
        m_rangePicking = false;
    }
    emit changed();
}

void Document::pickBlurPoint(double fx, double fy)
{
    if (m_selected.empty())
        return;
    Recipe r = m_edits.recipe;
    bool found = false;
    for (FocusMask &m : r.lens.masks) {
        if (m.id != m_selected)
            continue;
        m.adaptive = true;
        if (m_blurPickingPoint == 2 && m.fromPoint) {
            m.twoPoints = true;
            m.point2X = std::clamp(fx, 0.0, 1.0);
            m.point2Y = std::clamp(fy, 0.0, 1.0);
        } else {
            m.fromPoint = true;
            m.pointX = std::clamp(fx, 0.0, 1.0);
            m.pointY = std::clamp(fy, 0.0, 1.0);
        }
        found = true;
    }
    m_blurPicking = false;
    if (found)
        setRecipe(r);
    else
        emit changed();
}

void Document::pickRangeColour(double fx, double fy, bool add, int shown)
{
    if (m_selected.empty() || !m_loaded || m_loaded->key.path != duplicates::file(m_file))
        return;
    int fieldWidth = 0, fieldHeight = 0;
    FocusField::fieldSizeOf(m_loaded->width, m_loaded->height, fieldWidth, fieldHeight);
    const int width = 2 * fieldWidth, height = 2 * fieldHeight;
    if (m_autoFrame.picture != m_file || m_autoFrame.width != width || m_autoFrame.height != height) {
        m_pendingPick = PendingPick{m_selected, fx, fy, add, shown};
        readAutoFrame(m_file, width, height);
        return;
    }
    // a 3 x 3 mean of the map, about 9 x 9 of a 40 MP picture's pixels: one
    // speck of a different colour does not set the range
    const int cx = std::clamp(int(fx * width), 0, width - 1), cy = std::clamp(int(fy * height), 0, height - 1);
    double c[3] = {0, 0, 0};
    int n = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= width || y >= height)
                continue;
            const float *v = &m_autoFrame.lab[(size_t(y) * width + x) * 3];
            c[0] += v[0];
            c[1] += v[1];
            c[2] += v[2];
            ++n;
        }
    Recipe r = m_edits.recipe;
    bool found = false;
    for (FocusMask &m : r.lens.masks) {
        if (m.id != m_selected)
            continue;
        const FocusRangeColour colour{c[0] / n, c[1] / n, c[2] / n, fx, fy, shown};
        if (!add)
            m.rangeColours.clear();
        if (m.rangeColours.size() >= 5)
            m.rangeColours.erase(m.rangeColours.begin());
        m.rangeColours.push_back(colour);
        m.rangeColour = true;
        found = true;
    }
    if (!found)
        return;
    m_history->named(add ? "Add Range Colour" : "Pick Range Colour", [&] { setRecipe(r); });
    considerObjects();
}

void Document::removeRangeColour(int index)
{
    Recipe r = m_edits.recipe;
    bool changed = false;
    for (FocusMask &m : r.lens.masks) {
        if (m.id != m_selected)
            continue;
        if (index < 0 && !m.rangeColours.empty()) {
            m.rangeColours.clear();
            changed = true;
        } else if (index >= 0 && index < int(m.rangeColours.size())) {
            m.rangeColours.erase(m.rangeColours.begin() + index);
            changed = true;
        }
    }
    if (!changed)
        return;
    m_history->named(index < 0 ? "Clear Range Colours" : "Remove Range Colour", [&] { setRecipe(r); });
    considerObjects();
}

bool Document::objectsCanBeFound()
{
    return QFileInfo(depthRunnerFile()).isFile() && !objectModel().encoder.isEmpty();
}

void Document::addBrushMask()
{
    Recipe r = m_edits.recipe;
    FocusMask m;
    m.id = newIdentifier();
    m.shape = 3;
    m.name = numberedName(QStringLiteral("Brush"), r.lens.masks);
    // a painted edge is its own: only a little feather on top of it
    m.feather = 0.005;
    // a new mask deblurs: most are painted over what should stay sharp
    m.amount = -100;
    r.lens.masks.push_back(m);
    m_selected = m.id;
    m_brushing = true;
    if (m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    setRecipe(r);
}

void Document::addRangeMask(bool lightness)
{
    Recipe r = m_edits.recipe;
    FocusMask m;
    m.id = newIdentifier();
    m.shape = 4;
    m.name = numberedName(lightness ? QStringLiteral("Lightness") : QStringLiteral("Colour"), r.lens.masks);
    m.feather = 0;
    m.amount = -100;
    m.rangeColour = !lightness;
    m.rangeLuminance = lightness;
    if (lightness)
        m.rangeLow = 50;
    r.lens.masks.push_back(m);
    m_selected = m.id;
    m_brushing = false;
    if (m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    setRecipe(r);
    setRangePicking(!lightness);
    if (lightness)
        considerObjects();
}

bool Document::brushing() const
{
    // picking a range colour or a blur takes the clicks while it is on
    if (!m_brushing || m_selected.empty() || m_rangePicking || m_blurPicking)
        return false;
    for (const FocusMask &m : m_edits.recipe.lens.masks)
        if (m.id == m_selected)
            return m.shape == 3 || m.shape == 4;
    return false;
}

void Document::setBrushing(bool on)
{
    if (on == m_brushing && !(on && (m_rangePicking || m_blurPicking)))
        return;
    m_brushing = on;
    if (on) {
        m_rangePicking = false;
        m_blurPicking = false;
    }
    emit changed();
}

void Document::setBrushSize(double size)
{
    size = std::clamp(size, 0.002, 0.3);
    if (size == m_brushSize)
        return;
    m_brushSize = size;
    appSettings().setValue("focusBrushSize", size);
    emit changed();
}

void Document::setBrushFindsObject(bool on)
{
    if (on == m_brushFinds)
        return;
    m_brushFinds = on;
    appSettings().setValue("focusBrushFindsObject", on);
    if (on && m_brushAutoMask) {
        m_brushAutoMask = false;
        appSettings().setValue("focusBrushAutoMask", false);
    }
    emit changed();
}

void Document::setDeblurTint(int mode, const QColor &colour)
{
    mode = std::clamp(mode, 0, 3);
    if (mode == m_deblurTint && (!colour.isValid() || colour == m_deblurTintColour))
        return;
    m_deblurTint = mode;
    appSettings().setValue("deblurTint", mode);
    if (colour.isValid()) {
        m_deblurTintColour = colour;
        appSettings().setValue("deblurTintColour", colour.name());
    }
    emit changed();
}

void Document::setBrushAutoMask(bool on)
{
    if (on == m_brushAutoMask)
        return;
    m_brushAutoMask = on;
    appSettings().setValue("focusBrushAutoMask", on);
    if (on && m_brushFinds) {
        m_brushFinds = false;
        appSettings().setValue("focusBrushFindsObject", false);
    }
    emit changed();
}

// The picture on screen at the focus field's size, in CIELAB: the original
// as Original shows it, upright and uncropped, as the object model reads it.
void Document::readAutoFrame(const QString &picture, int width, int height)
{
    if (!m_loaded || m_loaded->key.path != duplicates::file(picture) || m_autoFrameComing == picture)
        return;
    m_autoFrameComing = picture;
    DecodeKey key = m_loaded->key;
    key.whiteBalance = "as-shot";
    key.maxDimension = std::max(width, height) * 2;
    QMetaObject::invokeMethod(m_engineContext, [this, key, picture, width, height] {
        AutoFrame frame;
        frame.picture = picture;
        try {
            const DecodedPicture decoded = m_engine->decode(key);
            const Dump &pixels = decoded.pixels;
            const size_t count = size_t(pixels.width) * pixels.height;
            std::vector<uint8_t> rgba(count * 4);
            applerendering::toSRGB8(pixels.floats.data(), count, decoded.baselineExposure, decoded.decodedExposure,
                                    decoded.dng, rgba.data(), decoded.mosaic.width > 0);
            // each pixel of the map the mean of the picture's pixels it covers
            frame.width = width;
            frame.height = height;
            frame.lab.assign(size_t(width) * height * 3, 0.0f);
            std::vector<double> sum(size_t(width) * height * 3, 0.0);
            std::vector<int> n(size_t(width) * height, 0);
            for (int y = 0; y < pixels.height; ++y) {
                const int my = std::min(int(int64_t(y) * height / pixels.height), height - 1);
                for (int x = 0; x < pixels.width; ++x) {
                    const int mx = std::min(int(int64_t(x) * width / pixels.width), width - 1);
                    const size_t at = size_t(my) * width + mx;
                    const uint8_t *c = &rgba[(size_t(y) * pixels.width + x) * 4];
                    sum[at * 3] += c[0];
                    sum[at * 3 + 1] += c[1];
                    sum[at * 3 + 2] += c[2];
                    ++n[at];
                }
            }
            for (size_t i = 0; i < n.size(); ++i) {
                const int k = std::max(n[i], 1);
                toLab(uint8_t(std::lround(sum[i * 3] / k)), uint8_t(std::lround(sum[i * 3 + 1] / k)),
                      uint8_t(std::lround(sum[i * 3 + 2] / k)), &frame.lab[i * 3]);
            }
        } catch (const std::exception &e) {
            flxlog::line("objects: no picture for Auto Mask: %s", e.what());
            frame.lab.clear();
        }
        QMetaObject::invokeMethod(this, [this, frame = std::move(frame)]() mutable {
            if (m_autoFrameComing == frame.picture)
                m_autoFrameComing.clear();
            if (frame.lab.empty()) {
                m_objectError = QStringLiteral("the picture could not be read for Auto Mask");
                emit changed();
                return;
            }
            m_autoFrame = std::move(frame);
            considerObjects();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Document::addBrushStroke(const std::string &id, FocusBrushStroke stroke)
{
    if (stroke.points.empty())
        return;
    Recipe r = m_edits.recipe;
    bool found = false;
    for (FocusMask &m : r.lens.masks) {
        if (m.id == id && (m.shape == 3 || m.shape == 4)) {
            m.strokes.push_back(stroke);
            found = true;
        }
    }
    if (!found)
        return;
    m_objectError.clear();
    m_history->named("Brush Stroke", [&] { setRecipe(r); });
    considerObjects();
}

void Document::considerObjects()
{
    if (!m_loaded || m_file.isEmpty() || m_loaded->key.path != duplicates::file(m_file))
        return;
    const QString picture = m_file;
    Recipe r = m_edits.recipe;
    bool filled = false;
    int fieldWidth = 0, fieldHeight = 0;
    FocusField::fieldSizeOf(m_loaded->width, m_loaded->height, fieldWidth, fieldHeight);
    // Auto Mask and ranges read the picture at twice the field's size and
    // bring what they keep down to it, so an edge falls between the field's
    // pixels by how much of each it covers.
    const bool frameReady =
        m_autoFrame.picture == picture && m_autoFrame.width == 2 * fieldWidth && m_autoFrame.height == 2 * fieldHeight;
    if (frameReady && m_pendingPick) {
        const PendingPick pick = *m_pendingPick;
        m_pendingPick.reset();
        if (pick.id == m_selected) {
            pickRangeColour(pick.x, pick.y, pick.add, pick.shown);
            return;
        }
    }
    for (FocusMask &m : r.lens.masks) {
        if (m.ranged()) {
            const std::string key = FocusField::rangeKey(m);
            if (m.rangeFor != key || m.rangeArea.empty()) {
                if (frameReady) {
                    m.rangeArea = halved(FocusField::rangeOf(m, m_autoFrame.lab, m_autoFrame.width, m_autoFrame.height),
                                         fieldWidth, fieldHeight);
                    m.rangeFor = key;
                    filled = true;
                } else {
                    readAutoFrame(picture, 2 * fieldWidth, 2 * fieldHeight);
                }
            }
        }
        if (m.shape != 3 && m.shape != 4)
            continue;
        for (FocusBrushStroke &stroke : m.strokes) {
            if (stroke.autoMask && !stroke.smart && stroke.found.empty()) {
                if (frameReady) {
                    stroke.found = halved(autoMaskArea(stroke, m_autoFrame.lab, m_autoFrame.width, m_autoFrame.height),
                                          fieldWidth, fieldHeight);
                    filled = true;
                } else {
                    readAutoFrame(picture, 2 * fieldWidth, 2 * fieldHeight);
                }
                continue;
            }
            if (!stroke.smart || !stroke.found.empty())
                continue;
            const QString key = objectKey(picture, stroke);
            if (const auto kept = m_objectsFound.find(key); kept != m_objectsFound.end()) {
                stroke.found = kept->second;
                filled = true;
            } else if (!m_objectsFailed.count(key)
                       && std::none_of(m_objectJobs.begin(), m_objectJobs.end(),
                                       [&](const ObjectJob &j) { return j.key == key; })) {
                m_objectJobs.push_back({picture, key, stroke, fieldWidth, fieldHeight});
            }
        }
    }
    // Feather along object: worked out from the picture away from the
    // screen's thread, one mask at a time each (a drag of its slider makes
    // the newest setting next), once what it grows from is all there.
    for (const FocusMask &m : r.lens.masks) {
        if (!m.enabled || !m.featherAlong || m.shape == 2 || FocusField::featherAlongReady(m))
            continue;
        const bool waiting = std::any_of(m.strokes.begin(), m.strokes.end(), [](const FocusBrushStroke &stroke) {
            return (stroke.smart || stroke.autoMask) && stroke.found.empty();
        });
        if (waiting || (m.shape == 4 && (!m.ranged() || m.rangeFor != FocusField::rangeKey(m) || m.rangeArea.empty())))
            continue;
        if (!frameReady) {
            readAutoFrame(picture, 2 * fieldWidth, 2 * fieldHeight);
            continue;
        }
        if (m_featherJobs.count(m.id))
            continue;
        if (m_featherLabPicture != picture || !m_featherLab || m_featherLab->size() != m_autoFrame.lab.size()) {
            m_featherLab = std::make_shared<const std::vector<float>>(m_autoFrame.lab);
            m_featherLabPicture = picture;
        }
        const std::string key = FocusField::featherKey(m);
        m_featherJobs[m.id] = key;
        QThreadPool::globalInstance()->start([this, mask = m, key, picture, lab = m_featherLab, width = 2 * fieldWidth,
                                              height = 2 * fieldHeight, fieldWidth, fieldHeight,
                                              alive = QPointer<Document>(this)] {
            FocusObject area = halved(FocusField::featherAlongOf(mask, *lab, width, height), fieldWidth, fieldHeight);
            if (!alive)
                return;
            QMetaObject::invokeMethod(alive.data(), [this, id = mask.id, key, picture, area = std::move(area)]() mutable {
                m_featherJobs.erase(id);
                if (m_file != picture)
                    return;
                Recipe now = m_edits.recipe;
                bool fits = false;
                for (FocusMask &x : now.lens.masks)
                    if (x.id == id && FocusField::featherKey(x) == key) {
                        x.featherArea = std::move(area);
                        x.featherFor = key;
                        fits = true;
                    }
                // made for the mask as it still is: into the edits without a
                // step of its own; else the newest setting is worked out next
                if (fits)
                    m_history->unrecorded([&] { setRecipe(now); });
                else
                    considerObjects();
            }, Qt::QueuedConnection);
        });
    }
    // What was found goes into the edits without a step of its own: the
    // stroke was the step, and undoing it takes its object along.
    if (filled)
        m_history->unrecorded([&] { setRecipe(r); });
    // strokes of a picture stepped away from are not found (the one the
    // model is busy with finishes)
    const bool busy = m_finderState == FinderState::Reading || m_finderState == FinderState::Finding;
    for (size_t i = busy ? 1 : 0; i < m_objectJobs.size();) {
        if (m_objectJobs[i].picture != picture)
            m_objectJobs.erase(m_objectJobs.begin() + ptrdiff_t(i));
        else
            ++i;
    }
    pumpObjects();
}

void Document::pumpObjects()
{
    if (m_objectJobs.empty())
        return;
    if (!objectsCanBeFound()) {
        objectFailed(QStringLiteral("the object model is not installed"));
        return;
    }
    if (m_finderState == FinderState::Off) {
        m_finder = new QProcess(this);
        m_finder->setObjectName(QStringLiteral("flx-depth objects"));
        m_finder->setProgram(depthRunnerFile());
        const ObjectModel model = objectModel();
        m_finder->setArguments({QStringLiteral("--find-objects"), QStringLiteral("--encoder"), model.encoder,
                                QStringLiteral("--decoder"), model.decoder});
        m_finderOut.clear();
        m_finderPicture.clear();
        m_finderState = FinderState::Starting;
        QProcess *finder = m_finder;
        connect(finder, &QProcess::readyReadStandardOutput, this, [this, finder] {
            if (finder != m_finder)
                return;
            m_finderOut += finder->readAllStandardOutput();
            for (qsizetype end; (end = m_finderOut.indexOf('\n')) >= 0;) {
                const QString line = QString::fromUtf8(m_finderOut.left(end)).trimmed();
                m_finderOut.remove(0, end + 1);
                finderSaid(line);
            }
        });
        const auto ended = [this, finder](const QString &why) {
            if (finder != m_finder)
                return;
            const QString told = QString::fromUtf8(finder->readAllStandardError()).trimmed();
            m_finder = nullptr;
            m_finderState = FinderState::Off;
            m_finderPicture.clear();
            finder->deleteLater();
            objectFailed(told.isEmpty() ? why : told.section(QLatin1Char('\n'), -1));
        };
        connect(finder, &QProcess::finished, this, [ended](int, QProcess::ExitStatus) {
            ended(QStringLiteral("the object model's program stopped"));
        });
        connect(finder, &QProcess::errorOccurred, this, [ended](QProcess::ProcessError problem) {
            if (problem == QProcess::FailedToStart)
                ended(QStringLiteral("the object model's program (flx-depth) could not be started"));
        });
        flxlog::line("objects: starting the object model");
        m_finder->start();
        emit changed();
        return;
    }
    if (m_finderState != FinderState::Idle)
        return;
    const ObjectJob &job = m_objectJobs.front();
    if (m_finderPicture != job.picture) {
        readObjectFrame(job.picture);
        return;
    }
    const QString out = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("flx-objects-%1-found.pgm").arg(QCoreApplication::applicationPid()));
    QFile::remove(out);
    const QString command = QStringLiteral("find %1 %2 %3 %4\n")
                                .arg(job.width)
                                .arg(job.height)
                                .arg(prompt(job.stroke, m_finderFrameSize.width(), m_finderFrameSize.height()), out);
    m_finderState = FinderState::Finding;
    m_finder->write(command.toUtf8());
    emit changed();
}

// The picture as the model reads it: the original as Original shows it,
// upright and uncropped as the lens stage's frame is (the frame the focus
// masks' points are fractions of), as the depth map's (makeDepthMap).
void Document::readObjectFrame(const QString &picture)
{
    if (!m_loaded || m_loaded->key.path != duplicates::file(picture)) {
        // the picture is gone from the screen: its strokes wait for it
        std::erase_if(m_objectJobs, [&](const ObjectJob &j) { return j.picture == picture; });
        pumpObjects();
        return;
    }
    DecodeKey key = m_loaded->key;
    key.whiteBalance = "as-shot";
    key.maxDimension = kObjectFrameLongEdge;
    m_finderState = FinderState::Reading;
    const QString frame = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                              .filePath(QStringLiteral("flx-objects-%1-frame.ppm").arg(QCoreApplication::applicationPid()));
    QMetaObject::invokeMethod(m_engineContext, [this, key, picture, frame] {
        QString error;
        QSize size;
        try {
            const DecodedPicture decoded = m_engine->decode(key);
            const Dump &pixels = decoded.pixels;
            const size_t count = size_t(pixels.width) * pixels.height;
            std::vector<uint8_t> rgba(count * 4);
            applerendering::toSRGB8(pixels.floats.data(), count, decoded.baselineExposure, decoded.decodedExposure,
                                    decoded.dng, rgba.data(), decoded.mosaic.width > 0);
            QByteArray bytes = QByteArrayLiteral("P6\n") + QByteArray::number(pixels.width) + ' '
                               + QByteArray::number(pixels.height) + QByteArrayLiteral("\n255\n");
            const qsizetype header = bytes.size();
            bytes.resize(header + qsizetype(count) * 3);
            char *out = bytes.data() + header;
            for (size_t i = 0; i < count; ++i) {
                out[3 * i] = char(rgba[4 * i]);
                out[3 * i + 1] = char(rgba[4 * i + 1]);
                out[3 * i + 2] = char(rgba[4 * i + 2]);
            }
            QFile file(frame);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size())
                throw std::runtime_error("the picture could not be written for the object model: "
                                         + file.errorString().toStdString());
            size = QSize(pixels.width, pixels.height);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, picture, frame, size, error] {
            if (!m_finder || m_finderState != FinderState::Reading)
                return;
            if (!error.isEmpty()) {
                m_finderState = FinderState::Idle;
                objectFailed(error);
                return;
            }
            m_finderPicture = picture;
            m_finderFrame = frame;
            m_finderFrameSize = size;
            m_finder->write((QStringLiteral("image ") + frame + QLatin1Char('\n')).toUtf8());
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
    emit changed();
}

void Document::finderSaid(const QString &line)
{
    const QString word = line.section(QLatin1Char(' '), 0, 0);
    const QString rest = line.section(QLatin1Char(' '), 1);
    if (word == QStringLiteral("provider")) {
        flxlog::line("objects: the model runs on %s", qPrintable(rest));
    } else if (word == QStringLiteral("loaded")) {
        m_finderState = FinderState::Idle;
        pumpObjects();
    } else if (word == QStringLiteral("ready")) {
        flxlog::line("objects: read %s in %s s", qPrintable(QFileInfo(m_finderPicture).fileName()), qPrintable(rest));
        QFile::remove(m_finderFrame);
        m_finderState = FinderState::Idle;
        pumpObjects();
    } else if (word == QStringLiteral("found") && !m_objectJobs.empty()) {
        const ObjectJob job = m_objectJobs.front();
        m_objectJobs.erase(m_objectJobs.begin());
        m_finderState = FinderState::Idle;
        const QString out = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                .filePath(QStringLiteral("flx-objects-%1-found.pgm").arg(QCoreApplication::applicationPid()));
        QFile file(out);
        QByteArray bytes;
        if (file.open(QIODevice::ReadOnly))
            bytes = file.readAll();
        file.close();
        QFile::remove(out);
        const QByteArray header = QByteArrayLiteral("P5\n") + QByteArray::number(job.width) + ' '
                                  + QByteArray::number(job.height) + QByteArrayLiteral("\n255\n");
        if (!bytes.startsWith(header) || bytes.size() != header.size() + qsizetype(job.width) * job.height) {
            m_objectsFailed.insert(job.key);
            m_objectError = QStringLiteral("the object model's program wrote no object");
        } else {
            FocusObject object;
            object.width = job.width;
            object.height = job.height;
            object.values.assign(bytes.begin() + header.size(), bytes.end());
            m_objectsFound[job.key] = std::move(object);
            flxlog::line("objects: found one, %s", qPrintable(rest));
        }
        considerObjects();
        pulseFocusMaskTint();
        emit changed();
    } else if (word == QStringLiteral("error")) {
        const bool reading = m_finderState == FinderState::Reading;
        m_finderState = FinderState::Idle;
        if (reading)
            m_finderPicture.clear();
        objectFailed(rest);
    }
}

// The stroke the model was asked about (or, before it could be, every
// stroke waiting) is given up: it stays in the mask and covers nothing.
void Document::objectFailed(const QString &why)
{
    flxlog::line("objects: %s", qPrintable(why));
    m_objectError = why;
    if (m_finderState == FinderState::Off || why == QStringLiteral("the object model is not installed")) {
        for (const ObjectJob &j : m_objectJobs)
            m_objectsFailed.insert(j.key);
        m_objectJobs.clear();
    } else if (!m_objectJobs.empty()) {
        m_objectsFailed.insert(m_objectJobs.front().key);
        m_objectJobs.erase(m_objectJobs.begin());
    }
    emit changed();
    pumpObjects();
}
