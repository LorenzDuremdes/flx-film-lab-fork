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
#include "AppleRendering.h"
#include "AppSettings.h"
#include "DebugLog.h"
#include "DepthSwitch.h"
#include "FocusField.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace {

// The frame the model reads: it squeezes it to 1024 pixels a side, so a
// little more than that is all it needs.
constexpr int kObjectFrameLongEdge = 1536;

// The folder of the object model: SAM 2.1 (Hiera large) as samexporter
// exports it, encoder.onnx and decoder.onnx. Where the environment variable
// FLX_OBJECT_MODEL says, else beside the app (models\sam2.1-hiera-large),
// else in the app's data folder (Models\sam2.1-hiera-large).
QString objectModelFolder()
{
    static const QString elsewhere = qEnvironmentVariable("FLX_OBJECT_MODEL");
    if (!elsewhere.isEmpty())
        return elsewhere;
    const QString name = QStringLiteral("sam2.1-hiera-large");
    const QString installed = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("models/") + name);
    if (QFileInfo(QDir(installed).filePath(QStringLiteral("encoder.onnx"))).isFile())
        return installed;
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("Models/") + name);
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

} // namespace

bool Document::objectsCanBeFound()
{
    const QDir folder(objectModelFolder());
    return QFileInfo(depthRunnerFile()).isFile() && QFileInfo(folder.filePath(QStringLiteral("encoder.onnx"))).isFile()
           && QFileInfo(folder.filePath(QStringLiteral("decoder.onnx"))).isFile();
}

void Document::addBrushMask()
{
    Recipe r = m_edits.recipe;
    FocusMask m;
    m.id = newIdentifier();
    m.shape = 3;
    m.name = QStringLiteral("Brush %1").arg(r.lens.masks.size() + 1).toStdString();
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

bool Document::brushing() const
{
    if (!m_brushing || m_selected.empty())
        return false;
    for (const FocusMask &m : m_edits.recipe.lens.masks)
        if (m.id == m_selected)
            return m.shape == 3;
    return false;
}

void Document::setBrushing(bool on)
{
    if (on == m_brushing)
        return;
    m_brushing = on;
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
    emit changed();
}

void Document::addBrushStroke(const std::string &id, FocusBrushStroke stroke)
{
    if (stroke.points.empty())
        return;
    Recipe r = m_edits.recipe;
    bool found = false;
    for (FocusMask &m : r.lens.masks) {
        if (m.id == id && m.shape == 3) {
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
    if (!m_loaded || m_file.isEmpty() || m_loaded->key.path != m_file)
        return;
    const QString picture = m_file;
    Recipe r = m_edits.recipe;
    bool filled = false;
    int fieldWidth = 0, fieldHeight = 0;
    FocusField::fieldSizeOf(m_loaded->width, m_loaded->height, fieldWidth, fieldHeight);
    for (FocusMask &m : r.lens.masks) {
        if (m.shape != 3)
            continue;
        for (FocusBrushStroke &stroke : m.strokes) {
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
        const QDir folder(objectModelFolder());
        m_finder->setArguments({QStringLiteral("--find-objects"), QStringLiteral("--encoder"),
                                folder.filePath(QStringLiteral("encoder.onnx")), QStringLiteral("--decoder"),
                                folder.filePath(QStringLiteral("decoder.onnx"))});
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
    if (!m_loaded || m_loaded->key.path != picture) {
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
