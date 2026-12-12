#include "Document.h"
#include "DepthModel.h"
#include "DepthSwitch.h"
#include "Duplicates.h"
#include "EditNames.h"
#include "Exif.h"
#include "AppSettings.h"
#include "Exporter.h"
#include "Loupe.h"
#include "DebugLog.h"
#include "Thumbnails.h"
#include "AppleRendering.h"
#include "DisplayColour.h"
#include "PsfAtlas.h"

#include <QApplication>
#include <QColorSpace>
#include <QPainter>
#include <QTransform>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtMath>
#include <QTimer>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <exception>

namespace {

// The recipe a newly opened image starts from: this one's look (film, paper,
// how it is printed, the film character and the output) with everything
// dialled for one frame back at its default, and the autos as a new image
// has them (Recipe.carryingLook).
Recipe carryingLook(const Recipe &from, double defaultGrade)
{
    Recipe r;
    r.filmStock = from.filmStock;
    r.grade = defaultGrade;
    r.printStock = from.printStock;
    r.lensFilter = from.lensFilter;
    r.scanFilm = from.scanFilm;
    r.normalizeToBase = from.normalizeToBase;
    r.densityCurveGamma = from.densityCurveGamma;
    r.couplersEnabled = from.couplersEnabled;
    r.couplersAmount = from.couplersAmount;
    r.couplersDiffusion = from.couplersDiffusion;
    r.halationEnabled = from.halationEnabled;
    r.halationAmount = from.halationAmount;
    r.halationScale = from.halationScale;
    r.halationLamps = from.halationLamps;
    r.halationThreshold = from.halationThreshold;
    r.scatterAmount = from.scatterAmount;
    r.scatterScale = from.scatterScale;
    r.cameraSharpness = from.cameraSharpness;
    r.plateBacked = from.plateBacked;
    r.contactPrint = from.contactPrint;
    r.plateIntensification = from.plateIntensification;
    r.plateAgeing = from.plateAgeing;
    r.plateStrayLight = from.plateStrayLight;
    r.plateSmoothing = from.plateSmoothing;
    r.plateSmoothingUm = from.plateSmoothingUm;
    r.plateSmoothingEdge = from.plateSmoothingEdge;
    r.plateSmoothingColour = from.plateSmoothingColour;
    r.plateSmoothingColourEdge = from.plateSmoothingColourEdge;
    r.plateSmoothingPasses = from.plateSmoothingPasses;
    r.plateClump = from.plateClump;
    r.plateClumpUm = from.plateClumpUm;
    r.plateClumpCarbon = from.plateClumpCarbon;
    r.plateFormat = from.plateFormat;
    r.grainEnabled = from.grainEnabled;
    r.grainAmount = from.grainAmount;
    r.grainScale = from.grainScale;
    r.glareEnabled = from.glareEnabled;
    r.glareAmount = from.glareAmount;
    r.effects = from.effects;
    r.filmFormat = from.filmFormat;
    r.processingTemperature = from.processingTemperature;
    r.outputColorSpace = from.outputColorSpace;
    r.outputColorSpaceChosen = from.outputColorSpaceChosen;
    r.gamutCompress = from.gamutCompress;
    return r;
}

// The output colour space Settings put on every picture settings come to
// (defaultOutputColorSpace), where it is set and one this version has, unless
// the picture's own was picked by hand in Output (outputColorSpaceChosen).
void withDefaultOutputSpace(Recipe &r, PackLibrary &packs)
{
    if (r.outputColorSpaceChosen)
        return;
    const std::string space = defaultOutputColorSpace();
    const auto &spaces = packs.outputColorSpaces();
    if (!space.empty() && std::find(spaces.begin(), spaces.end(), space) != spaces.end())
        r.outputColorSpace = space;
}

// Pasted or preset settings take the default output colour space where one
// is set, whatever space they were copied or saved with.
void pastedOutputSpace(Recipe &r, PackLibrary &packs)
{
    if (!defaultOutputColorSpace().empty())
        r.outputColorSpaceChosen = false;
    withDefaultOutputSpace(r, packs);
}

const ProfilePack *tryPack(PackLibrary &packs, const std::string &stock)
{
    try {
        return &packs.pack(stock);
    } catch (const std::exception &) {
        return nullptr;
    }
}

// The illuminants the stocks name, as colour temperatures
// (RawLoader.referenceTemperature).
double referenceTemperature(const std::string &illuminant)
{
    if (illuminant == "BB3200")
        return 3200;        // a 3200 K lamp, the tungsten stocks' reference
    if (illuminant == "T")
        return 2856;        // agx's household bulb, read as CIE A
    if (illuminant == "TH-KG3" || illuminant == "TH-KG3-L")
        return 3400;
    if (illuminant == "D50")
        return 5003;
    if (illuminant == "D65")
        return 6504;
    if (illuminant == "K75P")
        return 5400;
    return 5503;
}

// Short of memory, decoding ahead waits and the sidebar keeps fewer pictures
// (the Mac's memory pressure): under a gigabyte and a half free, or nine
// tenths of it in use.
bool lowOnMemory()
{
#if defined(Q_OS_WIN)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        return status.ullAvailPhys < 1536ull << 20 || status.dwMemoryLoad >= 90;
#endif
    return false;
}

} // namespace

Document::Document(const AppData &data, ImageLibrary &library, QObject *parent)
    : QObject(parent), m_data(data), m_presetStore(PresetStore::standardDirectory()), m_library(library),
      m_browser(FolderBrowser::Kind::Pictures, data)
{
    m_packs = std::make_unique<PackLibrary>(data.packs);
    m_engine = std::make_unique<RenderEngine>(data);
    m_printGate = std::make_shared<PrintGate>();
    m_browser.setPrintGate(m_printGate);
    m_engineContext = new QObject;
    m_engineContext->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_engineContext, &QObject::deleteLater);
    m_thread.setObjectName(QStringLiteral("render"));
    m_thread.start();

    const int saved = appSettings().value("previewSize").toInt();
    const auto &sizes = previewSizes();
    if (std::find(sizes.begin(), sizes.end(), saved) != sizes.end())
        m_previewSize = saved;
    m_maskLinesHidden = appSettings().value("hideMaskLines", false).toBool();
    m_brushSize = std::clamp(appSettings().value("focusBrushSize", 0.03).toDouble(), 0.002, 0.3);
    m_brushFinds = appSettings().value("focusBrushFindsObject", true).toBool();
    m_brushAutoMask = !m_brushFinds && appSettings().value("focusBrushAutoMask", false).toBool();
    m_deblurTint = std::clamp(appSettings().value("deblurTint", 0).toInt(), 0, 3);
    if (const QColor own(appSettings().value("deblurTintColour").toString()); own.isValid())
        m_deblurTintColour = own;
    m_tintShown = appSettings().value("tintFocusMasks", true).toBool();
    m_loupeMagnification = loupe::chosen();
    m_presets = m_presetStore.load();
    m_history = std::make_unique<EditHistory<Look>>(
        this, [this] { return m_edits; }, [this](const Look &look) { restore(look); },
        [this](const Look &a, const Look &b) {
            const ProfilePack *film = tryPack(*m_packs, b.recipe.filmStock);
            const Vocabulary v = appSettings().value("vocabulary").toString() == QStringLiteral("Darkroom")
                ? Vocabulary::Darkroom : Vocabulary::Photographic;
            return lookChangeName(a, b, v, film && film->isMonochrome());
        },
        [this] { emit changed(); });
    m_history->joinSeconds = QApplication::doubleClickInterval() / 1000.0;

    m_browser.library = &m_library;
    m_browser.ownEdits = [this](const QString &path) { return ownEdits(path); };
    m_recordTimer.setSingleShot(true);
    m_recordTimer.setInterval(800);
    connect(&m_recordTimer, &QTimer::timeout, this, [this] { recordCurrent(); });
    // the print kept for the sidebar once the frames have stopped coming
    // the depth model has arrived: a picture whose lens asks for a depth map gets it now
    connect(&ModelDownload::model(), &ModelDownload::finished, this, [this] {
        emit changed();
        scheduleRender();
    });
    // the object model has arrived: strokes it could not answer without it are asked again
    connect(&ModelDownload::objectModel(), &ModelDownload::finished, this, [this] {
        m_objectsFailed.clear();
        m_objectError.clear();
        emit changed();
        scheduleRender();
    });
    m_loupeIdle.setSingleShot(true);
    m_loupeIdle.setInterval(400);
    connect(&m_loupeIdle, &QTimer::timeout, this, [this] { requestLoupe(); });
    m_lensTimer.setSingleShot(true);
    m_lensTimer.setInterval(100);
    connect(&m_lensTimer, &QTimer::timeout, this, [this] { advanceLensFrame(); });
    m_loupeRefine.setSingleShot(true);
    m_loupeRefine.setInterval(300);
    connect(&m_loupeRefine, &QTimer::timeout, this, [this] { refineLoupe(); });
    m_hoverTimer.setSingleShot(true);
    m_hoverTimer.setInterval(80);
    connect(&m_hoverTimer, &QTimer::timeout, this, [this] { showHoveredStock(); });
    m_printTimer.setSingleShot(true);
    m_printTimer.setInterval(1500);
    connect(&m_printTimer, &QTimer::timeout, this, [this] { keepPrint(m_file); });
    m_busyTimer.setSingleShot(true);
    m_busyTimer.setInterval(300);
    connect(&m_busyTimer, &QTimer::timeout, this, [this] {
        if (m_pending.isEmpty() && !m_isDecoding)
            return;
        m_isBusy = true;
        if (!m_pending.isEmpty())
            m_status = QStringLiteral("Opening %1…").arg(duplicates::name(m_pending));
        emit changed();
    });
    m_renderSlowTimer.setSingleShot(true);
    m_renderSlowTimer.setInterval(300);
    connect(&m_renderSlowTimer, &QTimer::timeout, this, [this] {
        if (!m_renderInFlight)
            return;
        m_renderSlow = true;
        emit changed();
    });
    m_prefetchContext = new QObject;
    m_prefetchContext->moveToThread(&m_prefetchThread);
    connect(&m_prefetchThread, &QThread::finished, m_prefetchContext, &QObject::deleteLater);
    m_prefetchThread.setObjectName(QStringLiteral("prefetch"));
    m_prefetchThread.start(QThread::LowPriority);
}

Document::~Document()
{
    if (m_batchCancel)
        *m_batchCancel = true;
    if (m_batchThread)
        m_batchThread->wait();
    ++m_prefetchGeneration;
    QMetaObject::invokeMethod(m_prefetchContext, [this] { m_prefetchEngine.reset(); }, Qt::BlockingQueuedConnection);
    m_prefetchThread.quit();
    m_prefetchThread.wait();
    // the engine's GPU work is done on its thread, and its device goes there too
    QMetaObject::invokeMethod(m_engineContext, [this] { m_engine.reset(); }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    // the object model's program goes with the app, without being heard from again
    if (m_finder) {
        m_finder->disconnect(this);
        m_finder->kill();
        m_finder->waitForFinished(2000);
    }
    // A depth map still being made when the app quits is given up: its
    // program goes with the app, and the picture written for it would stay
    // in the temporary folder (72 MB for 24 megapixels).
    if (!m_depthMaking.isEmpty()) {
        for (QProcess *running : findChildren<QProcess *>(QStringLiteral("flx-depth"))) {
            running->disconnect(this);
            running->kill();
            running->waitForFinished(3000);
        }
        const QDir temp(QStandardPaths::writableLocation(QStandardPaths::TempLocation));
        const qint64 pid = QCoreApplication::applicationPid();
        QFile::remove(temp.filePath(QStringLiteral("flx-depth-%1-frame.ppm").arg(pid)));
        QFile::remove(temp.filePath(QStringLiteral("flx-depth-%1-map.pgm").arg(pid)));
    }
}

template<typename F>
void Document::onEngine(F &&work)
{
    QMetaObject::invokeMethod(m_engineContext, std::forward<F>(work), Qt::QueuedConnection);
}

const std::vector<int> &Document::previewSizes()
{
    // At 2560, big enough to judge tone and colour, small enough to redraw
    // between a slider's ticks.
    static const std::vector<int> sizes{1024, 2048, 2560, 3072, 4096};
    return sizes;
}

void Document::setPreviewSize(int pixels, bool keep)
{
    if (pixels == m_previewSize)
        return;
    m_previewSize = pixels;
    if (keep)
        appSettings().setValue("previewSize", pixels);
    syncSource();
    emit changed();
}

void Document::depthExperimentSwitched()
{
    m_depthFailed.clear();
    m_depthError.clear();
    emit changed();
    scheduleRender();
}

const ProfilePack *Document::filmPack()
{
    return tryPack(*m_packs, m_edits.recipe.filmStock);
}

const ProfilePack *Document::paperPack()
{
    return tryPack(*m_packs, m_edits.recipe.printStock);
}

double Document::defaultGrade()
{
    return ::defaultGrade(filmPack(), paperPack());
}

void Document::clearError()
{
    m_error.clear();
    emit changed();
}

// MARK: - The edits

void Document::setRecipe(const Recipe &recipe)
{
    edited();
    scheduleRecord();
    const std::string oldFilm = m_edits.recipe.filmStock;
    m_edits.recipe = recipe;
    if (!m_applyingEdits && recipe.lens.followFilm && m_lensFollower)
        m_lensFollower(m_edits.recipe);
    if (!m_applyingEdits) {
        // the film's reference light sets the decode's white balance, so
        // changing stock in that mode decodes again
        if (m_edits.whiteBalance == WhiteBalance::FilmReference && oldFilm != recipe.filmStock)
            syncSource();
        scheduleRender();
    }
    emit changed();
}

void Document::setWhiteBalance(WhiteBalance wb)
{
    if (wb == m_edits.whiteBalance)
        return;
    edited();
    scheduleRecord();
    m_edits.whiteBalance = wb;
    if (!m_applyingEdits)
        syncSource();
    emit changed();
}

void Document::setCustomTemperature(double kelvin)
{
    edited();
    scheduleRecord();
    m_edits.customTemperature = kelvin;
    if (!m_applyingEdits && m_edits.whiteBalance == WhiteBalance::Custom)
        syncSource();
    emit changed();
}

void Document::setCustomTint(double tint)
{
    edited();
    scheduleRecord();
    m_edits.customTint = tint;
    if (!m_applyingEdits && m_edits.whiteBalance == WhiteBalance::Custom)
        syncSource();
    emit changed();
}

// MARK: - Opening

void Document::open(const QString &given)
{
    const QString path = FolderBrowser::canonical(given);
    m_error.clear();
    showFolder(path);
    if (path == m_file) {
        // back to the image on screen: a pending open is forgotten
        m_pending.clear();
        updatePrintGate();
    } else {
        m_pending = path;
        flxlog::line("open %s (on screen: %s)", qPrintable(QFileInfo(path).fileName()),
                     qPrintable(QFileInfo(m_file).fileName()));
        updatePrintGate();
        // the sidebar marks it at once; the status line says so only if it
        // takes a while (isBusy)
        m_browser.setCurrent(path);
    }
    syncSource();
    updateBusy();
    emit changed();
}

// The edits an image opens with: its own if it has any, otherwise, as
// Settings say (NewPictures), the look of the picture on screen with a fresh
// start for the rest, or the default film and paper. With no picture on
// screen, the defaults.
Look Document::edits(const QString &path)
{
    if (path == m_file)
        return m_edits;
    // edits kept from before, or from before the default was set or changed,
    // take the default too where their space was not picked by hand
    if (const auto it = m_editsByImage.find(path); it != m_editsByImage.end()) {
        Look kept = it->second;
        withDefaultOutputSpace(kept.recipe, *m_packs);
        return kept;
    }
    if (const auto kept = m_library.record(path); kept && kept->edits) {
        Look own = *kept->edits;
        withDefaultOutputSpace(own.recipe, *m_packs);
        return own;
    }
    Look fresh;
    fresh.recipe = !m_file.isEmpty() && newPictures() == NewPictures::CarryLook
                       ? carryingLook(m_edits.recipe, defaultGrade())
                       : startingRecipe(*m_packs, defaultFilmSetting(), defaultPaperSetting());
    withDefaultOutputSpace(fresh.recipe, *m_packs);
    return fresh;
}

DecodeKey Document::decodeKey(const QString &path)
{
    const Look e = edits(path);
    const ProfilePack *film = tryPack(*m_packs, e.recipe.filmStock);
    DecodeKey key;
    // a duplicate decodes as its file does, sharing the decode
    key.path = duplicates::file(path);
    key.whiteBalance = decodeName(e.whiteBalance);
    key.reference = film && !film->referenceIlluminant.empty() ? film->referenceIlluminant : "D55";
    key.temperature = e.customTemperature;
    key.tint = e.customTint;
    key.maxDimension = m_previewSize;
    return key;
}

// Make the engine hold what the state asks for: the pending file if there is
// one, otherwise the image on screen, decoded with its white balance. Decodes
// only if that is neither loaded nor on its way already.
void Document::syncSource()
{
    const QString target = m_pending.isEmpty() ? m_file : m_pending;
    if (target.isEmpty())
        return;
    const DecodeKey key = decodeKey(target);
    if (m_requested && *m_requested == key)
        return;
    if (m_loaded && m_loaded->key == key) {
        // already there; anything still in flight is stale
        if (m_requested) {
            ++m_generation;
            m_requested.reset();
            m_isDecoding = false;
            updatePrintGate();
        }
        // A duplicate of the picture on screen, or the file of the duplicate
        // on screen, decodes as it does: no decode, a switch.
        if (target != m_file) {
            const Loaded &l = *m_loaded;
            adopt(RenderEngine::Source{l.sourceID, l.width, l.height, l.camera, l.focalLength, l.shutter, l.iso},
                  key);
        }
        return;
    }
    m_requested = key;
    const int generation = ++m_generation;
    m_isDecoding = true;
    updatePrintGate();
    updateBusy();
    for (const auto &[ready, picture] : m_decoded)
        if (ready == key) {
            // decoded ahead of time, as a neighbour: no settle, no decode
            QTimer::singleShot(0, this, [this, picture = picture, key, generation] {
                finishDecode(picture, {}, key, generation);
            });
            return;
        }
    if (m_decodingAhead && *m_decodingAhead == key) {
        // being decoded ahead right now: wait for that decode, which is
        // further on than a new one would be (prefetchNext hands it over)
        m_awaitingAhead = generation;
        return;
    }
    // A short settle, so dragging the temperature decodes once at the end
    // rather than once a tick: a decode is far longer than a slider's frame.
    decodeNow(key, generation, 120);
}

// Decode `key` on the engine for the request `generation`, after `settle` ms.
void Document::decodeNow(const DecodeKey &key, int generation, int settle)
{
    QTimer::singleShot(settle, this, [this, key, generation] {
        if (generation != m_generation)
            return;
        onEngine([this, key, generation] {
            if (generation != m_generation)
                return;                         // asked for something newer meanwhile
            std::shared_ptr<const DecodedPicture> picture;
            QString error;
            try {
                picture = std::make_shared<const DecodedPicture>(m_engine->decode(key));
            } catch (const std::exception &e) {
                error = QString::fromUtf8(e.what());
            }
            QMetaObject::invokeMethod(this, [this, picture, error, key, generation] {
                finishDecode(picture, error, key, generation);
            }, Qt::QueuedConnection);
        });
    });
}

void Document::finishDecode(std::shared_ptr<const DecodedPicture> picture, const QString &error, const DecodeKey &key,
                            int generation)
{
    // a decode a newer request has superseded is dropped
    if (generation != m_generation)
        return;
    if (!picture) {
        m_requested.reset();
        m_isDecoding = false;
        updatePrintGate();
        if (!m_pending.isEmpty() && key.path == duplicates::file(m_pending)) {
            // a new file that won't open changes nothing
            m_error = QStringLiteral("Could not open %1: %2").arg(duplicates::name(m_pending), error);
            m_pending.clear();
            updatePrintGate();
            m_browser.setCurrent(m_file);
            m_status = statusLine();
        } else {
            m_error = error;
            m_status = QStringLiteral("Could not decode %1").arg(QFileInfo(key.path).fileName());
        }
        updateBusy();
        emit changed();
        return;
    }
    // kept, to step back to without decoding again
    std::erase_if(m_decoded, [&](const auto &d) { return d.first == key; });
    m_decoded.emplace_back(key, picture);
    onEngine([this, picture, key] {
        RenderEngine::Source source;
        QString error;
        try {
            DecodedPicture copy = *picture;
            source = m_engine->setPicture(std::move(copy), key.path);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, source, error, key] {
            if (!error.isEmpty()) {
                m_requested.reset();
                m_isDecoding = false;
                updatePrintGate();
                m_error = error;
                updateBusy();
                emit changed();
                return;
            }
            adopt(source, key);
        }, Qt::QueuedConnection);
    });
}

// The engine now holds the decode of `key`; the rest follows.
void Document::adopt(const RenderEngine::Source &source, const DecodeKey &key)
{
    if (m_requested && *m_requested == key) {
        m_requested.reset();
        m_isDecoding = false;
        updatePrintGate();
    }
    // What this decode is for: the picture opening, if it is of this file, a
    // duplicate perhaps; else the one on screen, decoded again.
    const QString item = !m_pending.isEmpty() && duplicates::file(m_pending) == key.path ? m_pending
                         : !m_file.isEmpty() ? m_file : key.path;
    if (item != m_file) {
        // switching images: the outgoing one's edits put away, the incoming
        // one's brought out, all at once
        if (!m_file.isEmpty()) {
            recordCurrent();
            keepPrint(m_file);
        }
        EditHistory<Look>::Stacks steps;
        if (const auto it = m_historyByImage.find(item); it != m_historyByImage.end()) {
            steps = std::move(it->second);
            m_historyByImage.erase(it);
        }
        steps = m_history->swap(std::move(steps));
        if (!m_file.isEmpty()) {
            m_editsByImage[m_file] = m_edits;
            m_historyByImage[m_file] = std::move(steps);
            std::erase(m_visited, m_file);
            m_visited.push_back(m_file);
            if (int(m_visited.size()) > historiesKept) {
                const auto old = m_visited.end() - historiesKept;
                for (auto it = m_visited.begin(); it != old; ++it)
                    m_historyByImage.erase(*it);
                m_visited.erase(m_visited.begin(), old);
            }
        }
        const Look incoming = edits(item);
        if (const auto opened = m_openedWith.find(item); opened == m_openedWith.end())
            m_openedWith[item] = incoming;
        else    // the default may have changed since (Settings, Export)
            withDefaultOutputSpace(opened->second.recipe, *m_packs);
        m_applyingEdits = true;
        m_edits = incoming;
        m_isCropping = m_isLevelling = false;
        m_shapeBeforeCropping.reset();
        m_applyingEdits = false;
        m_file = item;
        m_browser.setCurrent(item);
        if (m_pending == item)
            m_pending.clear();
        m_firstFrameDue = true;
        updatePrintGate();
        m_sinceFrame.invalidate();
        // The previous image's readings stay on the sliders until this one's
        // first frame brings its own, a few ms later: blanked, the auto
        // sliders jumped twice at every picture stepped to.
        m_resolved.reset();
        m_displayMap.reset();
        // a mask selected on one image means nothing on the next
        m_selected.clear();
    }
    m_loaded = Loaded{key, source.id, source.width, source.height, source.camera,
                      source.focalLength, source.shutter, source.iso, source.aperture,
                      source.widestAperture, source.smallestAperture, source.fullLongEdge};
    m_status = statusLine();
    flxlog::line("adopt %s, source %d, %d x %d (loupe %s, dragging %d)", qPrintable(QFileInfo(key.path).fileName()),
                 source.id, source.width, source.height, m_loupeOn ? "on" : "off", int(m_loupeDragging));
    // the incoming edits may want a decode of their own
    syncSource();
    // The picture's first frame before the loupe's read of it at full size:
    // the engine does one after the other, and the read takes a second or
    // more, through which the last picture stayed on screen.
    scheduleRender();
    syncLoupe();
    updateBusy();
    prefetchNeighbours();
    emit changed();
}

// The photograph as its camera took it: the camera, the focal length, the
// shutter speed and the ISO, as far as the file says (photoLine).
QString Document::statusLine() const
{
    if (!m_loaded)
        return QStringLiteral("Open a RAW file to begin");
    return photoLine(m_loaded->camera, m_loaded->focalLength, m_loaded->shutter, m_loaded->iso);
}

// MARK: - Stocks

void Document::selectFilm(const std::string &stock)
{
    if (stock == m_edits.recipe.filmStock)
        return;
    PaperMemory memory = paperMemory();
    const Recipe next = pickingFilm(m_edits.recipe, stock, *m_packs, paperRule(), memory);
    setPaperMemory(memory);
    setRecipe(next);
}

void Document::selectPaper(const std::string &stock)
{
    if (stock == m_edits.recipe.printStock)
        return;
    PaperMemory memory = paperMemory();
    rememberPaper(memory, stock, m_edits.recipe.filmStock, *m_packs);
    setPaperMemory(memory);
    setRecipe(pickingPaper(m_edits.recipe, stock, *m_packs));
}

void Document::previewFilm(const std::string &stock)
{
    if (stock.empty() || stock == m_edits.recipe.filmStock) {
        endStockPreview();
        return;
    }
    // passing over several items reads and renders only the one the pointer stays on
    m_hoverEdit = {};
    m_hoverStock = {true, stock};
    m_hoverTimer.start();
}

void Document::previewPaper(const std::string &stock)
{
    if (stock.empty() || stock == m_edits.recipe.printStock) {
        endStockPreview();
        return;
    }
    m_hoverEdit = {};
    m_hoverStock = {false, stock};
    m_hoverTimer.start();
}

void Document::previewEdit(std::function<void(Recipe &)> change)
{
    if (!change) {
        endStockPreview();
        return;
    }
    m_hoverStock = {};
    m_hoverEdit = std::move(change);
    m_hoverTimer.start();
}

void Document::showHoveredStock()
{
    if (m_hoverEdit) {
        Recipe next = m_edits.recipe;
        m_hoverEdit(next);
        m_hoverRecipe = next;
        scheduleRender();
        requestLoupe();
        return;
    }
    const auto &[film, stock] = m_hoverStock;
    if (stock.empty())
        return;
    if (film) {
        // the paper the film would bring, as choosing it does, without
        // remembering anything
        PaperMemory memory = paperMemory();
        m_hoverRecipe = pickingFilm(m_edits.recipe, stock, *m_packs, paperRule(), memory);
        if (m_hoverRecipe->lens.followFilm && m_lensFollower)
            m_lensFollower(*m_hoverRecipe);
    } else {
        m_hoverRecipe = pickingPaper(m_edits.recipe, stock, *m_packs);
    }
    scheduleRender();
    requestLoupe();
}

void Document::setEffectMask(int effect, bool spread)
{
    if (effect == m_effectMask && (effect == 0 || spread == m_effectMaskSpread))
        return;
    m_effectMask = effect;
    m_effectMaskSpread = spread;
    scheduleRender();
    requestLoupe();
}

void Document::endStockPreview()
{
    m_hoverTimer.stop();
    m_hoverStock = {};
    m_hoverEdit = {};
    if (!m_hoverRecipe)
        return;
    // a hovered item that was clicked is the edit now: the picture on
    // screen already shows it
    const bool same = *m_hoverRecipe == m_edits.recipe;
    m_hoverRecipe.reset();
    if (same)
        return;
    scheduleRender();
    requestLoupe();
}

// MARK: - Copy and paste, presets

void Document::copySettings()
{
    if (!canCopySettings())
        return;
    m_copied.emplace(m_edits, duplicates::name(m_file));
    m_browser.setHasCopiedSettings(true);
    emit changed();
}

void Document::pasteSettings()
{
    if (canPasteSettings())
        m_history->named("Paste Settings", [this] { put(m_copied->first); });
}

// Copied or saved settings onto the image on screen: film, paper, print or
// light table, camera filter, every slider and auto, and white balance.
// Masks, gradients and the crop belong to the frame they were made for.
void Document::put(const Look &look, const std::optional<FrameGeometry> &geometry)
{
    edited();
    Look pasted = look;
    pasted.recipe.gradients = m_edits.recipe.gradients;
    pasted.recipe.masks = m_edits.recipe.masks;
    pasted.recipe.lens.masks = m_edits.recipe.lens.masks;
    pasted.recipe.gradients = m_edits.recipe.gradients;
    pasted.recipe.geometry = m_edits.recipe.geometry;
    pasted.recipe.shaped = m_edits.recipe.shaped;
    pastedOutputSpace(pasted.recipe, *m_packs);
    if (geometry) {
        pasted.recipe.geometry = *geometry;
        pasted.recipe.shaped = !geometry->isIdentity();
    }

    m_applyingEdits = true;
    m_edits = pasted;
    m_applyingEdits = false;
    scheduleRecord();
    // the white balance is decoded in, and a film-reference one follows the stock
    syncSource();
    scheduleRender();
    emit changed();
}

void Document::restore(const Look &look)
{
    m_applyingEdits = true;
    m_edits = look;
    m_applyingEdits = false;
    scheduleRecord();
    syncSource();
    scheduleRender();
    emit changed();
}

void Document::reloadPresets()
{
    m_presets = m_presetStore.load();
    emit changed();
}

void Document::savePreset(const QString &name, bool keepsAperture, bool keepsCrop, bool cropFollowsOrientation)
{
    const QString trimmed = name.trimmed();
    if (!canCopySettings() || trimmed.isEmpty())
        return;
    Preset preset{trimmed, m_edits, keepsAperture};
    if (keepsCrop) {
        if (const auto frame = turnedFrame()) {
            preset.crop = m_edits.recipe.geometry.cropOnly();
            preset.cropFrame = *frame;
            preset.cropFollowsOrientation = cropFollowsOrientation;
        }
    }
    try {
        m_presetStore.save(preset);
    } catch (const std::exception &e) {
        m_error = QStringLiteral("Could not save the preset %1: %2").arg(trimmed, QString::fromUtf8(e.what()));
    }
    reloadPresets();
}

void Document::applyPreset(const Preset &preset)
{
    if (!canCopySettings())
        return;
    const auto &films = m_packs->filmEntries();
    const auto &papers = m_packs->paperEntries();
    const bool hasFilm = std::any_of(films.begin(), films.end(),
                                     [&](const PackIndexEntry &e) { return e.stock == preset.look.recipe.filmStock; });
    const bool hasPaper = std::any_of(papers.begin(), papers.end(), [&](const PackIndexEntry &e) {
        return e.stock == preset.look.recipe.printStock;
    });
    if (!hasFilm || !hasPaper) {
        m_error = QStringLiteral("The preset %1 uses a film or paper this version does not have.").arg(preset.name);
        emit changed();
        return;
    }
    // A preset's optical profile opens at the aperture matching this
    // photograph's (lensMatchingAperture), as choosing the profile does,
    // unless the preset was saved with its own Profile aperture.
    Look look = preset.look;
    LensSimulation &lens = look.recipe.lens;
    const double taken = photoAperture();
    if (!preset.keepsAperture && !lens.profileId.empty() && taken > 0 && std::isfinite(taken)) {
        const QString id = QString::fromStdString(lens.profileId);
        for (const PsfInfo &p : psf::catalog(psf::isLegacy(id) ? id : QString()))
            if (p.id == id) {
                auto frame = std::pair<double, double>{look.recipe.frameLongMM(), look.recipe.frameShortMM()};
                try {
                    if (m_packs->pack(look.recipe.filmStock).isGlassPlate())
                        frame = look.recipe.plateFrameMM();
                } catch (const std::exception &) {
                }
                const double limit = lensApertureLimit(
                    p.apertureMin, p.apertureMax, lensFormatDiagonal(lens, p.diagonalMm, frame.first, frame.second));
                lens.apertureF = lensMatchingAperture(taken, photoWidestAperture(), photoSmallestAperture(),
                                                      p.apertureMin, std::max(limit, p.apertureMin));
            }
    }
    // A preset's crop, put on this picture's turned frame; its turns, mirror
    // and levelling stay.
    std::optional<FrameGeometry> geometry;
    if (preset.crop)
        if (const auto frame = turnedFrame()) {
            geometry = m_edits.recipe.geometry;
            geometry->takeCrop(*preset.crop, preset.cropFrame, preset.cropFollowsOrientation, *frame);
        }
    m_history->named("Apply Preset", [&] { put(look, geometry); });
}

void Document::deletePreset(const QString &name)
{
    try {
        m_presetStore.remove(name);
    } catch (const std::exception &e) {
        m_error = QStringLiteral("Could not delete the preset %1: %2").arg(name, QString::fromUtf8(e.what()));
    }
    reloadPresets();
}

QString Document::presetsFolder()
{
    return m_presetStore.ensuredDirectory();
}

// MARK: - White balance

QString Document::whiteBalanceSummary()
{
    if (m_isBusy && m_isDecoding)
        return QStringLiteral("decoding…");
    switch (m_edits.whiteBalance) {
    case WhiteBalance::FilmReference: {
        const ProfilePack *film = filmPack();
        const std::string name = film && !film->referenceIlluminant.empty() ? film->referenceIlluminant : "D55";
        // a blackbody lamp, "BB3200", by what it is
        const QString shown = name.rfind("BB", 0) == 0 ? QStringLiteral("Tungsten") : QString::fromStdString(name);
        return QStringLiteral("%1 · %2 K").arg(shown).arg(filmReferenceTemperature(), 0, 'f', 0);
    }
    case WhiteBalance::AsShot: return QStringLiteral("camera as-shot");
    case WhiteBalance::DaylightD55: return QStringLiteral("D55 · 5503 K");
    case WhiteBalance::Daylight: return QStringLiteral("D65 · 6504 K");
    case WhiteBalance::Tungsten3200: return QStringLiteral("3200 K");
    case WhiteBalance::Tungsten: return QStringLiteral("2850 K");
    case WhiteBalance::Custom:
        return QStringLiteral("%1 K · tint %2%3")
            .arg(m_edits.customTemperature, 0, 'f', 0)
            .arg(m_edits.customTint >= 0 ? "+" : "")
            .arg(m_edits.customTint, 0, 'f', 0);
    }
    return {};
}

double Document::filmReferenceTemperature()
{
    const ProfilePack *film = filmPack();
    return referenceTemperature(film && !film->referenceIlluminant.empty() ? film->referenceIlluminant : "D55");
}

// Read as a transparency rather than printed; an instant print is the print,
// seen as it is.
bool Document::isTransparency()
{
    const ProfilePack *film = filmPack();
    return film ? film->isViewedDirectly(m_edits.recipe.scanFilm) : m_edits.recipe.scanFilm.value_or(false);
}

bool Document::printsOnPaper()
{
    return !isTransparency();
}

// A black-and-white paper prints in silver: whatever the filtration, the
// picture comes out neutral, so the colour controls have nothing to act on.
bool Document::printsInSilver()
{
    const ProfilePack *paper = paperPack();
    return printsOnPaper() && paper && paper->isMonochrome();
}

// MARK: - Rendering

// Ask for a frame. While one is being made, further requests collapse into a
// single follow-up with whatever the recipe is by then, so a fast drag
// renders its latest position rather than queueing every tick.
void Document::scheduleRender()
{
    if (!m_loaded)
        return;
    considerDepthMap();
    considerObjects();
    if (m_renderInFlight) {
        m_renderAgain = true;
        return;
    }
    m_renderInFlight = true;
    updatePrintGate();
    if (!m_renderSlowTimer.isActive())
        m_renderSlowTimer.start();
    const Recipe recipe = shownRecipe();
    const int sourceID = m_loaded->sourceID;
    const bool wholeFrame = m_isCropping;
    const std::optional<FrameGeometry> metering = m_shapeBeforeCropping;
    QElapsedTimer asked;
    asked.start();
    onEngine([this, recipe, sourceID, wholeFrame, metering, asked] {
        std::optional<RenderEngine::Output> output;
        QString error;
        const double waited = double(asked.nsecsElapsed()) / 1e6;
        try {
            output = m_engine->render(recipe, sourceID, wholeFrame, metering);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        if (flxlog::on())
            flxlog::line("frame of source %d: waited %.0f ms, %s%s", sourceID, waited,
                         output ? qPrintable(output->breakdown) : "none (another picture by now)",
                         error.isEmpty() ? "" : qPrintable(QStringLiteral("; error: ") + error));
        QMetaObject::invokeMethod(this, [this, output = std::move(output), error, sourceID]() mutable {
            finishRender(std::move(output), error, sourceID);
        }, Qt::QueuedConnection);
    });
}

void Document::finishRender(std::optional<RenderEngine::Output> output, const QString &error, int sourceID)
{
    m_renderInFlight = false;
    updatePrintGate();
    // an edit's frame, or the picture's first (a frame of one replaced since counts as neither)
    if (m_loaded && sourceID == m_loaded->sourceID) {
        if (m_firstFrameDue) {
            m_firstFrameDue = false;
            updatePrintGate();
        } else {
            m_sinceFrame.start();
            m_printGate->frameDrawn();
        }
    }
    if (!m_renderAgain && !(m_loaded && sourceID != m_loaded->sourceID)) {
        m_renderSlowTimer.stop();
        m_renderSlow = false;
    }
    // a frame for an image since replaced is dropped; the follow-up draws the new one
    if (output && m_loaded && sourceID == m_loaded->sourceID) {
        m_display = std::move(output->image);
        m_shown = std::move(output->shown);
        m_histogram = std::move(output->histogram);
        m_resolved = std::move(output->resolved);
        m_metered = output->metered;
        m_lastMilliseconds = output->milliseconds;
        m_displayMap = output->map;
        m_lastBreakdown = output->breakdown;
        if (m_showOriginal) {
            // never another picture's original over this one's print
            if (m_originalFrame && m_originalFrame->path != m_loaded->key.path) {
                m_originalFrame.reset();
                m_original = {};
                m_originalShown = {};
                m_originalMap.reset();
            }
            requestOriginal();
        }
        emit imageChanged();
        requestLoupe();
        // a hovered film's print is never kept as the picture's
        if (!m_hoverRecipe && m_effectMask == 0)
            m_printTimer.start();
    }
    if (!error.isEmpty()) {
        m_error = error;
        m_metered = {};
    }
    if (m_renderAgain || (m_loaded && sourceID != m_loaded->sourceID)) {
        m_renderAgain = false;
        scheduleRender();
    }
    emit changed();
}

void Document::screenChanged()
{
    scheduleRender();
    requestLoupe();
    if (!m_original.isNull())
        m_originalShown = displaycolour::toScreen(m_original);
}

// MARK: - Original

void Document::setShowOriginal(bool on)
{
    if (on == m_showOriginal)
        return;
    m_showOriginal = on;
    if (on) {
        requestOriginal();
    } else {
        ++m_originalGeneration;
        m_originalDecoding.clear();
        m_original = {};
        m_originalShown = {};
        m_originalMap.reset();
    }
    emit imageChanged();
    emit changed();
}

// The picture on screen's original: decoded once, with the camera's white
// balance at the preview's size, then placed on the print as it stands.
void Document::requestOriginal()
{
    if (!m_showOriginal || !m_loaded)
        return;
    const QString path = m_loaded->key.path;
    if (m_originalFrame && m_originalFrame->path == path && m_originalFrame->previewSize == m_previewSize) {
        placeOriginal();
        return;
    }
    if (m_originalDecoding == path)
        return;
    m_originalDecoding = path;
    DecodeKey key = m_loaded->key;
    key.whiteBalance = "as-shot";
    key.maxDimension = m_previewSize;
    const int generation = ++m_originalGeneration;
    const int size = m_previewSize;
    onEngine([this, key, generation, size] {
        QImage image;
        try {
            const DecodedPicture picture = m_engine->decode(key);
            const Dump &pixels = picture.pixels;
            image = QImage(pixels.width, pixels.height, QImage::Format_RGBA8888);
            const bool raw = picture.mosaic.width > 0;
            applerendering::toSRGB8(pixels.floats.data(), size_t(pixels.width) * pixels.height,
                                    picture.baselineExposure, picture.decodedExposure, picture.dng, image.bits(), raw);
            image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        } catch (const std::exception &) {
            image = {};
        }
        QMetaObject::invokeMethod(this, [this, image = std::move(image), key, generation, size]() mutable {
            if (generation != m_originalGeneration)
                return;
            m_originalDecoding.clear();
            if (image.isNull() || !m_loaded || m_loaded->key.path != key.path)
                return;
            m_originalFrame = OriginalFrame{key.path, size, std::move(image)};
            placeOriginal();
        }, Qt::QueuedConnection);
    });
}

namespace {
bool sameShape(const GeometryMap &a, const GeometryMap &b)
{
    const Affine &s = a.sourceToOutput, &t = b.sourceToOutput;
    return a.sourceWidth == b.sourceWidth && a.sourceHeight == b.sourceHeight && a.crop.x == b.crop.x
        && a.crop.y == b.crop.y && a.crop.w == b.crop.w && a.crop.h == b.crop.h && s.a == t.a && s.b == t.b
        && s.c == t.c && s.d == t.d && s.tx == t.tx && s.ty == t.ty;
}
} // namespace

// The original turned, levelled and cropped as the print is: its pixels run
// through the print's own map, bilinear, so switching between the two moves
// nothing. The frame's empty corners, where levelling leaves them, are empty.
void Document::placeOriginal()
{
    if (!m_showOriginal || !m_originalFrame || !m_displayMap || !m_loaded
        || m_originalFrame->path != m_loaded->key.path)
        return;
    const GeometryMap &map = *m_displayMap;
    if (m_originalMap && sameShape(*m_originalMap, map) && !m_original.isNull())
        return;
    const QImage &frame = m_originalFrame->image;
    QImage placed(map.outputWidth(), map.outputHeight(), QImage::Format_RGBA8888_Premultiplied);
    placed.fill(Qt::transparent);
    {
        QPainter p(&placed);
        // smooth corners where levelling turns the frame
        p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
        const Affine &m = map.sourceToOutput;
        // the decode the print was made from, should the original's differ by a pixel
        const QTransform fit = QTransform::fromScale(map.sourceWidth / std::max(frame.width(), 1),
                                                     map.sourceHeight / std::max(frame.height(), 1));
        p.setTransform(fit * QTransform(m.a, m.b, m.c, m.d, m.tx, m.ty));
        p.drawImage(QPointF(0, 0), frame);
    }
    // no empty corners where the print has none: the canvas draws the same
    // contact shadow behind either
    if (!m_display.hasAlphaChannel())
        placed = placed.convertToFormat(QImage::Format_RGBX8888);
    placed.setColorSpace(QColorSpace(QColorSpace::SRgb));
    m_original = std::move(placed);
    m_originalShown = displaycolour::toScreen(m_original);
    m_originalMap = map;
    emit imageChanged();
}

// MARK: - Export

void Document::exportTo(const QString &path, ExportFormat format, int longEdge)
{
    if (!canExport()) {
        m_error = QStringLiteral("Wait for the image to finish loading, then export.");
        emit changed();
        return;
    }
    m_error.clear();
    m_isExporting = true;
    m_status = longEdge > 0 ? QStringLiteral("Exporting at %1 px…").arg(longEdge)
                            : QStringLiteral("Exporting at full size…");
    const Recipe recipe = m_edits.recipe;
    const DecodeKey key = m_loaded->key;
    const ExportComment comment = exportComment();
    const bool tiles = renderInTiles();
    m_exportFraction = 0;
    const QString exporting = m_status;
    onEngine([this, recipe, key, path, format, longEdge, comment, tiles, exporting] {
        QString error;
        QSize written;
        // how far it is, on the status line: at each whole percent or new stage
        int shownPercent = -1;
        QString shownStage;
        const auto progress = [&](double fraction, const char *stage) {
            const int percent = int(fraction * 100);
            const QString named = QString::fromLatin1(stage);
            if (percent == shownPercent && named == shownStage)
                return;
            shownPercent = percent;
            shownStage = named;
            QMetaObject::invokeMethod(this, [this, fraction, percent, named, exporting] {
                if (!m_isExporting)
                    return;
                m_exportFraction = fraction;
                m_status = QStringLiteral("%1 %2% · %3").arg(exporting).arg(percent).arg(named);
                emit changed();
            }, Qt::QueuedConnection);
        };
        try {
            written = m_engine->exportTo(recipe, key, path, format, longEdge, comment, tiles, progress);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, error, path, written] {
            m_isExporting = false;
            m_exportFraction = -1;
            if (error.isEmpty()) {
                m_status = QStringLiteral("Exported %1, %2 × %3")
                               .arg(QFileInfo(path).fileName()).arg(written.width()).arg(written.height());
            } else {
                m_error = error;
                m_status = statusLine();
            }
            emit changed();
        }, Qt::QueuedConnection);
    });
    emit changed();
}

// MARK: - Crop, turn and level

void Document::setCropping(bool on)
{
    if (on == m_isCropping || (on && !m_loaded))
        return;
    m_isCropping = on;
    if (on) {
        m_brushing = false;
        m_rangePicking = false;
        m_blurPicking = false;
    }
    m_shapeBeforeCropping = on ? std::optional<FrameGeometry>(m_edits.recipe.geometry) : std::nullopt;
    if (!on)
        QTimer::singleShot(0, this, [this] { requestLoupe(); });
    m_historyBeforeCropping = on ? std::optional(m_history->mark()) : std::nullopt;
    if (!on)
        m_isLevelling = false;
    if (!m_applyingEdits)
        scheduleRender();
    emit changed();
}

void Document::setLevelling(bool on)
{
    m_isLevelling = on && m_loaded;
    if (m_isLevelling)
        setCropping(true);
    emit changed();
}

// A cancelled crop never happened: the steps it took come off the undo
// history, so the next Ctrl+Z undoes what came before it. When something
// other than the shape was changed meanwhile, going back is a step of its own.
void Document::endCropping(bool keep)
{
    if (!keep && m_shapeBeforeCropping) {
        Recipe r = m_edits.recipe;
        r.geometry = *m_shapeBeforeCropping;
        r.shaped = !r.geometry.isIdentity();
        const auto onlyShape = [](const Look &a, const Look &b) {
            Look c = a;
            c.recipe.geometry = b.recipe.geometry;
            c.recipe.shaped = b.recipe.shaped;
            return c == b;
        };
        const auto goBack = [&] {
            m_applyingEdits = true;
            setRecipe(r);
            m_applyingEdits = false;
        };
        if (m_historyBeforeCropping && m_history->rewind(*m_historyBeforeCropping, onlyShape))
            m_history->unrecorded(goBack);
        else
            m_history->named("Cancel Crop", goBack);
    }
    setCropping(false);
}

std::optional<PointD> Document::turnedFrame() const
{
    if (!m_loaded)
        return std::nullopt;
    return m_edits.recipe.geometry.turnedSize(m_loaded->width, m_loaded->height);
}

void Document::editGeometry(const std::function<void(FrameGeometry &, PointD)> &change)
{
    const auto frame = turnedFrame();
    if (!frame)
        return;
    Recipe r = m_edits.recipe;
    change(r.geometry, *frame);
    r.shaped = !r.geometry.isIdentity();
    setRecipe(r);
}

void Document::turn(bool clockwise)
{
    editGeometry([&](FrameGeometry &g, PointD) { g.turn(clockwise); });
}

void Document::flip(bool horizontal)
{
    editGeometry([&](FrameGeometry &g, PointD) { g.flip(horizontal); });
}

void Document::setCropAspect(CropAspect aspect)
{
    editGeometry([&](FrameGeometry &g, PointD frame) { g.setAspect(aspect, frame); });
}

void Document::swapCropOrientation()
{
    editGeometry([](FrameGeometry &g, PointD frame) { g.swapOrientation(frame); });
}

void Document::setCustomAspect(double width, double height)
{
    if (!(width > 0 && height > 0))
        return;
    editGeometry([&](FrameGeometry &g, PointD frame) {
        g.customWidth = width;
        g.customHeight = height;
        g.setAspect(CropAspect::Custom, frame);
    });
}

void Document::setStraighten(double degrees)
{
    editGeometry([&](FrameGeometry &g, PointD) { g.setStraighten(degrees); });
}

void Document::level(PointD a, PointD b)
{
    editGeometry([&](FrameGeometry &g, PointD frame) {
        const double dx = (b.x - a.x) * frame.x, dy = (b.y - a.y) * frame.y;
        if (dx * dx + dy * dy <= 4)
            return;
        const double angle = std::atan2(dy, dx) * 180 / M_PI;
        g.setStraighten(g.straighten - (angle - 90 * std::round(angle / 90)));
    });
}

void Document::resetGeometry()
{
    m_history->named("Reset Crop", [&] {
        Recipe r = m_edits.recipe;
        r.geometry = {};
        r.shaped = false;
        setRecipe(r);
    });
}

// MARK: - Graduated exposure, dodge & burn

void Document::holdFocusMaskTint(bool on)
{
    if (on == m_tintHeld)
        return;
    m_tintHeld = on;
    // let go: the tint goes at once
    m_tintPulse.stop();
    emit tintChanged();
}

void Document::setFocusMaskTintShown(bool shown)
{
    if (shown == m_tintShown)
        return;
    m_tintShown = shown;
    appSettings().setValue("tintFocusMasks", shown);
    emit tintChanged();
    emit changed();
}

void Document::pulseFocusMaskTint()
{
    if (!m_tintPulse.isSingleShot()) {
        m_tintPulse.setSingleShot(true);
        connect(&m_tintPulse, &QTimer::timeout, this, &Document::tintChanged);
    }
    // held, it stays until let go: a pulse would only make it flicker
    if (m_tintHeld)
        return;
    const bool was = focusMaskTinted();
    m_tintPulse.start(600);
    if (!was)
        emit tintChanged();
}

void Document::setSelected(const std::string &id)
{
    if (id == m_selected) {
        // a click on the brush mask already chosen takes its brush up again
        for (const FocusMask &m : m_edits.recipe.lens.masks)
            if (m.id == id && m.shape == 3 && !m_brushing) {
                m_brushing = true;
                emit changed();
            }
        return;
    }
    m_selected = id;
    m_rangePicking = false;
    m_blurPicking = false;
    // a brush mask chosen is painted into: the brush is taken up again
    for (const FocusMask &m : m_edits.recipe.lens.masks)
        if (m.id == id && m.shape == 3)
            m_brushing = true;
    if (!id.empty() && m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    emit changed();
}

void Document::setPrintSizeView(bool on)
{
    if (on == m_printSizeView)
        return;
    m_printSizeView = on;
    emit changed();
}

std::optional<double> Document::printMillimetresPerPixel()
{
    const auto frame = turnedFrame();
    const ProfilePack *film = filmPack();
    if (!frame || !film || !(std::max(frame->x, frame->y) > 0))
        return std::nullopt;
    const Recipe &r = m_edits.recipe;
    const double longMM = film->isGlassPlate() ? r.plateFrameMM().first
                                               : film->frame(r.frameLongMM(), r.frameShortMM()).first;
    return longMM / std::max(frame->x, frame->y);
}

void Document::setMaskLinesHidden(bool hidden)
{
    if (hidden == m_maskLinesHidden)
        return;
    m_maskLinesHidden = hidden;
    appSettings().setValue("hideMaskLines", hidden);
    if (hidden)
        m_selected.clear();
    emit changed();
}

void Document::setFocusMapShown(bool shown)
{
    if (shown == m_focusMapShown)
        return;
    m_focusMapShown = shown;
    emit changed();
}

// MARK: the depth map

void Document::considerDepthMap()
{
    if (!m_loaded || m_file.isEmpty() || m_loaded->key.path != duplicates::file(m_file) || !m_depthMaking.isEmpty())
        return;
    const LensSimulation &l = m_edits.recipe.lens;
    if (!l.active() || l.sharpFrom != 1 || !l.usesFocusMask())
        return;
    // one that failed is not tried again by itself: the Lens panel offers to
    if (m_depthFailed == m_file || !depthMapFile(m_file).isEmpty() || !depthMapsCanBeMade())
        return;
    makeDepthMap();
}

// The picture as flx-depth reads it: the original (as Original shows it,
// with the camera's white balance) at its full size (depthMapLongEdge),
// upright and uncropped as the lens stage's frame is, written as an 8-bit PPM.
void Document::makeDepthMap()
{
    if (!m_loaded || !m_depthMaking.isEmpty() || !depthMapsCanBeMade())
        return;
    const QString picture = m_loaded->key.path;
    DecodeKey key = m_loaded->key;
    key.whiteBalance = "as-shot";
    key.maxDimension = depthMapLongEdge;
    m_depthMaking = picture;
    m_depthFailed.clear();
    m_depthError.clear();
    emit changed();
    const QString frame = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                              .filePath(QStringLiteral("flx-depth-%1-frame.ppm").arg(QCoreApplication::applicationPid()));
    onEngine([this, key, picture, frame] {
        QString error;
        double focal35 = 0;
        try {
            const DecodedPicture decoded = m_engine->decode(key);
            focal35 = m_engine->focal35Of(decoded);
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
                throw std::runtime_error("the picture could not be written for the depth model: "
                                         + file.errorString().toStdString());
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, picture, frame, focal35, error] {
            runDepthModel(picture, frame, focal35, error);
        }, Qt::QueuedConnection);
    });
}

void Document::runDepthModel(const QString &picture, const QString &frame, double focal35, const QString &error)
{
    const QString map = QDir(QFileInfo(frame).absolutePath())
                            .filePath(QStringLiteral("flx-depth-%1-map.pgm").arg(QCoreApplication::applicationPid()));
    if (!error.isEmpty()) {
        finishDepthMap(picture, frame, map, {}, focal35, error);
        return;
    }
    QFile::remove(map);
    auto *process = new QProcess(this);
    process->setObjectName(QStringLiteral("flx-depth")); // ~Document ends it by this name
    process->setProgram(depthRunnerFile());
    process->setArguments({QStringLiteral("--model"), depthModelFile(), QStringLiteral("--image"), frame,
                           QStringLiteral("--out"), map});
    // finished and a failure to start may both come, or either alone: the first one counts
    auto done = std::make_shared<bool>(false);
    const auto finish = [this, process, done, picture, frame, map, focal35](const QString &failure) {
        if (*done)
            return;
        *done = true;
        const QString said = QString::fromUtf8(process->readAllStandardOutput());
        QString why = failure;
        if (!why.isEmpty()) {
            const QString told = QString::fromUtf8(process->readAllStandardError()).trimmed();
            if (!told.isEmpty())
                why = told.section(QLatin1Char('\n'), -1);
        }
        process->deleteLater();
        finishDepthMap(picture, frame, map, said, focal35, why);
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0 ? QString()
               : status == QProcess::NormalExit ? QStringLiteral("the depth model's program failed")
                                                : QStringLiteral("the depth model's program stopped unexpectedly"));
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError problem) {
        if (problem == QProcess::FailedToStart)
            finish(QStringLiteral("the depth model's program (flx-depth) could not be started"));
    });
    flxlog::line("depth: making the map of %s", qPrintable(QFileInfo(picture).fileName()));
    process->start();
}

// flx-depth's map (a 16-bit PGM, most significant byte first) into the
// app's folder as the PNG the lens stage reads (RenderEngine's readDepthMap).
void Document::finishDepthMap(const QString &picture, const QString &frame, const QString &map, const QString &said,
                              double focal35, const QString &error)
{
    QString why = error;
    if (why.isEmpty()) {
        QFile file(map);
        QByteArray bytes;
        if (file.open(QIODevice::ReadOnly))
            bytes = file.readAll();
        // "P5", the width, the height and the largest value, a blank after each, then the values
        int width = 0, height = 0, most = 0;
        qsizetype at = 0;
        for (int blanks = 0; at < bytes.size() && blanks < 4; ++at)
            if (bytes[at] == '\n' || bytes[at] == ' ')
                ++blanks;
        const QList<QByteArray> header = bytes.left(at).simplified().split(' ');
        if (header.size() == 4 && header[0] == "P5") {
            width = header[1].toInt();
            height = header[2].toInt();
            most = header[3].toInt();
        }
        if (most != 65535 || width < 1 || height < 1 || bytes.size() != at + qsizetype(width) * height * 2) {
            why = QStringLiteral("the depth model's program wrote no map");
        } else {
            QImage image(width, height, QImage::Format_Grayscale16);
            const uchar *in = reinterpret_cast<const uchar *>(bytes.constData()) + at;
            for (int y = 0; y < height; ++y) {
                quint16 *line = reinterpret_cast<quint16 *>(image.scanLine(y));
                for (int x = 0; x < width; ++x, in += 2)
                    line[x] = quint16(in[0] << 8 | in[1]);
            }
            // The model's own distances serve up to a short telephoto: it
            // judges the angle of view itself, takes a long lens for a
            // shorter one and puts the scene several times too near. Beyond
            // 200 mm (in 35 mm terms), and where the focal length is not
            // known, the map gives ratios only and Profile focus distance
            // sets the distance in focus.
            double nearest = 0;
            for (const QString &line : said.split(QLatin1Char('\n')))
                if (line.startsWith(QStringLiteral("nearest_metres ")))
                    nearest = line.mid(15).trimmed().toDouble();
            if (nearest > 0 && focal35 > 0 && focal35 < 200)
                image.setText(QStringLiteral("FLXNearestMetres"), QString::number(nearest, 'f', 4));
            const QString made = madeDepthMapFile(picture);
            QDir().mkpath(QFileInfo(made).absolutePath());
            QSaveFile kept(made);
            if (!kept.open(QIODevice::WriteOnly) || !image.save(&kept, "PNG") || !kept.commit())
                why = QStringLiteral("the depth map could not be saved: ") + kept.errorString();
            else
                flxlog::line("depth: made %s, %d x %d, %s", qPrintable(made), width, height,
                             qPrintable(said.trimmed().replace(QLatin1Char('\n'), QStringLiteral("; "))));
        }
    }
    QFile::remove(frame);
    QFile::remove(map);
    m_depthMaking.clear();
    if (!why.isEmpty()) {
        m_depthFailed = picture;
        m_depthError = why;
        flxlog::line("depth: no map of %s: %s", qPrintable(QFileInfo(picture).fileName()), qPrintable(why));
    }
    emit changed();
    // the picture on screen through its new map, or the map of the picture stepped to meanwhile
    scheduleRender();
}

std::vector<PointD> Document::framePoints(const std::vector<PointD> &points) const
{
    if (!m_displayMap || m_displayMap->isIdentity)
        return points;
    std::vector<PointD> out;
    for (const PointD &p : points)
        out.push_back(m_displayMap->normalisedSource(
            {p.x * m_displayMap->outputWidth(), p.y * m_displayMap->outputHeight()}));
    return out;
}

// A new gradient, or oval, laid on the part of the frame in view.
void Document::addGradient(bool oval)
{
    Recipe r = m_edits.recipe;
    if (int(r.gradients.size()) >= kMaxExposureGradients)
        return;
    ExposureGradient g;
    g.id = newIdentifier();
    g.name = numberedName(oval ? QStringLiteral("Oval") : QStringLiteral("Gradient"), r.gradients);
    std::vector<PointD> points = {{g.ax, g.ay}, {g.bx, g.by}};
    if (oval) {
        g.shape = GradientShape::Oval;
        g.points = 3;
        points = {{0.5, 0.5}, {0.75, 0.5}, {0.5, 0.75}};
    }
    points = framePoints(points);
    g.ax = points[0].x;
    g.ay = points[0].y;
    g.bx = points[1].x;
    g.by = points[1].y;
    if (oval) {
        g.cx = points[2].x;
        g.cy = points[2].y;
    }
    r.gradients.push_back(g);
    m_selected = g.id;
    if (m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    setRecipe(r);
}

void Document::addMask(MaskShape shape)
{
    Recipe r = m_edits.recipe;
    LocalMask m;
    m.id = newIdentifier();
    m.shape = shape;
    const char *names[] = {"Polygon", "Oval", "Gradient"};
    m.name = numberedName(QString(QLatin1StringView(names[int(shape)])), r.masks);
    switch (shape) {
    case MaskShape::Polygon: m.points = {{0.35, 0.35}, {0.65, 0.35}, {0.65, 0.65}, {0.35, 0.65}}; break;
    case MaskShape::Oval: m.points = {{0.5, 0.5}, {0.72, 0.5}, {0.5, 0.72}}; break;
    case MaskShape::Gradient: m.points = {{0.5, 0.1}, {0.5, 0.5}}; break;
    }
    m.points = framePoints(m.points);
    r.masks.push_back(m);
    m_selected = m.id;
    if (m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    setRecipe(r);
}

void Document::removeGradient(const std::string &id)
{
    Recipe r = m_edits.recipe;
    std::erase_if(r.gradients, [&](const ExposureGradient &g) { return g.id == id; });
    if (m_selected == id)
        m_selected.clear();
    setRecipe(r);
}

void Document::removeMask(const std::string &id)
{
    Recipe r = m_edits.recipe;
    std::erase_if(r.masks, [&](const LocalMask &m) { return m.id == id; });
    if (m_selected == id)
        m_selected.clear();
    setRecipe(r);
}

// A focus mask starts where a darkroom mask of its shape does, at the middle
// of Deblur / blur, where it changes nothing until it is moved.
void Document::addFocusMask(MaskShape shape)
{
    Recipe r = m_edits.recipe;
    FocusMask m;
    m.id = newIdentifier();
    m.shape = int(shape);
    const char *names[] = {"Polygon", "Oval", "Gradient"};
    m.name = numberedName(QString(QLatin1StringView(names[int(shape)])), r.lens.masks);
    std::vector<PointD> points;
    switch (shape) {
    case MaskShape::Polygon: points = {{0.35, 0.35}, {0.65, 0.35}, {0.65, 0.65}, {0.35, 0.65}}; break;
    case MaskShape::Oval: points = {{0.5, 0.5}, {0.72, 0.5}, {0.5, 0.72}}; break;
    case MaskShape::Gradient: points = {{0.5, 0.1}, {0.5, 0.5}}; break;
    }
    for (const PointD &q : framePoints(points))
        m.points.push_back({q.x, q.y});
    r.lens.masks.push_back(m);
    m_selected = m.id;
    if (m_maskLinesHidden) {
        m_maskLinesHidden = false;
        appSettings().setValue("hideMaskLines", false);
    }
    setRecipe(r);
}

void Document::duplicateFocusMask(const std::string &id, bool invert)
{
    Recipe r = m_edits.recipe;
    const auto it = std::find_if(r.lens.masks.begin(), r.lens.masks.end(), [&](const FocusMask &m) { return m.id == id; });
    if (it == r.lens.masks.end())
        return;
    FocusMask copy = *it;
    copy.id = newIdentifier();
    // its kind: the name without the number at its end
    QString kind = QString::fromStdString(copy.name);
    kind.remove(QRegularExpression(QStringLiteral("\\s+\\d+$")));
    if (kind.isEmpty())
        kind = QStringLiteral("Mask");
    copy.name = numberedName(kind, r.lens.masks);
    if (invert && copy.shape == int(MaskShape::Gradient) && copy.points.size() >= 2) {
        // A gradient's other side is the other side of the picture: its
        // lines mirrored through the middle of the print in view, so a
        // gradient over the lower part gets its copy over the upper part,
        // fading the other way (Invert would keep the line where it is).
        const PointD centre = framePoints({{0.5, 0.5}}).front();
        for (FocusMaskPoint &p : copy.points) {
            p.x = 2 * centre.x - p.x;
            p.y = 2 * centre.y - p.y;
        }
    } else if (invert) {
        copy.inverted = !copy.inverted;
    }
    // ... and does the opposite there: a mask that blurs gets a copy that
    // deblurs as much, and the other way round
    if (invert)
        copy.amount = -copy.amount;
    const std::string name = invert ? "Duplicate and Invert Focus Mask" : "Duplicate Focus Mask";
    r.lens.masks.insert(it + 1, copy);
    m_selected = copy.id;
    m_history->named(name, [&] { setRecipe(r); });
}

void Document::removeFocusMask(const std::string &id)
{
    Recipe r = m_edits.recipe;
    std::erase_if(r.lens.masks, [&](const FocusMask &m) { return m.id == id; });
    if (m_selected == id)
        m_selected.clear();
    setRecipe(r);
}

// MARK: - Resets

// The Negative Exposure section: exposure, its meter, and white balance.
void Document::resetExposure()
{
    m_history->named("Reset Exposure", [&] {
        edited();   // the white balance changes before the recipe does
        Recipe r = m_edits.recipe;
        const Recipe defaults;
        r.exposureEV = defaults.exposureEV;
        r.autoExposure = defaults.autoExposure;
        m_applyingEdits = true;
        m_edits.whiteBalance = WhiteBalance::FilmReference;
        m_edits.customTemperature = 5500;
        m_edits.customTint = 0;
        m_applyingEdits = false;
        syncSource();
        setRecipe(r);
    });
}

void Document::resetTone()
{
    m_history->named("Reset Tone", [&] {
        Recipe r = m_edits.recipe;
        const Recipe d;
        r.autoDensity = d.autoDensity;
        r.autoGrade = d.autoGrade;
        r.brightness = d.brightness;
        r.density = d.density;
        r.grade = defaultGrade();
        r.shadowGrade = d.shadowGrade;
        r.highlightGrade = d.highlightGrade;
        r.shadows = d.shadows;
        r.highlights = d.highlights;
        r.toe = d.toe;
        r.shoulder = d.shoulder;
        r.toeWidth = d.toeWidth;
        r.shoulderWidth = d.shoulderWidth;
        r.snap = d.snap;
        r.gradeTrim = {};
        r.toeTrim = {};
        r.shoulderTrim = {};
        r.snapTrim = {};
        r.shadowCMY = {};
        r.highlightCMY = {};
        r.curves.reset();
        setRecipe(r);
    });
}

// Everything on the Colour page: filtration, regional casts, pre-flash.
void Document::resetColour()
{
    m_history->named("Reset Colour", [&] {
        Recipe r = m_edits.recipe;
        const Recipe d;
        r.filterShiftY = d.filterShiftY;
        r.filterShiftM = d.filterShiftM;
        r.shadowCMY = {};
        r.highlightCMY = {};
        r.preflashExposure = d.preflashExposure;
        r.preflashY = d.preflashY;
        r.preflashM = d.preflashM;
        setRecipe(r);
    });
}

// Couplers, halation, grain, glare, camera sharpness and development gamma,
// back to the stock's own measured defaults.
void Document::resetFilmCharacter()
{
    m_history->named("Reset Film Character", [&] {
        Recipe r = m_edits.recipe;
        const Recipe d;
        r.couplersEnabled = d.couplersEnabled;
        r.couplersAmount = d.couplersAmount;
        r.couplersDiffusion = d.couplersDiffusion;
        r.halationEnabled = d.halationEnabled;
        r.halationAmount = d.halationAmount;
        r.halationScale = d.halationScale;
        r.halationLamps = d.halationLamps;
        r.halationThreshold = d.halationThreshold;
        r.scatterAmount = d.scatterAmount;
        r.scatterScale = d.scatterScale;
        r.cameraSharpness = d.cameraSharpness;
        r.plateBacked = d.plateBacked;
        r.contactPrint = d.contactPrint;
        r.plateIntensification = d.plateIntensification;
        r.plateAgeing = d.plateAgeing;
        r.plateStrayLight = d.plateStrayLight;
        r.plateSmoothing = d.plateSmoothing;
        r.plateSmoothingUm = d.plateSmoothingUm;
        r.plateSmoothingEdge = d.plateSmoothingEdge;
        r.plateSmoothingColour = d.plateSmoothingColour;
        r.plateSmoothingColourEdge = d.plateSmoothingColourEdge;
        r.plateSmoothingPasses = d.plateSmoothingPasses;
        r.plateClump = d.plateClump;
        r.plateClumpUm = d.plateClumpUm;
        r.plateClumpCarbon = d.plateClumpCarbon;
        r.grainEnabled = d.grainEnabled;
        r.grainAmount = d.grainAmount;
        r.grainScale = d.grainScale;
        r.glareEnabled = d.glareEnabled;
        r.glareAmount = d.glareAmount;
        r.densityCurveGamma = d.densityCurveGamma;
        setRecipe(r);
    });
}

// A fresh start with the default film and paper (Settings, Film & Paper;
// Portra 400 and its own paper where none is set), whatever New Pictures says.
void Document::resetAll()
{
    if (!canCopySettings())
        return;
    if (m_isCropping)
        endCropping(true);
    m_history->named("Reset All", [&] {
        edited();
        Look fresh;
        fresh.recipe = startingRecipe(*m_packs, defaultFilmSetting(), defaultPaperSetting());
        withDefaultOutputSpace(fresh.recipe, *m_packs);
        m_applyingEdits = true;
        m_edits = fresh;
        m_applyingEdits = false;
        m_selected.clear();
        scheduleRecord();
        // the white balance is decoded in
        syncSource();
        scheduleRender();
        emit changed();
    });
}

void Document::defaultOutputSpaceChanged()
{
    if (m_file.isEmpty())
        return;
    if (const auto opened = m_openedWith.find(m_file); opened != m_openedWith.end())
        withDefaultOutputSpace(opened->second.recipe, *m_packs);
    Look now = m_edits;
    withDefaultOutputSpace(now.recipe, *m_packs);
    if (now == m_edits)
        return;
    restore(now);
}

void Document::resetSection(const std::string &name, const Look &look)
{
    if (!canCopySettings() || look == m_edits)
        return;
    if (m_isCropping && look.recipe.geometry != m_edits.recipe.geometry)
        endCropping(true);
    m_history->named(name, [&] {
        edited();
        m_applyingEdits = true;
        m_edits = look;
        m_applyingEdits = false;
        // a removed mask or gradient is no longer there to be selected
        m_selected.clear();
        scheduleRecord();
        // the white balance is decoded in
        syncSource();
        scheduleRender();
        emit changed();
    });
}

void Document::resetFilmAndPaper()
{
    if (!canCopySettings())
        return;
    const Recipe start = startingRecipe(*m_packs, defaultFilmSetting(), defaultPaperSetting());
    Recipe next = m_edits.recipe;
    PaperMemory memory = paperMemory();
    if (next.filmStock != start.filmStock) {
        next = pickingFilm(next, start.filmStock, *m_packs, paperRule(), memory);
        setPaperMemory(memory);
    }
    next.filmFormat = start.filmFormat;
    next.cameraSharpness = start.cameraSharpness;
    next.processingTemperature = start.processingTemperature;
    next.scanFilm = start.scanFilm;
    next = pickingPaper(next, start.printStock, *m_packs);
    if (next == m_edits.recipe)
        return;
    m_history->named("Reset Film & Paper", [&] { setRecipe(next); });
}

// MARK: - The loupe

void Document::setLoupeOn(bool on)
{
    if (on == m_loupeOn || (on && !m_loaded))
        return;
    m_loupeOn = on;
    flxlog::line("loupe %s", on ? "on" : "off");
    // the loupe takes the pointer: a brush or a range colour picker is put down
    if (on) {
        m_brushing = false;
        m_rangePicking = false;
        m_blurPicking = false;
    }
    if (on)
        syncLoupe();
    else
        closeLoupe();
    emit loupeChanged();
    emit changed();
}

void Document::moveLoupe(QPointF centre)
{
    m_loupeCentre = QPointF(std::clamp(centre.x(), 0.0, 1.0), std::clamp(centre.y(), 0.0, 1.0));
    emit loupeChanged();
    // a part printed in a few ms follows the drag; a slower one (a lens, a
    // large part) is printed once the drag pauses, the preview's print under
    // the loupe meanwhile, so the GPU is not kept busy with places passed
    ++m_logMoves;
    m_sinceLoupeMove.start();
    if (m_loupeMilliseconds < 40 || !m_loupeDragging) {
        requestLoupe();
    } else {
        ++m_logWaiting;
        m_loupeIdle.start();
    }
}

void Document::setLoupeDragging(bool dragging)
{
    m_loupeDragging = dragging;
    flxlog::line("loupe drag %s", dragging ? "begins" : "ends");
    if (!dragging) {
        m_loupeIdle.stop();
        requestLoupe();
    }
}

void Document::setLoupeSize(QSize pixels)
{
    if (pixels == m_loupeSize)
        return;
    m_loupeSize = pixels;
    requestLoupe();
}

void Document::setLoupeMagnification(double magnification)
{
    if (magnification == m_loupeMagnification)
        return;
    m_loupeMagnification = magnification;
    loupe::choose(magnification);
    emit loupeChanged();
    emit changed();
}

double Document::previewToFull() const
{
    if (!m_loaded)
        return 1;
    const int previewLong = std::max(m_loaded->width, m_loaded->height);
    const int fullLong = m_heldLongEdge > 0 ? m_heldLongEdge
                       : m_loaded->fullLongEdge > 0 ? m_loaded->fullLongEdge : previewLong;
    return previewLong > 0 ? double(fullLong) / previewLong : 1;
}

void Document::syncLoupe()
{
    if (!m_loupeOn || !m_loaded)
        return;
    DecodeKey wanted = m_loaded->key;
    wanted.maxDimension = 0;
    if (m_fullFrameKey && *m_fullFrameKey == wanted) {
        requestLoupe();
        return;
    }
    m_fullFrameKey = wanted;
    m_loupeLoading = true;
    m_loupeImage = {};
    const int generation = ++m_loupeGeneration;
    emit loupeChanged();
    m_heldLongEdge = m_heldShortEdge = 0;
    m_loupeMostPrinted = 1024;
    m_loupeMilliseconds = 0;
    m_lensFramePending = m_lensFrameFailed = m_lensFrameJustMade = false;
    m_lensFraction = -1;
    m_lensDrafting = m_loupeDrafted = m_loupeRefining = false;
    m_loupeRefine.stop();
    flxlog::line("loupe: asks for %s at full size (read %d)", qPrintable(QFileInfo(wanted.path).fileName()), generation);
    QElapsedTimer asked;
    asked.start();
    onEngine([this, wanted, generation, asked] {
        QString error;
        int longEdge = 0, shortEdge = 0;
        const double waited = double(asked.nsecsElapsed()) / 1e6;
        try {
            // The last picture's frame and the loupe's renderer go first, as
            // turning the loupe off and on lets them go: a full-size decode
            // on the GPU next to the loupe's textures for the last picture
            // could fill the card's memory, and Windows then moves textures
            // to system memory, which left the loupe slow afterwards.
            m_engine->releaseFullFrame();
            DecodedPicture full = m_engine->decode(wanted);
            longEdge = std::max(full.pixels.width, full.pixels.height);
            shortEdge = std::min(full.pixels.width, full.pixels.height);
            m_engine->holdFullFrame(std::move(full), wanted);
        } catch (const std::bad_alloc &) {
            error = QStringLiteral("There is not enough memory to hold the picture at full size for the loupe.");
        } catch (const std::exception &e) {
            error = QStringLiteral("Could not read the picture at full size: %1").arg(QString::fromUtf8(e.what()));
        }
        flxlog::line("loupe: read %d of %s done: waited %.0f ms, took %.0f ms%s", generation,
                     qPrintable(QFileInfo(wanted.path).fileName()), waited, double(asked.nsecsElapsed()) / 1e6 - waited,
                     error.isEmpty() ? "" : qPrintable(QStringLiteral("; error: ") + error));
        QMetaObject::invokeMethod(this, [this, generation, error, longEdge, shortEdge] {
            if (generation != m_loupeGeneration) {
                flxlog::line("loupe: read %d is stale (now %d)", generation, m_loupeGeneration);
                return;
            }
            m_loupeLoading = false;
            m_heldLongEdge = error.isEmpty() ? longEdge : 0;
            m_heldShortEdge = error.isEmpty() ? shortEdge : 0;
            if (!error.isEmpty()) {
                m_error = error;
                m_loupeOn = false;
                closeLoupe();
            } else {
                requestLoupe();
            }
            emit loupeChanged();
            emit changed();
        }, Qt::QueuedConnection);
    });
}

void Document::logMemory()
{
    if (flxlog::on())
        onEngine([this] { m_engine->logMemory(); });
}

void Document::closeLoupe()
{
    ++m_loupeGeneration;
    m_fullFrameKey.reset();
    m_loupeImage = {};
    m_loupeWindow = {};
    m_loupePrintSize = {};
    m_loupeMostPrinted = 1024;
    m_loupeMilliseconds = 0;
    m_loupeIdle.stop();
    m_heldLongEdge = m_heldShortEdge = 0;
    m_loupeLoading = false;
    m_loupeAgain = false;
    m_lensFramePending = m_lensFrameFailed = m_lensFrameJustMade = false;
    m_lensFraction = -1;
    m_lensDrafting = m_loupeDrafted = m_loupeRefining = false;
    m_loupeRefine.stop();
    m_lensTimer.stop();
    flxlog::line("loupe: closed");
    onEngine([this] { m_engine->releaseFullFrame(); });
}

// One at a time: while one is printed, further requests collapse into one
// follow-up with whatever is wanted by then, so a drag shows where the loupe
// is, not every place it has been.
void Document::requestLoupe()
{
    // With a lens whose frame is still to be made, the part is a draft: the
    // lens as the preview draws it, which follows a slider or a move of the
    // loupe. Only the request made once the loupe rests (refineLoupe) asks
    // for the place as the export draws it; and every request where the
    // frame could not be made, as nothing better will come.
    const bool refining = std::exchange(m_loupeRefining, false);
    const bool draftParts = !refining && !m_lensFrameFailed;
    if (!m_loupeOn || m_loupeLoading || m_isCropping || !m_fullFrameKey || m_loupeSize.isEmpty() || !m_loaded)
        return;
    // Between opening another picture and reading it at full size, the frame
    // held is the last picture's: no part of it with this picture's settings
    // (a drag that goes on through the switch would print them, and could
    // make the lens's frame of the wrong picture).
    DecodeKey shown = m_loaded->key;
    shown.maxDimension = 0;
    if (*m_fullFrameKey != shown)
        return;
    if (m_loupeInFlight) {
        m_loupeAgain = true;
        return;
    }
    m_loupeInFlight = true;
    const Recipe recipe = shownRecipe();
    const QPointF centre = m_loupeCentre;
    const QSize size = m_loupeSize;
    const int generation = m_loupeGeneration;
    QElapsedTimer asked;
    asked.start();
    onEngine([this, recipe, centre, size, generation, asked, draftParts, refining] {
        QImage image;
        QRect window;
        QSize print;
        QString error;
        const double waited = double(asked.nsecsElapsed()) / 1e6;
        QElapsedTimer clock;
        clock.start();
        bool lensPending = false;
        RenderEngine::PartLens lens = RenderEngine::PartLens::None;
        try {
            image = m_engine->renderLoupe(recipe, centre, size.width(), size.height(), &window, &print, &lensPending,
                                          draftParts, &lens);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        const double ms = double(clock.nsecsElapsed()) / 1e6;
        QMetaObject::invokeMethod(this, [this, image = std::move(image), window, print, error, generation, size,
                                         ms, waited, asked, lensPending, lens, refining]() mutable {
            m_loupeInFlight = false;
            const bool drafted = lens == RenderEngine::PartLens::DraftFrame || lens == RenderEngine::PartLens::DraftPart;
            if (flxlog::on())
                flxlog::line("loupe part shown: asked %.0f ms ago (waited %.0f, printed %.1f), %d px%s%s; "
                             "since the last: %d moves, %d of them waiting for a pause; dragging %d, again %d%s",
                             double(asked.nsecsElapsed()) / 1e6, waited, ms, size.width(),
                             image.isNull() ? ", no picture" : "",
                             generation == m_loupeGeneration && m_loupeOn ? "" : ", stale",
                             m_logMoves, m_logWaiting, int(m_loupeDragging), int(m_loupeAgain),
                             error.isEmpty() ? "" : qPrintable(QStringLiteral("; error: ") + error));
            m_logMoves = m_logWaiting = 0;
            if (generation == m_loupeGeneration && m_loupeOn) {
                // The time a drag goes by (moveLoupe): not that of the place
                // drawn once at rest, after which the drafts are as fast as before it.
                if (!refining)
                    m_loupeMilliseconds = ms;
                // the lens's whole frame, which makes the parts after it
                // fast, is made between other work (advanceLensFrame)
                m_lensFramePending = lensPending;
                if (!lensPending) {
                    m_lensFraction = -1;
                    m_lensDrafting = false;
                } else if (m_lensFraction < 0) {
                    // Before the frame's first tile says which it is: a part
                    // that drew the lens as a draft for itself has the draft
                    // frame coming, so the loupe does not say "Lens at full
                    // size… 0%" and then "(draft)… 8%".
                    m_lensDrafting = lens == RenderEngine::PartLens::DraftPart;
                }
                // The first part from a frame just made (the draft too)
                // uploads its box and runs the film for it (65 ms where the
                // next take 9): not a reason to wait for the next drag's
                // first pause.
                if (m_lensFrameJustMade && (!lensPending || lens == RenderEngine::PartLens::DraftFrame)) {
                    m_lensFrameJustMade = false;
                    m_loupeMilliseconds = 0;
                }
                if (!image.isNull()) {
                    m_loupeImage = std::move(image);
                    m_loupeWindow = window;
                    m_loupePrintSize = print;
                    m_loupeDrafted = drafted;
                }
                const bool shown = error.isEmpty() && !m_loupeImage.isNull();
                if (!error.isEmpty() && refining && lensPending && !m_lensFrameFailed) {
                    // the place as the export draws it did not fit the GPU:
                    // its draft stays until the frame is made
                } else if (!error.isEmpty() && lensPending && !m_lensFrameFailed) {
                    // A part that runs the lens itself needs the lens's whole
                    // reach around it, which with a wide blur is the whole
                    // frame and fits no GPU; a smaller part needs as much.
                    // The frame through the lens is being made, and a part of
                    // it needs no such room: the preview's print enlarged
                    // until then, under "Lens at full size", rather than the
                    // loupe halved four times and then an error in red.
                    m_loupeImage = {};
                    m_loupeDrafted = false;
                } else if (!error.isEmpty()) {
                    // a part too large for the GPU with these effects: a
                    // smaller one, the preview's print enlarged past it,
                    // rather than an error
                    const int side = std::max(size.width(), size.height());
                    if (side > 256) {
                        m_loupeMostPrinted = std::max(256, std::min(m_loupeMostPrinted, side) / 2);
                        m_loupeImage = {};
                    } else {
                        m_error = error;
                    }
                }
                // once the loupe has rested, the place under it as the export draws it
                if (drafted && lensPending && shown)
                    m_loupeRefine.start();
                else
                    m_loupeRefine.stop();
                emit loupeChanged();
            }
            if (m_loupeAgain) {
                m_loupeAgain = false;
                requestLoupe();
            }
            advanceLensFrame();
        }, Qt::QueuedConnection);
    });
}

// The loupe's frame through the lens, a tile at a time, while nothing else
// wants the GPU: not while the loupe moves or a part of it is printed, nor
// while frames are drawn (a slider), a picture is opened or exported, or a
// menu's item is previewed. A tile holds the GPU for some tenths of a second,
// and a whole frame for seconds, through which a drag stuttered and nothing
// else was drawn when it was made at once. Until it is whole the loupe's
// parts run the lens themselves, slowly, when a drag pauses.
void Document::advanceLensFrame()
{
    if (!m_loupeOn || !m_lensFramePending || m_lensFrameFailed || m_lensStepInFlight || m_loupeLoading
        || !m_fullFrameKey || !m_loaded)
        return;
    DecodeKey shown = m_loaded->key;
    shown.maxDimension = 0;
    if (*m_fullFrameKey != shown)
        return;
    // while the loupe is held, the place it pauses on is printed first (400 ms)
    const int rest = m_loupeDragging ? 700 : 250;
    const bool busy = m_loupeInFlight || m_loupeAgain || m_loupeIdle.isActive() || m_loupeRefine.isActive()
        || m_isCropping || m_isExporting || m_hoverRecipe || m_isDecoding || !m_pending.isEmpty() || framesComing()
        || (m_sinceLoupeMove.isValid() && m_sinceLoupeMove.elapsed() < rest);
    if (busy) {
        if (!m_lensTimer.isActive())
            m_lensTimer.start();
        return;
    }
    m_lensStepInFlight = true;
    const Recipe recipe = shownRecipe();
    const int generation = m_loupeGeneration;
    onEngine([this, recipe, generation] {
        RenderEngine::LensFrame made;
        QString error;
        try {
            made = m_engine->advanceLoupeLens(recipe);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, made, error, generation] {
            m_lensStepInFlight = false;
            if (generation != m_loupeGeneration || !m_loupeOn)
                return;
            if (!error.isEmpty()) {
                // the parts go on running the lens themselves
                flxlog::line("loupe: the lens's frame failed: %s", qPrintable(error));
                m_lensFrameFailed = true;
                m_lensFraction = -1;
            } else if (made.state == RenderEngine::LensFrame::Working) {
                m_lensFraction = made.fraction;
                m_lensDrafting = made.draft;
                if (made.draftMade) {
                    // The loupe's parts come from the draft now, in a few ms,
                    // wherever it goes: the drag is followed again. The place
                    // under it is printed from the draft unless it already
                    // shows as the export draws it.
                    m_lensFrameJustMade = true;
                    m_loupeMostPrinted = 1024;
                    if (m_loupeDrafted || m_loupeImage.isNull())
                        requestLoupe();
                }
                advanceLensFrame();
            } else {
                m_lensFramePending = false;
                m_lensFraction = -1;
                m_lensDrafting = false;
                // from the frame now, in a few ms: the drag is followed again
                if (made.state == RenderEngine::LensFrame::Ready) {
                    m_lensFrameJustMade = true;
                    // A part that ran the lens itself and did not fit the GPU
                    // halved what the loupe prints; a part of the frame needs
                    // no such room. Left halved, a loupe at a low magnification
                    // went on showing the preview's print enlarged, with the
                    // preview's lighter blur, for as long as the picture stayed open.
                    m_loupeMostPrinted = 1024;
                    requestLoupe();
                }
            }
            emit loupeChanged();
        }, Qt::QueuedConnection);
    });
}


// The loupe has rested on a draft of its place for a moment: the place as
// the export draws it, which with a lens takes some tenths of a second to
// seconds, so not while anything else is going on.
void Document::refineLoupe()
{
    if (!m_loupeOn || !m_loupeDrafted || !m_lensFramePending || m_lensFrameFailed)
        return;
    const bool busy = m_loupeInFlight || m_loupeAgain || m_loupeIdle.isActive() || m_isCropping || m_isExporting
        || m_hoverRecipe || m_isDecoding || !m_pending.isEmpty() || framesComing()
        || (m_sinceLoupeMove.isValid() && m_sinceLoupeMove.elapsed() < 250);
    if (busy) {
        m_loupeRefine.start();
        return;
    }
    m_loupeRefining = true;
    requestLoupe();
}


// MARK: - The folder, flags and batches

void Document::openFolder(const QString &given)
{
    const QString folder = FolderBrowser::canonical(given);
    m_error.clear();
    list(folder);
    const std::vector<FolderBrowser::Item> shown = m_browser.shown();
    const QString first = !shown.empty()                  ? shown.front().path
                          : !m_browser.items().empty()    ? m_browser.items().front().path
                                                          : QString();
    if (first.isEmpty()) {
        m_status = QStringLiteral("No pictures in %1").arg(QFileInfo(folder).fileName());
        emit changed();
        return;
    }
    const auto &items = m_browser.items();
    if (!m_file.isEmpty()
        && std::any_of(items.begin(), items.end(), [&](const FolderBrowser::Item &i) { return i.path == m_file; })) {
        m_browser.setSelection({m_file});
        emit changed();
        return;
    }
    m_browser.setSelection({first});
    open(first);
}

// The sidebar lists the folder of the picture opened, with it selected.
void Document::showFolder(const QString &path)
{
    const QString folder = FolderBrowser::canonical(QFileInfo(path).absolutePath());
    if (folder != m_browser.folder())
        list(folder);
    if (!m_browser.selection().count(path))
        m_browser.setSelection({path});
}

void Document::list(const QString &folder)
{
    std::vector<FolderBrowser::Item> items = FolderBrowser::listing(folder, FolderBrowser::Kind::Pictures);
    std::vector<std::pair<QString, qint64>> files;
    files.reserve(items.size());
    for (const FolderBrowser::Item &item : items)
        files.emplace_back(item.path, item.size);
    const auto records = m_library.load(folder, files);
    m_browser.show(folder, std::move(items), records);
    prefetchNeighbours();
}

std::optional<Look> Document::ownEdits(const QString &path)
{
    if (!m_browser.edited().count(path))
        return std::nullopt;
    if (path == m_file)
        return m_edits;
    if (const auto it = m_editsByImage.find(path); it != m_editsByImage.end())
        return it->second;
    if (const auto kept = m_library.record(path))
        return kept->edits;
    return std::nullopt;
}

void Document::scheduleRecord()
{
    m_recordTimer.start();
}

void Document::recordCurrent()
{
    m_recordTimer.stop();
    if (m_file.isEmpty())
        return;
    const Look now = m_edits;
    if (const auto kept = m_library.record(m_file); kept && kept->edits) {
        if (*kept->edits == now)
            return;
    } else {
        const auto opened = m_openedWith.find(m_file);
        if (opened == m_openedWith.end() || opened->second == now)
            return;
    }
    m_library.update(m_file, [&](ImageLibrary::Record &r) { r.edits = now; });
    m_browser.markEdited(m_file);
}

void Document::keepPrint(const QString &path)
{
    if (path.isEmpty() || path != m_file || !m_browser.edited().count(path) || m_isCropping || m_renderInFlight
        || m_display.isNull())
        return;
    m_browser.thumbnails().setPrint(m_display, path, m_edits);
}

void Document::prefetchNeighbours()
{
    const int generation = ++m_prefetchGeneration;
    if (m_file.isEmpty())
        return;
    std::vector<DecodeKey> wanted;
    for (int offset : {1, -1})
        if (const auto next = m_browser.neighbour(m_file, offset); next && *next != m_file)
            wanted.push_back(decodeKey(*next));
    std::vector<DecodeKey> keep = wanted;
    if (m_loaded)
        keep.push_back(m_loaded->key);
    if (m_requested)
        keep.push_back(*m_requested);
    if (lowOnMemory()) {
        // short of memory: the picture on screen alone, and fewer pictures in the sidebar
        keep = m_loaded ? std::vector<DecodeKey>{m_loaded->key} : std::vector<DecodeKey>{};
        wanted.clear();
        m_browser.thumbnails().trim();
        // and the original kept for showing again, unless it shows
        if (!m_showOriginal)
            m_originalFrame.reset();
    }
    std::erase_if(m_decoded, [&](const auto &d) { return std::find(keep.begin(), keep.end(), d.first) == keep.end(); });
    std::vector<DecodeKey> missing;
    for (const DecodeKey &key : wanted)
        if (std::none_of(m_decoded.begin(), m_decoded.end(), [&](const auto &d) { return d.first == key; }))
            missing.push_back(key);
    if (missing.empty())
        return;
    QTimer::singleShot(50, this, [this, missing, generation] { prefetchNext(missing, generation); });
}

// The sidebar's and the grid's prints wait while the picture being edited
// opens or renders (PrintGate); an edit's frames hold them half a second.
void Document::updatePrintGate()
{
    m_printGate->setBusy(m_isDecoding || m_renderInFlight || m_firstFrameDue || !m_pending.isEmpty());
}

// One at a time, the next first, on the prefetch engine, once the picture on
// screen has had its first frame and its edits' frames have paused for half a
// second: a decode holds the GPU for a while, and a slider moving behind it
// stalled (the Mac app's cce4175). Anything asked for meanwhile drops the
// rest; a step to the picture being decoded waits for it (m_awaitingAhead).
void Document::prefetchNext(std::vector<DecodeKey> keys, int generation)
{
    if (generation != m_prefetchGeneration || keys.empty())
        return;
    if (m_isDecoding || framesComing() || !m_pending.isEmpty()) {
        QTimer::singleShot(50, this, [this, keys, generation] { prefetchNext(keys, generation); });
        return;
    }
    const DecodeKey key = keys.front();
    keys.erase(keys.begin());
    if (std::any_of(m_decoded.begin(), m_decoded.end(), [&](const auto &d) { return d.first == key; })) {
        prefetchNext(keys, generation);
        return;
    }
    m_decodingAhead = key;
    const AppData data = m_data;
    QMetaObject::invokeMethod(m_prefetchContext, [this, key, keys, generation, data] {
        std::shared_ptr<const DecodedPicture> picture;
        if (generation == m_prefetchGeneration) {
            if (!m_prefetchEngine)
                m_prefetchEngine = std::make_unique<RenderEngine>(data);
            QElapsedTimer clock;
            clock.start();
            try {
                picture = std::make_shared<const DecodedPicture>(m_prefetchEngine->decode(key));
            } catch (const std::exception &) {
            }
            flxlog::line("decoded ahead %s in %.0f ms%s", qPrintable(QFileInfo(key.path).fileName()),
                         double(clock.nsecsElapsed()) / 1e6, picture ? "" : " (failed)");
            // the engine let go once nothing has been decoded ahead for a while
            QTimer::singleShot(30000, m_prefetchContext, [this, generation] {
                if (generation == m_prefetchGeneration)
                    m_prefetchEngine.reset();
            });
        }
        // back on the main thread, whether decoded or dropped: a step waiting
        // for it must hear either way
        QMetaObject::invokeMethod(this, [this, key, keys, generation, picture] {
            if (m_decodingAhead && *m_decodingAhead == key)
                m_decodingAhead.reset();
            if (m_awaitingAhead && m_awaitingAhead == m_generation && m_requested && *m_requested == key) {
                // a step to it waited for this decode; adopting it prefetches anew
                m_awaitingAhead = 0;
                if (picture)
                    finishDecode(picture, {}, key, m_generation);
                else
                    decodeNow(key, m_generation, 0);
                return;
            }
            if (generation != m_prefetchGeneration)
                return;
            if (picture)
                m_decoded.emplace_back(key, picture);
            QTimer::singleShot(50, this, [this, keys, generation] { prefetchNext(keys, generation); });
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

std::set<QString> Document::prefetchedPictures() const
{
    std::set<QString> out;
    for (const auto &[key, picture] : m_decoded)
        out.insert(key.path);
    return out;
}

void Document::updateBusy()
{
    if (m_pending.isEmpty() && !m_isDecoding) {
        m_busyTimer.stop();
        m_isBusy = false;
        if (m_status.startsWith(QStringLiteral("Opening ")))
            m_status = statusLine();
        return;
    }
    if (!m_isBusy && !m_busyTimer.isActive())
        m_busyTimer.start();
}

void Document::flagSelection(std::optional<ImageLibrary::Flag> flag)
{
    std::vector<QString> targets;
    for (const FolderBrowser::Item &item : m_browser.items())
        if (m_browser.selection().count(item.path))
            targets.push_back(item.path);
    if (targets.empty() && !m_file.isEmpty())
        targets = {m_file};
    flagPaths(targets, flag);
}

void Document::flagPaths(const std::vector<QString> &paths, std::optional<ImageLibrary::Flag> flag)
{
    for (const QString &path : paths) {
        m_library.update(path, [&](ImageLibrary::Record &r) { r.flag = flag; });
        m_browser.setFlag(flag, path);
    }
}

void Document::showNeighbour(int offset)
{
    const std::vector<FolderBrowser::Item> shown = m_browser.shown();
    const QString from = !m_file.isEmpty() ? m_file : !shown.empty() ? shown.front().path : QString();
    if (from.isEmpty())
        return;
    const auto next = m_browser.neighbour(from, offset);
    if (!next || *next == m_file)
        return;
    m_browser.setSelection({*next});
    open(*next);
}

void Document::pasteSettingsToSelected()
{
    if (!m_copied)
        return;
    const Look copied = m_copied->first;
    std::vector<std::pair<QString, Look>> pastedOn;
    for (const QString &path : m_browser.selectedForBatch()) {
        if (path == m_file) {
            pasteSettings();
            continue;
        }
        const Look before = edits(path);
        Look pasted = copied;
        pasted.recipe.masks = before.recipe.masks;
        pasted.recipe.lens.masks = before.recipe.lens.masks;
        pasted.recipe.gradients = before.recipe.gradients;
        pasted.recipe.geometry = before.recipe.geometry;
        pasted.recipe.shaped = before.recipe.shaped;
        pastedOutputSpace(pasted.recipe, *m_packs);
        if (pasted == before)
            continue;
        m_editsByImage[path] = pasted;
        m_historyByImage[path] = EditHistory<Look>::adding("Paste Settings", before, pasted, m_historyByImage[path]);
        if (!m_openedWith.count(path))
            m_openedWith[path] = before;
        m_library.update(path, [&](ImageLibrary::Record &r) { r.edits = pasted; });
        m_browser.markEdited(path);
        pastedOn.emplace_back(path, pasted);
    }
    m_browser.thumbnails().refresh(pastedOn);
    prefetchNeighbours();
    emit changed();
}

void Document::exportSelected(const QString &folder, ExportFormat format, int longEdge)
{
    if (m_browser.batch())
        return;
    recordCurrent();
    const std::vector<QString> paths = m_browser.selectedForBatch();
    if (paths.empty())
        return;
    // Each is metered on its own decode at the preview's size, so it prints
    // as it would on screen. The names are the picture's and the film's, as
    // Export's; a name already taken gets a number.
    struct Job {
        QString path, target;
        Look edits;
        DecodeKey proxy;
    };
    std::vector<Job> jobs;
    std::set<QString> taken;
    const QString extension = formatExtension(format);
    for (const QString &path : paths) {
        const Look e = edits(path);
        const ProfilePack *film = tryPack(*m_packs, e.recipe.filmStock);
        QString filmName = film ? QString::fromStdString(film->name) : QStringLiteral("film");
        filmName.remove(QLatin1Char(' '));
        if (const std::string lens = lensFileName(e.recipe); e.recipe.lensOnly)
            filmName = lens.empty() ? QStringLiteral("LensOnly") : QString::fromStdString(lens);
        else if (!lens.empty())
            filmName += QLatin1Char('_') + QString::fromStdString(lens);
        const QString stem = duplicates::exportStem(path) + QLatin1Char('_') + filmName;
        QString name = stem + QLatin1Char('.') + extension;
        for (int n = 2; taken.count(name.toLower()) || QFileInfo::exists(QDir(folder).filePath(name)); ++n)
            name = QStringLiteral("%1-%2.%3").arg(stem).arg(n).arg(extension);
        taken.insert(name.toLower());
        jobs.push_back({path, QDir(folder).filePath(name), e, decodeKey(path)});
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_batchCancel = cancel;
    m_browser.setBatch(FolderBrowser::Batch{0, int(jobs.size()), duplicates::name(jobs.front().path), folder});
    QPointer<Document> self(this);
    const AppData data = m_data;
    const ExportComment comment = exportComment();
    const bool tiles = renderInTiles();
    QThread *worker = QThread::create([self, jobs, cancel, format, longEdge, folder, data, comment, tiles] {
        // an engine of its own, so the picture on screen prints as before
        RenderEngine engine(data);
        QStringList failures;
        int done = 0;
        for (const Job &job : jobs) {
            if (*cancel)
                break;
            QMetaObject::invokeMethod(qApp, [self, done, name = duplicates::name(job.path)] {
                if (self && self->m_browser.batch()) {
                    FolderBrowser::Batch b = *self->m_browser.batch();
                    b.done = done;
                    b.current = name;
                    self->m_browser.setBatch(b);
                }
            });
            try {
                engine.setPicture(engine.decode(job.proxy), duplicates::file(job.path));
                engine.exportTo(job.edits.recipe, job.proxy, job.target, format, longEdge, comment, tiles);
            } catch (const std::exception &e) {
                failures << QStringLiteral("%1: %2").arg(duplicates::name(job.path), QString::fromUtf8(e.what()));
            }
            ++done;
        }
        const bool cancelled = *cancel;
        QMetaObject::invokeMethod(qApp, [self, failures, done, total = int(jobs.size()), cancelled, folder] {
            if (!self)
                return;
            if (self->m_browser.batch()) {
                FolderBrowser::Batch b = *self->m_browser.batch();
                b.done = done;
                self->m_browser.setBatch(b);
            }
            self->finishBatch(failures, total, cancelled, folder);
        });
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    m_batchThread = worker;
    worker->start(QThread::LowPriority);
    emit changed();
}

void Document::cancelBatch()
{
    if (m_batchCancel)
        *m_batchCancel = true;
}

void Document::finishBatch(const QStringList &failures, int total, bool cancelled, const QString &folder)
{
    const int done = m_browser.batch() ? m_browser.batch()->done : 0;
    m_browser.setBatch(std::nullopt);
    m_batchCancel.reset();
    if (cancelled) {
        m_status = QStringLiteral("Export stopped after %1 of %2").arg(done).arg(total);
    } else if (failures.isEmpty()) {
        m_status = QStringLiteral("Exported %1 print%2 to %3").arg(total).arg(total == 1 ? "" : "s").arg(QFileInfo(folder).fileName());
    } else {
        m_error = QStringLiteral("Exported %1 of %2; not exported: %3%4")
                      .arg(total - failures.size())
                      .arg(total)
                      .arg(failures.mid(0, 5).join(QStringLiteral("; ")))
                      .arg(failures.size() > 5 ? QStringLiteral("; …") : QString());
    }
    emit changed();
}

void Document::prepareToQuit()
{
    recordCurrent();
    if (m_batchCancel)
        *m_batchCancel = true;
    m_library.save(true);
}

// MARK: - Duplicates

void Document::duplicate(std::vector<QString> paths)
{
    if (paths.empty() && !m_file.isEmpty())
        paths = {m_file};
    if (paths.empty())
        return;
    recordCurrent();
    QString opening;
    for (const QString &path : paths) {
        const QString copy = duplicates::of(path, m_library.nextDuplicateNumber(duplicates::file(path)));
        std::optional<Look> edits;
        if (path == m_file)
            edits = m_edits;
        else if (const auto it = m_editsByImage.find(path); it != m_editsByImage.end())
            edits = it->second;
        else if (const auto kept = m_library.record(path); kept && kept->edits)
            edits = kept->edits;
        const std::optional<ImageLibrary::Flag> flag = m_browser.flag(path);
        m_library.update(copy, [&](ImageLibrary::Record &r) {
            r.edits = edits;
            r.flag = flag;
            r.removed = false;
        });
        m_browser.addDuplicate(copy, flag, edits.has_value());
        if (path == m_file)
            opening = copy;
    }
    if (!opening.isEmpty()) {
        m_browser.setSelection({opening});
        open(opening);
    }
    emit changed();
}

void Document::deleteDuplicates(const std::vector<QString> &paths)
{
    std::set<QString> doomed;
    for (const QString &path : paths)
        if (duplicates::isDuplicate(path))
            doomed.insert(path);
    if (doomed.empty())
        return;
    if (!m_file.isEmpty() && doomed.count(m_file)) {
        // its settings stay in the library until it is deleted below
        m_recordTimer.stop();
        const QString file = duplicates::file(m_file);
        m_browser.setSelection({file});
        open(file);
    }
    if (!m_pending.isEmpty() && doomed.count(m_pending))
        open(duplicates::file(m_pending));
    for (const QString &item : doomed) {
        m_library.update(item, [](ImageLibrary::Record &r) {
            r.removed = true;
            r.edits.reset();
            r.flag.reset();
        });
        m_editsByImage.erase(item);
        m_historyByImage.erase(item);
        m_openedWith.erase(item);
        std::erase(m_visited, item);
    }
    m_browser.removeDuplicates(doomed);
    emit changed();
}
