#include "RenderEngine.h"

#include "Exporter.h"
#include "TiledStages.h"
#include "ExportRecovery.h"
#include "FilmRenderer.h"
#include "Filters.h"
#include "GpuDecoder.h"
#include "GpuError.h"
#include "DebugLog.h"
#include "DepthMap.h"
#include "FocusField.h"
#include "FocusMap.h"
#include "DepthSwitch.h"
#include "Provenance.h"
#include "AppleRendering.h"
#include "version.h"

#include <QElapsedTimer>
#include <QDateTime>
#include <QFileInfo>
#include <QImageReader>
#include <rhi/qrhi.h>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX            // windows.h's min and max macros would hide std::min and std::max
#endif
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <windows.h>
#include <psapi.h>
#endif

#include <algorithm>
#include <exception>
#include <mutex>
#include <utility>
#include <cmath>
#include "DisplayColour.h"
#include "ScreenImage.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

QColorSpace outputColorSpace(const std::string &name)
{
    using P = QColorSpace::Primaries;
    using T = QColorSpace::TransferFunction;
    if (name == "Display P3")
        return QColorSpace(P::DciP3D65, T::SRgb);
    // the sRGB curve on Rec.2020's primaries, as the pixels are encoded
    // (encode_display), not the profile with a 2.4 power; named, as Qt
    // leaves a profile it has no name for unnamed
    if (name == "ITU-R BT.2020") {
        QColorSpace space(P::Bt2020, T::SRgb);
        space.setDescription(QStringLiteral("ITU-R BT.2020"));
        return space;
    }
    if (name == "ProPhoto RGB")
        return QColorSpace(P::ProPhotoRgb, T::Gamma, 1.80078125f);
    return QColorSpace(QColorSpace::SRgb);
}

namespace {

[[noreturn]] void fail(const QString &what)
{
    throw std::runtime_error(what.toStdString());
}


// The files the RAW decoder does not read: pictures already rendered, read
// colour-managed into the working space, linear Rec.2020, as the Mac reads
// them with Core Image.
bool isRendered(const QString &path)
{
    static const QStringList kinds{"jpg", "jpeg", "png", "tif", "tiff", "bmp", "webp", "heic", "heif"};
    return kinds.contains(QFileInfo(path).suffix().toLower());
}

DecodedPicture readRendered(const QString &path, int maxDimension)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        fail(QStringLiteral("cannot read %1: %2").arg(QFileInfo(path).fileName(), reader.errorString()));
    if (!image.colorSpace().isValid())
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    if (maxDimension > 0 && std::max(image.width(), image.height()) > maxDimension)
        image = image.scaled(QSize(maxDimension, maxDimension), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image = image.convertToFormat(QImage::Format_RGBA32FPx4);
    image.convertToColorSpace(QColorSpace(QColorSpace::Primaries::Bt2020, QColorSpace::TransferFunction::Linear));
    DecodedPicture picture;
    picture.pixels.width = image.width();
    picture.pixels.height = image.height();
    picture.pixels.channels = 4;
    picture.pixels.floats.resize(picture.pixels.count());
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(&picture.pixels.floats[size_t(y) * image.width() * 4], image.constScanLine(y),
                    size_t(image.width()) * 16);
    for (size_t i = 3; i < picture.pixels.floats.size(); i += 4)
        picture.pixels.floats[i] = 1;
    return picture;
}

// A depth map file: a greyscale picture of the upright, uncropped frame whose
// values are inverse depth, black at infinity and white the nearest. 16 bits
// are read as they are stored, anything else through Qt's greyscale. A PNG's
// text FLXNearestMetres gives the distance of white (65535) in metres, for
// a map from a model that estimates real distances.
std::shared_ptr<const DepthMap> readDepthMap(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(false);
    QImage image = reader.read();
    if (image.isNull()) {
        flxlog::line("depth: cannot read %s: %s", qPrintable(path), qPrintable(reader.errorString()));
        return nullptr;
    }
    // A PNG may say how far its nearest value lies: the text FLXNearestMetres.
    bool metres = false;
    const double nearest = image.text(QStringLiteral("FLXNearestMetres")).toDouble(&metres);
    if (image.format() != QImage::Format_Grayscale16)
        image = image.convertToFormat(QImage::Format_Grayscale16);
    std::vector<uint16_t> inverse(size_t(image.width()) * image.height());
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(inverse.data() + size_t(y) * image.width(), image.constScanLine(y), size_t(image.width()) * 2);
    // a map from elsewhere, or one made before the steps were laid crisp, draws them out over a few pixels
    auto map = std::make_shared<DepthMap>(image.width(), image.height(),
                                          crispDepthEdges(std::move(inverse), image.width(), image.height()));
    if (metres && nearest > 0 && std::isfinite(nearest))
        map->nearestMetres = nearest;
    flxlog::line("depth: %s, %d x %d, nearest at %.3f m", qPrintable(path), image.width(), image.height(),
                 map->nearestMetres);
    return map;
}

// What the lens stage is made from: its blocks byte for byte, and what its
// atlas, depth map and focus masks hold. Not where those lie in memory: a
// slice of a profile is made again when its settings come back (psf::slice
// keeps one), and a frame kept for those settings must still be found then.
std::string lensKey(const RenderSetup &s)
{
    std::string key;
    const auto add = [&](const void *p, size_t n) { key.append(static_cast<const char *>(p), n); };
    add(&s.lens, sizeof s.lens);
    add(&s.lensCharacter, sizeof s.lensCharacter);
    add(&s.lensDiffraction, sizeof s.lensDiffraction);
    add(&s.lensDiffractionReach, sizeof s.lensDiffractionReach);
    const char flags[2] = {char(s.lensCharacterActive), char(s.lensDiffractionActive)};
    add(flags, 2);
    const uint64_t atlas = s.atlas ? s.atlas->content : 0;
    const uint64_t atlasSize = s.atlas ? s.atlas->data.size() : 0;
    add(&atlas, sizeof atlas);
    add(&atlasSize, sizeof atlasSize);
    const uint64_t depth = s.depth ? s.depth->id : 0;
    add(&depth, sizeof depth);
    const uint64_t masks = s.focusField ? s.focusField->content() : 0;
    add(&masks, sizeof masks);
    return key;
}

} // namespace

// A GPU device for compute: Metal on a Mac; Direct3D 12 on Windows, else
// Direct3D 11, else Direct3D 11's software rasteriser.
std::unique_ptr<QRhi> makeDevice()
{
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams metal;
    if (QRhi *rhi = QRhi::create(QRhi::Metal, &metal))
        return std::unique_ptr<QRhi>(rhi);
#elif defined(Q_OS_WIN)
    QRhiD3D12InitParams d3d12;
    if (QRhi *rhi = QRhi::create(QRhi::D3D12, &d3d12))
        return std::unique_ptr<QRhi>(rhi);
    QRhiD3D11InitParams d3d11;
    if (QRhi *rhi = QRhi::create(QRhi::D3D11, &d3d11))
        return std::unique_ptr<QRhi>(rhi);
    if (QRhi *rhi = QRhi::create(QRhi::D3D11, &d3d11, QRhi::PreferSoftwareRenderer))
        return std::unique_ptr<QRhi>(rhi);
#endif
    return nullptr;
}

RenderEngine::RenderEngine(AppData data)
    : m_data(std::move(data))
{
}

// The GPU memory the app may still take, in bytes: the budget Windows gives
// it on the adapter it computes on, less what it holds; -1 where that is not
// known (a Mac's memory, shared with the CPU). FLX_GPU_BUDGET_MB caps the
// budget, to try a smaller card.
qint64 gpuMemoryFree(QRhi *rhi)
{
    qint64 budget = -1, used = 0;
#if defined(Q_OS_WIN)
    LUID luid{};
    bool known = false;
    if (rhi->backend() == QRhi::D3D12) {
        const auto *h = static_cast<const QRhiD3D12NativeHandles *>(rhi->nativeHandles());
        luid.LowPart = h->adapterLuidLow;
        luid.HighPart = h->adapterLuidHigh;
        known = true;
    } else if (rhi->backend() == QRhi::D3D11) {
        const auto *h = static_cast<const QRhiD3D11NativeHandles *>(rhi->nativeHandles());
        luid.LowPart = h->adapterLuidLow;
        luid.HighPart = h->adapterLuidHigh;
        known = true;
    }
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (known && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))
        && SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)))
        && SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        budget = qint64(info.Budget);
        used = qint64(info.CurrentUsage);
    }
#else
    Q_UNUSED(rhi);
#endif
    if (const qint64 cap = qEnvironmentVariableIntValue("FLX_GPU_BUDGET_MB"); cap > 0)
        budget = budget < 0 ? cap << 20 : std::min(budget, cap << 20);
    return budget < 0 ? -1 : std::max<qint64>(budget - used, 0);
}

// For the log (DebugLog): the GPU's memory as Windows counts it for the app,
// on the card and of the system's that the card shares, the app's own
// memory, and what the system has left.
std::string memoryLine(QRhi *rhi)
{
    char text[256] = "memory unknown";
#if defined(Q_OS_WIN)
    qint64 budget = -1, used = -1, sharedBudget = -1, sharedUsed = -1;
    if (rhi) {
        LUID luid{};
        bool known = false;
        if (rhi->backend() == QRhi::D3D12) {
            const auto *h = static_cast<const QRhiD3D12NativeHandles *>(rhi->nativeHandles());
            luid.LowPart = h->adapterLuidLow;
            luid.HighPart = h->adapterLuidHigh;
            known = true;
        } else if (rhi->backend() == QRhi::D3D11) {
            const auto *h = static_cast<const QRhiD3D11NativeHandles *>(rhi->nativeHandles());
            luid.LowPart = h->adapterLuidLow;
            luid.HighPart = h->adapterLuidHigh;
            known = true;
        }
        Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (known && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))
            && SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)))) {
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
                budget = qint64(info.Budget);
                used = qint64(info.CurrentUsage);
            }
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info))) {
                sharedBudget = qint64(info.Budget);
                sharedUsed = qint64(info.CurrentUsage);
            }
        }
    }
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof counters;
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters), sizeof counters);
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    GlobalMemoryStatusEx(&status);
    std::snprintf(text, sizeof text,
                  "GPU %lld of %lld MB, shared %lld of %lld MB; app %lld MB in RAM, %lld MB committed; RAM free %lld MB (%lu%% used)",
                  used >> 20, budget >> 20, sharedUsed >> 20, sharedBudget >> 20,
                  qint64(counters.WorkingSetSize) >> 20, qint64(counters.PrivateUsage) >> 20,
                  qint64(status.ullAvailPhys) >> 20, status.dwMemoryLoad);
#else
    Q_UNUSED(rhi);
#endif
    return text;
}

// The memory the system has left for the app, in bytes; -1 where not known.
qint64 hostMemoryFree()
{
#if defined(Q_OS_WIN)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    if (GlobalMemoryStatusEx(&status))
        return qint64(status.ullAvailPhys);
#endif
    return -1;
}

RenderEngine::~RenderEngine()
{
    resetDevice();
}

void RenderEngine::resetDevice()
{
    if (m_rhi)
        flxlog::line("engine: the GPU device let go (after an error, or the engine ends)");
    m_lensJob.reset();
    m_loupe = {};
    m_lastMasks.reset();
    m_previewNeedsUpload = !m_picture.floats.empty();
    m_renderer.reset();
    m_decoder.reset();
    m_rhi.reset();
}

void RenderEngine::ensureDevice()
{
    if (m_rhi)
        return;
    if (!m_builder) {
        m_packs = std::make_unique<PackLibrary>(m_data.packs);
        m_builder = std::make_unique<SetupBuilder>(*m_packs);
    }
    auto device = makeDevice();
    if (!device)
        fail("This computer has no GPU the app can compute on.");
    auto decoder = std::make_unique<GpuDecoder>(device.get());
    auto renderer = std::make_unique<FilmRenderer>(device.get(), FilmRenderer::Blur::Own);
    m_rhi = std::move(device);
    m_decoder = std::move(decoder);
    m_renderer = std::move(renderer);
    m_renderer->setSkipsUnchangedFilm(true);
    m_renderer->setMeasuresHistogram(true);
    // the screen's image at half float, rounded once at the end (ScreenImage)
    m_renderer->setDeepDisplay(true);
    // The print's exposure kept between a slider's ticks, within a
    // thirty-second of the GPU's memory, as the Mac's within one of Metal's
    // recommended working set; where that is unknown, an 8 GB Mac's 160 MB.
    // A 2560 px preview keeps 160 MB with grain, 4096 px 400 MB.
    const qint64 free = gpuMemoryFree(m_rhi.get());
    m_renderer->setKeptExposureBudget(free > 0 ? free / 32 : qint64(160) << 20);
}

void RenderEngine::logMemory()
{
    if (!flxlog::on())
        return;
    QString rhi;
    if (m_rhi) {
        const QRhiStats st = m_rhi->statistics();
        rhi = QStringLiteral("; engine's device: %1 blocks, %2 allocations, %3 MB used, %4 MB unused")
                  .arg(st.blockCount).arg(st.allocCount).arg(st.usedBytes >> 20).arg(st.unusedBytes >> 20);
    }
    flxlog::line("memory: %s%s", memoryLine(m_rhi.get()).c_str(), qPrintable(rhi));
}

QString RenderEngine::backendName() const
{
    return m_rhi ? QString::fromLatin1(m_rhi->backendName()) : QString();
}

DecodedPicture RenderEngine::decode(const DecodeKey &key)
try
{
    ensureDevice();
    if (isRendered(key.path))
        return readRendered(key.path, key.maxDimension);
    DecodeOptions options;
    options.whiteBalance = key.whiteBalance;
    options.reference = key.reference;
    options.temperature = float(key.temperature);
    options.tint = float(key.tint);
    options.maxDimension = key.maxDimension;
    options.nearSize = key.nearSize;
    options.appleColour = m_data.appleColour.toStdString();
    options.lensfunDir = m_data.lensfun.toStdString();
    options.camerasXml = m_data.camerasXml.toStdString();
    options.noiseProfiles = m_data.noiseProfiles.toStdString();
    // research runs: the decode without its capture sharpening
    if (qEnvironmentVariableIntValue("FLX_NO_CAPTURE_SHARPENING") == 1)
        options.sharpening = false;
    QElapsedTimer clock;
    clock.start();
    DecodePlan plan = planDecode(QFileInfo(key.path).absoluteFilePath().toStdString(), options);
    const double planned = double(clock.nsecsElapsed()) / 1e6;
    double gpu = 0;
    // The GPU's decode holds about 150 bytes a pixel of the mosaic at once,
    // 7 GB for a 45 MP sensor: where the card has not that much free, the
    // CPU decodes it, by the same arithmetic.
    const qint64 need = qint64(plan.width) * plan.height * 160, free = gpuMemoryFree(m_rhi.get());
    // a print's binned decode is under a megapixel: the CPU's, and the GPU
    // stays free for the picture being edited; one too small to bin, the GPU's
    const bool onCPU = binning(plan) > 0 || (free >= 0 && need > free * 8 / 10);
    DecodedPicture picture = onCPU ? decodePlan(std::move(plan)) : m_decoder->decode(std::move(plan), &gpu);
    // The decode's textures, some GB of them, go now rather than at this
    // engine's next frame: an engine that only decodes (the pictures ahead,
    // the sidebar's) has no next frame until its next decode, and held them
    // meanwhile, out of what the loupe and the export find free.
    if (!onCPU)
        flushGpuReleases(m_rhi.get());
    if (onCPU && qEnvironmentVariableIsSet("FLX_TIMING"))
        std::fprintf(stderr, "decode on the CPU: it needs %lld MB of the GPU's, which has %lld MB free\n",
                     need >> 20, free >> 20);
    if (flxlog::on())
        flxlog::line("decode %s at %d: %s, needs %lld MB of the GPU's %lld MB free; plan %.0f ms, pixels %.0f ms; %s",
                     qPrintable(QFileInfo(key.path).fileName()), key.maxDimension, onCPU ? "on the CPU" : "on the GPU",
                     need >> 20, free >> 20, planned, double(clock.nsecsElapsed()) / 1e6 - planned,
                     memoryLine(m_rhi.get()).c_str());
    if (qEnvironmentVariableIsSet("FLX_TIMING"))
        std::fprintf(stderr, "decode %s: plan %.0f ms, pixels %.0f ms (GPU frames %.0f ms)\n",
                     qPrintable(QFileInfo(key.path).fileName()), planned, double(clock.nsecsElapsed()) / 1e6 - planned,
                     gpu * 1e3);
    return picture;
} catch (const GpuError &) {
    resetDevice();
    throw;
}

RenderEngine::Source RenderEngine::setPicture(DecodedPicture &&picture, const QString &path)
try
{
    ensureDevice();
    m_renderer->setPicture(picture.pixels.floats.data(), picture.pixels.width, picture.pixels.height);
    m_picture = std::move(picture.pixels);
    m_previewNeedsUpload = false;
    m_picturePath = path;
    m_originalLook = originalLookOf(picture);
    m_focal35 = picture.mosaic.photo.focalLength35 > 0 ? double(picture.mosaic.photo.focalLength35)
              : picture.mosaic.cropFactor > 0 ? double(picture.mosaic.focalLength * picture.mosaic.cropFactor) : 0;
    m_shutter = picture.mosaic.photo.shutter;
    m_iso = picture.mosaic.exposure.iso;
    m_fNumber = picture.mosaic.photo.aperture;
    m_widest = picture.mosaic.photo.widestAperture;
    // the full frame's long edge, which the preview is a reduced copy of
    m_fullLongEdge = std::max(picture.mosaic.cropWidth > 0 ? picture.mosaic.cropWidth : picture.mosaic.width,
                              picture.mosaic.cropHeight > 0 ? picture.mosaic.cropHeight : picture.mosaic.height);
    m_fullShortEdge = std::min(picture.mosaic.cropWidth > 0 ? picture.mosaic.cropWidth : picture.mosaic.width,
                               picture.mosaic.cropHeight > 0 ? picture.mosaic.cropHeight : picture.mosaic.height);
    m_sensorDiagonal = m_focal35 > 0 && picture.mosaic.focalLength > 0
        ? std::hypot(36.0, 24.0) * double(picture.mosaic.focalLength) / m_focal35 : 0;
    m_exposureReading.reset();
    m_printReading.reset();
    m_meteredArea.reset();
    m_lensLight.reset();
    m_lastMasks.reset();
    m_coverages.clear();
    m_renderer->setDodgeBurn({}, 0, 0);
    ++m_sourceID;
    QString camera = QString::fromStdString(picture.mosaic.make + " " + picture.mosaic.model).trimmed();
    return {m_sourceID, m_picture.width, m_picture.height, camera, picture.mosaic.focalLength,
            picture.mosaic.photo.shutter, picture.mosaic.exposure.iso, picture.mosaic.photo.aperture,
            picture.mosaic.photo.widestAperture, picture.mosaic.photo.smallestAperture, int(m_fullLongEdge)};
} catch (const GpuError &) {
    resetDevice();
    throw;
}

const Dump &RenderEngine::meteredArea(const FrameGeometry &upright)
{
    if (m_meteredArea && m_meteredArea->geometry == upright)
        return m_meteredArea->pixels;
    const GeometryMap map(upright, m_picture.width, m_picture.height);
    if (map.isIdentity)
        return m_picture;
    MeteredArea area{upright, {}};
    area.pixels.channels = 4;
    area.pixels.floats = map.resample(m_picture.floats, std::max(m_picture.width, m_picture.height),
                                      area.pixels.width, area.pixels.height);
    m_meteredArea = std::move(area);
    return m_meteredArea->pixels;
}

std::pair<Recipe, Metered> RenderEngine::resolve(const Recipe &recipe, const std::optional<FrameGeometry> &metering)
{
    Metered metered;
    if (m_picture.floats.empty())
        return {recipe, metered};
    Recipe working = recipe;
    const FrameGeometry geometry = metering.value_or(recipe.geometry).upright();
    if (recipe.autoExposure) {
        if (!m_exposureReading || m_exposureReading->stock != recipe.filmStock
            || m_exposureReading->geometry != geometry)
            m_exposureReading = ExposureReading{
                recipe.filmStock, geometry,
                m_builder->autoExposureEV(meteredArea(geometry), m_packs->pack(recipe.filmStock))};
        working.exposureEV = double(m_exposureReading->ev);
        metered.exposureEV = working.exposureEV;
    }
    working.lens.photoFocal35 = m_focal35;
    working.lens.photoShutter = m_shutter;
    working.lens.photoIso = m_iso;
    working.lens.photoFNumber = m_fNumber;
    working.lens.photoWidestAperture = m_widest;
    working.lens.photoSensorDiagonalMm = m_sensorDiagonal;
    working.lens.photoShortEdgePx = m_fullShortEdge;
    working.lens.sceneFocusMetres = sceneFocusMetres(working.lens, m_picturePath.toStdString());
    // Measured in advanced mode too: the advanced sliders' defaults are what
    // the simple boost would do to this picture.
    if (working.lens.active() || working.halationEnabled) {
        if (!m_lensLight || m_lensLight->first != geometry) {
            const Dump &area = meteredArea(geometry);
            m_lensLight.emplace(geometry, measureLensSceneLight(area.floats.data(),
                                                                size_t(area.width) * area.height, area.channels,
                                                                area.width));
        }
        working.lens.scene = m_lensLight->second;
    }
    if (!working.autoDensity && !working.autoGrade) {
        readPrintContrast(working);
        return {working, metered};
    }
    const PrintReadingKey key{working.filmStock, working.printStock, working.lensFilter, working.scanFilm,
                              working.plateIntensification, working.exposureEV, working.filterShiftY, working.filterShiftM,
                              working.densityCurveGamma, geometry};
    if (!m_printReading || m_printReading->first != key)
        m_printReading.emplace(key, m_builder->readPrint(working, meteredArea(geometry),
                                                         float(working.exposureEV)));
    if (!m_printReading->second) {
        readPrintContrast(working);
        return {working, metered};
    }
    Recipe resolved = m_builder->applyAuto(working, *m_printReading->second);
    readPrintContrast(resolved);
    if (resolved.autoDensity)
        metered.brightness = resolved.brightness;
    if (resolved.autoGrade)
        metered.grade = resolved.grade;
    return {resolved, metered};
}

void RenderEngine::readPrintContrast(Recipe &resolved)
{
    const LensSimulation &l = resolved.lens;
    // read with the switch off too, so turning it on shows its value at once
    if (!l.active() || l.advancedHighlights || !l.scene)
        return;
    const PrintContrastKey key{resolved.filmStock, resolved.printStock, resolved.lensFilter, resolved.scanFilm,
                               resolved.plateIntensification, resolved.processingTemperature, resolved.exposureEV, resolved.filterShiftY,
                               resolved.filterShiftM, resolved.densityCurveGamma, resolved.grade, l.scene->medianEV};
    if (!m_printContrast || m_printContrast->first != key) {
        double ratio = 0;
        try {
            ratio = m_builder->printContrastRatio(resolved, l.scene->medianEV);
        } catch (const std::exception &) {
        }
        m_printContrast.emplace(key, ratio);
    }
    resolved.lens.printContrastRatio = m_printContrast->second;
}

BuiltSetup RenderEngine::setupFor(const Recipe &resolved, int width, int height, const std::string &picture, bool finalQuality)
{
    BuiltSetup built = m_builder->build(resolved, float(resolved.exposureEV), width, height);
    // The export and the 100% loupe gather bokeh with many more taps for
    // crisp edges; the interactive preview stays light while editing.
    built.setup.lens.shading.y = finalQuality ? 1.0f : 0.0f;
    // The preview takes the profile bokeh's ray and prefilter choices at the
    // full frame's scale, so it shows what the export will.
    built.setup.lens.shading.z = !finalQuality && m_fullLongEdge > 0
        ? float(std::max(1.0, m_fullLongEdge / double(std::max(width, height)))) : 1.0f;
    // Sharp area from the focus shape and the depth map: outside the shape the
    // picture's depth map (DepthSwitch.h) sets each pixel's defocus, times the
    // shape's fall-off. The focus lies at the depth under the shape's centre.
    // Depth range scales the defocus; Focus depth is how far from the focus,
    // in defocus, nothing blurs (100 %: 0.5, from two thirds of the focus
    // distance to twice it). The size of the blur at a defocus is the lens's
    // at its aperture, format and focus distance (SetupBuilder): the scene's
    // own distance where the map gives metres (sceneFocusMetres, set in
    // resolve), else Profile focus distance.
    if (resolved.lens.active() && resolved.lens.sharpFrom == 1) {
        if (const auto depth = depthMapFor(picture)) {
            const float focus = depth->focus(resolved.lens.cx / 100, resolved.lens.cy / 100);
            if (resolved.lens.sceneFocusMetres > 0)
                flxlog::line("depth: the focus lies at %.2f m", resolved.lens.sceneFocusMetres);
            built.setup.depth = depth;
            built.setup.lens.depth = {1, float(resolved.lens.depthRange / 100), focus,
                                      float(resolved.lens.depthField / 200)};
        }
    }
    // Focus masks: areas with their own share of the blur, laid over the
    // focus shape's fall-off before the depth and the lens count (FocusField.h).
    // Not where the lens has no focus shape: the Custom Lens's blur over the
    // whole frame, and a profile with its out-of-focus blur off.
    if (resolved.lens.active()) {
        const float mode = built.setup.lens.mask.z;
        if (!(mode > 1.5f && mode < 2.5f) && mode < 4.5f) {
            // The masks lie where they were drawn on the picture the lens
            // shows; its distortion moves the picture after the blur.
            FocusWarp warp;
            const LensCharacterBlock &character = built.setup.lensCharacter;
            if (built.setup.lensCharacterActive && character.gains.x != 0 && character.geometry.z > 0 &&
                !resolved.lens.masks.empty()) {
                for (int i = 0; i < int(character.geometry.z) && i < 16; ++i)
                    warp.nodes.push_back({character.nodes[i].x, character.nodes[i].y});
                warp.gain = character.gains.x;
                warp.fill = character.geometry.y;
                warp.fades = mode < 1.5f;
                if (warp.fades) {
                    warp.shape = resolved.lens;
                    warp.shape.masks.clear();
                }
            }
            if (const auto field = FocusField::of(resolved.lens.fieldMasks(), width, height, warp,
                                                    FocusSurround::of(resolved.lens, std::max(m_fullLongEdge, double(std::max(width, height)))))) {
                built.setup.focusField = field;
                // a blurring mask goes as far as the focus shape blurs the frame, no further
                const double ceiling = FocusMap(resolved.lens, width, height, 0).largestShare();
                built.setup.lens.masks = {1, float(ceiling), 0, 0};
            }
        }
    }
    // What an export or the loupe draws the blur at, for checking it against
    // the lens: the on-axis spot at full defocus behind the focus.
    if (finalQuality && built.setup.atlas && built.setup.lens.aperture.x > 0 && built.setup.atlas->data.size() > 2) {
        const auto &data = built.setup.atlas->data;
        const size_t fields = size_t(data[0].x), defocus = size_t(data[0].y), azimuths = size_t(data[1].y);
        const size_t cells = 1 + fields + defocus + (azimuths > 1 ? azimuths : 0);
        if (cells < data.size()) {
            const RenderSetup &s = built.setup;
            const double unit = s.lens.aperture.x / std::max(s.lens.character.y, 0.01f);
            const double over = std::max(s.lens.character.w, 1.0f);
            flxlog::line("lens: f/%.3g focused at %.2f m, frame %.1f x %.1f mm, %d x %d px: at defocus %.2g the blur's "
                         "radius is %.1f px (maximum %.1f px, the lens's own unit x%.2f)",
                         resolved.lens.apertureF, resolved.lens.focusDistance(), double(s.recipe.frameLongMM),
                         double(s.recipe.frameShortMM), width, height, double(data[1 + fields].x),
                         std::min(unit, unit * over * data[cells].x), unit, over);
        }
    }
    // the effects' sizes follow the frame, so the preview blooms as the export does
    built.setup.effects = effectsFor(resolved.effects, std::max(width, height));
    if (resolved.effectMask == 3) {
        // Highlight boost's mask view: FilmRenderer shows the lens's
        // selection in place of the print
        built.setup.effects.mask = 3;
    } else if (resolved.effectMask != 0) {
        // the mask view: the effect's selection at its threshold and size,
        // whatever its Amount
        GlowLook look = resolved.effects.value_or(GlowLook::off());
        look.bloom.enabled = look.glow.enabled = true;
        look.bloom.amount = std::max(look.bloom.amount, 1.0);
        look.glow.amount = std::max(look.glow.amount, 1.0);
        built.setup.effects = effectsFor(look, std::max(width, height));
        built.setup.effects.mask = resolved.effectMask;
        built.setup.effects.maskSpread = resolved.effectMaskSpread;
    }
    if (built.setup.lensOnly) {
        // Original's rendering of this file, with Exposure set by hand on
        // top (Auto exposure meters the film, so it counts as 0 here)
        const OriginalLook &o = m_originalLook;
        const float userEV = resolved.autoExposure ? 0.0f : float(resolved.exposureEV);
        LensOnlyBlock &b = built.setup.lensOnlyBlock;
        if (o.raw) {
            const float s = applerendering::shadowBias(o.dng) / 1000;
            b.params = {std::exp2(o.baselineExposure - o.decodedExposure + userEV), s * std::exp2(o.baselineExposure),
                        1 / (1 - s), 1};
        } else {
            b.params = {std::exp2(userEV), 0, 1, 0};
        }
        built.setup.effects = {};
        built.setup.printCurves.clear();
    }
    // the grain's seed is the picture's name, the same wherever its folder is
    built.setup.fileSeed = fnv1a(QFileInfo(QString::fromStdString(picture)).fileName().toStdString());
    built.setup.grainSeed = fnv1a(resolved.filmStock) ^ (built.setup.fileSeed * 0x9E3779B9u);
    // a screen plate's granules: the picture's own screen (print_and_scan)
    built.setup.print.flags2.z = int32_t(built.setup.fileSeed);
    return built;
}

double RenderEngine::focal35Of(const DecodedPicture &picture) const
{
    const auto &m = picture.mosaic;
    if (m.photo.focalLength35 > 0)
        return double(m.photo.focalLength35);
    if (!(m.focalLength > 0))
        return 0;
    const float crop = m.cropFactor > 0 ? m.cropFactor
                                        : cameraCropFactor(m.make, m.model, m_data.lensfun.toStdString());
    return double(m.focalLength) * crop;
}

// The distance the scene's focus lies at, in metres, where this picture's
// depth map gives real distances and sets an optical profile's blur: the
// map's distance under the focus shape's centre. 0 otherwise.
double RenderEngine::sceneFocusMetres(const LensSimulation &l, const std::string &picture)
{
    if (!l.active() || l.sharpFrom != 1 || l.profileId.empty())
        return 0;
    const auto depth = depthMapFor(picture);
    if (!depth || !(depth->nearestMetres > 0))
        return 0;
    return std::clamp(depth->nearestMetres / double(depth->focus(l.cx / 100, l.cy / 100)), 0.001, 1e6);
}

// The depth map the test switch holds for this picture (DepthSwitch.h), read
// once and again when its file is written again.
std::shared_ptr<const DepthMap> depthMapOf(const QString &picture)
{
    struct Loaded {
        QString path;
        qint64 written = 0;
        std::shared_ptr<const DepthMap> map;
    };
    static std::mutex lock;
    static std::vector<Loaded> loaded;
    const QString path = depthMapFile(picture);
    if (path.isEmpty())
        return nullptr;
    const qint64 written = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    const std::lock_guard guard(lock);
    for (const Loaded &m : loaded)
        if (m.path == path && m.written == written)
            return m.map;
    std::erase_if(loaded, [&](const Loaded &m) { return m.path == path; });
    // the preview's picture and the loupe's or the export's
    if (loaded.size() >= 2)
        loaded.erase(loaded.begin());
    loaded.push_back({path, written, readDepthMap(path)});
    return loaded.back().map;
}

std::shared_ptr<const DepthMap> RenderEngine::depthMapFor(const std::string &picture)
{
    return depthMapOf(QString::fromStdString(picture));
}

void RenderEngine::updateMasks(const std::vector<LocalMask> &masks)
{
    if (m_lastMasks && *m_lastMasks == masks)
        return;
    m_lastMasks = masks;
    const maskraster::Size size = maskraster::mapSize(m_picture.width, m_picture.height);
    std::map<std::string, Coverage> kept;
    std::vector<std::pair<const LocalMask *, const std::vector<float> *>> drawn;
    for (const LocalMask &mask : masks) {
        if (!maskraster::isActive(mask))
            continue;
        const maskraster::Geometry geometry(mask);
        auto it = m_coverages.find(mask.id);
        if (it != m_coverages.end() && it->second.geometry == geometry)
            kept.emplace(mask.id, std::move(it->second));
        else
            kept.emplace(mask.id, Coverage{geometry, maskraster::coverage(mask, size.width, size.height)});
    }
    m_coverages = std::move(kept);
    for (const LocalMask &mask : masks)
        if (const auto it = m_coverages.find(mask.id); it != m_coverages.end() && maskraster::isActive(mask))
            drawn.emplace_back(&mask, &it->second.alpha);
    if (drawn.empty())
        m_renderer->setDodgeBurn({}, 0, 0);
    else
        m_renderer->setDodgeBurn(maskraster::combine(drawn, size.width, size.height), size.width, size.height);
}

// GeometryUniforms(map): the print's pixel to the frame's.
void RenderEngine::shape(RenderSetup &s, const GeometryMap &map, bool coverage)
{
    const Affine &t = map.outputToSource;
    s.shape.columns = {float(t.a), float(t.b), float(t.c), float(t.d)};
    s.shape.offsetSize = {float(t.tx), float(t.ty), float(map.sourceWidth), float(map.sourceHeight)};
    s.shape.active = {map.isIdentity ? 0 : 1, 0, 0, 0};
    s.encode.columns = s.shape.columns;
    s.encode.offsetSize = s.shape.offsetSize;
    s.encode.active = s.shape.active;
    s.encode.modes.y = coverage && !map.isIdentity ? 1 : 0;
    s.outputWidth = map.outputWidth();
    s.outputHeight = map.outputHeight();
    s.stages.shaped = !map.isIdentity;
}

std::optional<RenderEngine::Output> RenderEngine::render(const Recipe &recipe, int expected, bool wholeFrame,
                                                         const std::optional<FrameGeometry> &metering)
try
{
    if (expected != m_sourceID || m_picture.floats.empty())
        return std::nullopt;
    ensureDevice();
    if (m_previewNeedsUpload) {
        m_renderer->setPicture(m_picture.floats.data(), m_picture.width, m_picture.height);
        m_previewNeedsUpload = false;
    }
    QElapsedTimer clock;
    clock.start();
    Output out;
    std::tie(out.resolved, out.metered) = resolve(recipe, metering);
    const double tResolve = double(clock.nsecsElapsed()) / 1e6;
    out.map = GeometryMap(out.resolved.geometry, m_picture.width, m_picture.height, wholeFrame);
    BuiltSetup built = setupFor(out.resolved, m_picture.width, m_picture.height, m_picturePath.toStdString(), false);
    // while the crop is drawn, the corners levelling leaves empty are transparent
    shape(built.setup, out.map, wholeFrame);
    updateMasks(out.resolved.masks);
    const double tBuild = double(clock.nsecsElapsed()) / 1e6;
    m_renderer->load(built.setup);
    const double tLoad = double(clock.nsecsElapsed()) / 1e6;
    QByteArray display;
    FilmRenderer::Histogram histogram;
    const double gpu = m_renderer->render(&display, &histogram) * 1e3;
    out.histogram = PrintHistogram{std::move(histogram.after), std::move(histogram.before)};
    const double tRender = double(clock.nsecsElapsed()) / 1e6;
    const QSize size = m_renderer->outputSize();
    const int w = size.width(), h = size.height();
    const bool transparent = built.setup.encode.modes.y != 0;
    // The print at 16 bits, as the renderer encoded it (encode_screen): it is
    // converted for the screen, and scaled to the window, at that precision,
    // and rounded to 8 bits once, with dither, where it is drawn (ScreenImage).
    QImage image = screenimage::fromHalf(reinterpret_cast<const uchar *>(display.constData()), display.size(), w, h,
                                         transparent);
    display.clear();
    image.setColorSpace(outputColorSpace(out.resolved.outputColorSpace));
    // For a monitor with a profile of its own, the print goes to it straight
    // from the output space, nothing clipped to sRGB on the way (DisplayColour).
    const QImage shown = displaycolour::active() ? displaycolour::toScreen(image) : QImage();
    // the print in sRGB: the sidebar's picture at 8 bits, and the screen's elsewhere
    if (out.resolved.outputColorSpace != "sRGB")
        image.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    out.image = screenimage::dithered(image);
    out.shown = shown.isNull() ? image : shown;
    out.milliseconds = double(clock.nsecsElapsed()) / 1e6;
    if (qEnvironmentVariableIsSet("FLX_GPU_STATS")) {
        const QRhiStats st = m_rhi->statistics();
        std::fprintf(stderr, "rhi: %d blocks, %d allocations, %.0f MB used, %.0f MB unused, %.0f MB in all; free %lld MB\n",
                     st.blockCount, st.allocCount, st.usedBytes / 1e6, st.unusedBytes / 1e6, st.totalUsageBytes / 1e6,
                     gpuMemoryFree(m_rhi.get()) >> 20);
    }
    out.breakdown = QStringLiteral("resolve %1, build %2, load %3, frame %4 (GPU+readback %5), image %6")
                        .arg(tResolve, 0, 'f', 1).arg(tBuild - tResolve, 0, 'f', 1).arg(tLoad - tBuild, 0, 'f', 1)
                        .arg(tRender - tLoad, 0, 'f', 1).arg(gpu, 0, 'f', 1).arg(out.milliseconds - tRender, 0, 'f', 1);
    return out;
} catch (const GpuError &) {
    resetDevice();
    throw;
}

QSize RenderEngine::exportTo(const Recipe &recipe, const DecodeKey &key, const QString &path, ExportFormat format,
                             int longEdge, const ExportComment &comment, bool forceTiles, const ExportProgress &progress)
{
    return withExportRecovery(forceTiles || qEnvironmentVariableIsSet("FLX_EXPORT_TILES"),
                              [&](bool &tiled) {
                                  return exportOnce(recipe, key, path, format, longEdge, comment, tiled, progress);
                              },
                              [this] { resetDevice(); });
}

QSize RenderEngine::exportOnce(const Recipe &recipe, const DecodeKey &key, const QString &path, ExportFormat format,
                               int longEdge, const ExportComment &comment, bool &tiled, const ExportProgress &progress)
{
    const auto report = [&](double fraction, const char *stage) {
        if (progress)
            progress(std::clamp(fraction, 0.0, 1.0), stage);
    };
    // a part of the whole, from `from` to `to`, as a stage counts its tiles
    const auto stagePart = [&](double from, double to, const char *stage) {
        return std::function<void(double)>([=, &report](double done) { report(from + (to - from) * done, stage); });
    };
    report(0, "reading");
    // the loupe's lens frame, where one is being made, begins again after: its
    // tiles' textures are the export's to use
    m_lensJob.reset();
    m_lensJobKey.clear();
    ensureDevice();
    // exactly the values on screen, metered on the same decode
    const Recipe resolved = resolve(recipe).first;
    DecodeKey full = key;
    full.maxDimension = 0;
    // The loupe's frame where it holds this decode (decoding a 40 MP raw
    // again takes a second or more); else the file decoded now.
    DecodedPicture picture;
    const bool held = m_fullKey && *m_fullKey == full && !m_full.floats.empty();
    if (!held)
        picture = decode(full);
    report(0.1, "reading");
    const Dump &frame = held ? m_full : picture.pixels;
    const RawMosaic &m = held ? m_fullMosaic : picture.mosaic;
    if (qEnvironmentVariableIsSet("FLX_TIMING") && held)
        std::fprintf(stderr, "export from the loupe's frame: no decode\n");
    // Lens only renders as this decode's Original does
    struct Keep {
        OriginalLook &look, before;
        ~Keep() { look = before; }
    } keep{m_originalLook, m_originalLook};
    m_originalLook = held ? m_fullOriginalLook : originalLookOf(picture);
    const int w = frame.width, h = frame.height;
    std::vector<float> linear;
    QSize out;
    // The whole print at once where the card holds it; else in tiles, each
    // printed as part of the whole (printPart), which come out as the whole
    // print's pixels there.
    const GeometryMap whole(resolved.geometry, w, h);
    const qint64 framePixels = qint64(w) * h, printPixels = qint64(whole.outputWidth()) * whole.outputHeight();
    const qint64 inter = framePixels > 12'000'000 ? 8 : 16;
    qint64 need = framePixels * (16 + 11 * inter + 16 + 4);
    if (resolved.lens.active())
        need += framePixels * (6 + ((resolved.lens.boostEV() != 0 || resolved.lens.boostSaturation() != 100) && inter == 8 ? 16 : 0));
    if (!whole.isIdentity)
        need += printPixels * (5 * inter + 16 + 4);
    if (resolved.effects && resolved.effects->isActive())
        need += printPixels * (6 * inter + 16);
    const qint64 free = gpuMemoryFree(m_rhi.get());
    tiled = tiled || (free >= 0 && need > free * 8 / 10);
    if (tiled) {
        const int pw = whole.outputWidth(), ph = whole.outputHeight();
        // a box as large as half of what is free holds, at about 250 bytes
        // a pixel for the box, a shaped part and the effects
        const int most = free < 0 ? 4096 : std::clamp(int(std::sqrt(double(free) * 0.5 / 250)), 1024, 4096);
        const int tile = std::clamp(most / 2 / 256 * 256, 512, 2048);
        if (qEnvironmentVariableIsSet("FLX_TIMING"))
            std::fprintf(stderr, "export in %d px tiles: the whole print needs %lld MB of the GPU's, which has %lld MB free\n",
                         tile, need >> 20, free >> 20);
        PartRenderer tiles;
        const std::string picturePath = key.path.toStdString();
        BuiltSetup built = setupFor(resolved, w, h, picturePath);
        RenderSetup &film = built.setup;
        const qint64 stageBudget = free < 0 ? qint64(512) << 20 : std::max<qint64>(1, free / 2);
        // the light through the lens, in a frame of its own: the held one stays as decoded
        // (the loupe's, where it has made it from this frame with this lens)
        Dump lensed;
        const bool lens = film.lens.aperture.x > 0 || film.lens.shading.x > 0 || film.lensCharacterActive
                          || film.lensDiffractionActive;
        const KeptLens *kept = lens && held ? keptLens(lensKey(film)) : nullptr;
        if (lens && !kept)
            lensed = renderTiledLens(m_rhi.get(), frame, film, stageBudget, tile, stagePart(0.1, 0.45, "lens"));
        const Dump &film0 = kept ? kept->frame : lensed.floats.empty() ? frame : lensed;

        // Scene metering, lamp halation, crop and grain all use the original resolved setup.
        // Only remove the passes whose full-resolution inputs cross a stage boundary.
        film.lens = {};
        film.lensDiffractionActive = film.lensCharacterActive = false;
        const EffectsParams effects = std::exchange(film.effects, {});
        auto curves = std::move(film.printCurves);
        film.printCurves.clear();
        linear.resize(size_t(pw) * ph * 4);
        const int tilesAcross = (pw + tile - 1) / tile, tilesDown = (ph + tile - 1) / tile;
        int printedTiles = 0;
        const double filmFrom = lens ? 0.45 : 0.1;
        for (int ty = 0; ty < ph; ty += tile)
            for (int tx = 0; tx < pw; tx += tile) {
                report(filmFrom + (0.85 - filmFrom) * printedTiles++ / std::max(1, tilesAcross * tilesDown), "film");
                const QRect window(tx, ty, std::min(tile, pw - tx), std::min(tile, ph - ty));
                std::vector<float> part;
                printPart(tiles, film0, picturePath, resolved, window, most, nullptr, &part, &film);
                for (int y = 0; y < window.height(); ++y)
                    std::memcpy(&linear[(size_t(ty + y) * pw + size_t(tx)) * 4], &part[size_t(y) * window.width() * 4],
                                size_t(window.width()) * 16);
            }
        tiles = {};
        lensed.floats = {};
        picture.pixels.floats = {};
        film.effects = effects;
        film.printCurves = std::move(curves);
        out = QSize(pw, ph);
        finishTiledPrint(m_rhi.get(), linear, out, film, stageBudget, tile, stagePart(0.85, 0.95, "finishing"));
    } else {
        report(0.15, "film");
        FilmRenderer renderer(m_rhi.get(), FilmRenderer::Blur::Own);
        renderer.setPicture(frame.floats.data(), w, h);
        picture.pixels.floats = {};
        BuiltSetup built = setupFor(resolved, w, h, key.path.toStdString());
        const GeometryMap map(resolved.geometry, w, h);
        shape(built.setup, map, false);
        // the masks at the full size's map, which is as large as the preview's
        const maskraster::Size size = maskraster::mapSize(w, h);
        std::vector<std::vector<float>> coverages;
        std::vector<std::pair<const LocalMask *, const std::vector<float> *>> drawn;
        coverages.reserve(resolved.masks.size());
        for (const LocalMask &mask : resolved.masks)
            if (maskraster::isActive(mask))
                coverages.push_back(maskraster::coverage(mask, size.width, size.height));
        size_t next = 0;
        for (const LocalMask &mask : resolved.masks)
            if (maskraster::isActive(mask))
                drawn.emplace_back(&mask, &coverages[next++]);
        if (!drawn.empty())
            renderer.setDodgeBurn(maskraster::combine(drawn, size.width, size.height), size.width, size.height);
        renderer.load(built.setup);
        renderer.render(nullptr, &linear);
        out = renderer.outputSize();
    }
    // what the source says about the photograph (m, above)
    ExportMetadata metadata;
    metadata.make = QString::fromStdString(m.make);
    metadata.model = QString::fromStdString(m.model);
    metadata.lensMake = QString::fromStdString(m.lensMaker);
    metadata.lensModel = QString::fromStdString(m.lensModel);
    // A lens the file does not name (a manual or adapted one, its focal
    // length and aperture entered in the camera) from its LensInfo, as
    // ImageIO names it and the Mac's export writes it: "28.0 mm f/2.0".
    if (metadata.lensModel.isEmpty() && m.photo.minFocal > 0) {
        const auto number = [](float v) { return QString::number(v, 'f', 1); };
        QString name = number(m.photo.minFocal);
        if (m.photo.maxFocal > m.photo.minFocal)
            name += QLatin1Char('-') + number(m.photo.maxFocal);
        name += QStringLiteral(" mm");
        if (m.photo.maxApertureAtMin > 0) {
            name += QStringLiteral(" f/") + number(m.photo.maxApertureAtMin);
            if (m.photo.maxApertureAtMax > m.photo.maxApertureAtMin)
                name += QLatin1Char('-') + number(m.photo.maxApertureAtMax);
        }
        metadata.lensModel = name;
    }
    metadata.artist = QString::fromStdString(m.photo.artist);
    metadata.description = QString::fromStdString(m.photo.description);
    metadata.shutter = m.photo.shutter;
    metadata.aperture = m.photo.aperture;
    metadata.focalLength = m.focalLength;
    metadata.focalLength35 = m.photo.focalLength35;
    metadata.iso = int(std::lround(m.exposure.iso));
    metadata.taken = m.photo.taken;
    metadata.gps = m.photo.gps;
    for (int i = 0; i < 3; ++i) {
        metadata.latitude[i] = m.photo.latitude[i];
        metadata.longitude[i] = m.photo.longitude[i];
    }
    metadata.altitude = m.photo.altitude;
    metadata.latitudeRef = m.photo.latitudeRef;
    metadata.longitudeRef = m.photo.longitudeRef;
    metadata.altitudeRef = m.photo.altitudeRef;
    metadata.gpsStatus = m.photo.gpsStatus;
    metadata.rating = embeddedRating(key.path);
    const Provenance made = provenance(resolved, *m_packs, FLX_VERSION_TEXT, comment);
    metadata.software = QString::fromStdString(made.software);
    metadata.provenance = QString::fromStdString(made.description);
    report(0.95, "writing");
    const QSize written = writeExport(linear, out.width(), out.height(), path, format, resolved.outputColorSpace,
                                      metadata, longEdge);
    report(1, "writing");
    return written;
}

// MARK: - The loupe

void RenderEngine::holdFullFrame(DecodedPicture &&picture, const DecodeKey &key)
{
    m_lensJob.reset();                  // it reads the frame held
    m_lensJobKey.clear();
    m_fullOriginalLook = originalLookOf(picture);
    m_full = std::move(picture.pixels);
    m_fullFileName = QFileInfo(key.path).fileName().toStdString();
    m_fullPath = key.path.toStdString();
    m_fullKey = key;
    m_fullMosaic = std::move(picture.mosaic);
    m_fullMosaic.data = {};
    m_fullMosaic.linearRGB = {};
    m_lensNow = m_lensBefore = m_lensDraft = {};
    m_loupe.box = {};
    m_loupe.masks.reset();
    if (flxlog::on())
        flxlog::line("loupe: holds %s at full size, %d x %d; %s", m_fullFileName.c_str(), m_full.width, m_full.height,
                     memoryLine(m_rhi.get()).c_str());
}

void RenderEngine::releaseFullFrame()
{
    QElapsedTimer clock;
    clock.start();
    const bool held = !m_full.floats.empty();
    m_lensJob.reset();                  // it reads the frame held
    m_lensJobKey.clear();
    m_full = {};
    m_lensNow = m_lensBefore = m_lensDraft = {};
    m_fullKey.reset();
    m_fullMosaic = {};
    m_loupe = {};
    m_loupeFrom.reset();
    flushGpuReleases(m_rhi.get());
    if (flxlog::on())
        flxlog::line("loupe: full frame let go (%s) in %.0f ms; %s", held ? "one was held" : "none held",
                     double(clock.nsecsElapsed()) / 1e6, memoryLine(m_rhi.get()).c_str());
}

namespace {

// A blur's reach, as FilmRenderer::blur and GpuGraph::blurAll lay it: the
// radius of its taps; none below what each skips.
int blurReach(float sigma, float least)
{
    return sigma >= least ? int(gaussianTaps(sigma).size() / 2) : 0;
}

// How far the render reaches from a pixel: in the frame, through the film
// stage (scatter and halation, the couplers' diffusion, the grain's clouds
// when drawn on the frame, a shaped print's bicubic read), and in the print,
// after it (the grain's clouds on a shaped print, the grain's mean, Bloom &
// Glow). Every one is a finite kernel, so a part with these margins prints
// as the whole print does there.
struct Reach {
    int film = 0, print = 0;
};

Reach reachOf(const RenderSetup &s)
{
    const float pitch = s.pixelSizeUm;
    const RecipeParams &r = s.recipe;
    const HalationParams &h = s.halation;
    Reach reach;
    reach.film = 2;
    if (s.lens.aperture.x > 0) {
        const double squeeze = std::sqrt(double(s.lens.profile.w));
        const double radius = s.lens.aperture.x * std::max({squeeze, 1.0 / squeeze, s.lens.effects.x > 0 ? 2.0 : 1.0});
        const double lodRadius = s.lens.effects.x > 0 ? std::max(radius, 3.2 * s.lens.aperture.x) : radius;
        int level = std::clamp(int(std::ceil(std::log2(std::max(lodRadius / 4, 1.0)))), 0, 5);
        double extent = radius;
        if (s.atlas) {
            // A profile's in-focus spot (Entire image) is scaled by
            // character.z, not by the Bokeh in aperture.x, and each tap reads
            // a level as wide as up to a few times its ray spacing, up to 7
            // (lens_bokeh.comp).
            extent = std::max(radius, double(s.lens.character.z) * std::max(squeeze, 1.0 / squeeze));
            level = std::clamp(int(std::ceil(std::log2(std::max(4 * extent, 1.0)))), 0, 7);
        }
        int blur = int(std::ceil(extent)) + 2 * (1 << level);
        // With a depth map beside a focus shape the blur is drawn in depth
        // slices (GpuGraph::lensBokeh), whose passes read further around a
        // pixel than the gather alone: SliceReach::margin has the sum. It was
        // set at seven blur radii and 300 pixels here, twice what they read,
        // so that a loupe's part with a large blur did not fit the GPU.
        if (const SliceReach spread = sliceReach(s, s.lens); spread.slices)
            blur = spread.margin(blur);
        reach.film += blur;
    }
    if (s.lensDiffractionActive)
        reach.film += int(std::ceil(s.lensDiffractionReach));
    if (s.lensCharacterActive) {
        // The warp's largest shift, the fill scale's included, and the
        // local glare's radius with its reduced level's texels.
        const LensCharacterBlock &c = s.lensCharacter;
        double shift = 1 - double(c.geometry.y);
        for (int i = 0; i < int(c.geometry.z); ++i)
            shift = std::max(shift, std::abs(double(c.gains.x * c.nodes[i].y)) + 1 - double(c.geometry.y) +
                                    std::abs(double(c.gains.y)) * std::max(std::abs(double(c.nodes[i].z)),
                                                                          std::abs(double(c.nodes[i].w))));
        reach.film += int(std::ceil(shift * c.geometry.x)) + 2;
        if (c.gains.z > 0)
            reach.film += int(std::ceil(c.geometry.w)) + 64;
    }
    if (r.plateSmoothing > 0 || r.plateSmoothingColour > 0) {
        // a screen plate's smoothing within areas: 3 sigma a pass
        // (FilmRenderer, plate_smoothing.comp), each pass reading the last
        const double sigma = r.plateSmoothingUm / pitch;
        const int taps = std::clamp(int(std::ceil(3 * sigma)), 1, 16);
        const double stepPx = std::max(1.0, 3 * sigma / taps);
        reach.film += std::max(r.plateSmoothingPasses, 1) * (int(std::lround(taps * stepPx)) + 1);
    }
    if (s.stages.halation) {
        const float scatterAmount = r.cameraSharpness ? 0 : float(r.scatterAmount);
        const float core = meanOf(h.scatterCoreUm, 3) * float(r.scatterScale) / pitch;
        const float tail = meanOf(h.scatterTailUm, 3) * float(r.scatterScale) / pitch;
        int scatter = 0;
        if (scatterAmount > 0 && (core > 0.05f || tail > 0.05f))
            scatter = std::max(blurReach(std::max(core, 0.05f), 0), blurReach(std::max(tail * 1.5236f, 0.05f), 0));
        const float sigmaH = meanOf(h.halationFirstSigmaUm, 3) * float(r.halationScale) / pitch;
        int halation = 0;
        if (h.glassThicknessUm > 0) {
            // an unbacked glass plate's ring, and the reduction it is drawn at
            const GlassRing ring = glassRing(h.glassThicknessUm, h.glassIndex, float(r.halationScale), pitch, h.glassBacked);
            if (ring.radius > 0)
                halation = int(std::ceil(ring.reach)) + 2 * ring.factor;
        } else if (sigmaH > 0.05f) {    // its bounces blur what the scatter made, the widest last
            halation = blurReach(std::max(sigmaH * std::sqrt(float(std::max(h.bounces, 1))), 0.05f), 0);
        }
        reach.film += scatter + halation;
    }
    if (s.stages.couplers && !r.cameraSharpness && s.couplerDiffusionUm > 0) {
        const float sigma = s.couplerDiffusionUm * float(r.couplersDiffusion) / pitch;
        if (sigma > 0.4f)
            reach.film += blurReach(sigma, 0);
    }
    int grain = 0;
    if (s.stages.grain)
        for (int i = 0; i < 9; ++i)
            grain = std::max(grain, int(cloudFilter(double(s.grain.cloudUm[i] * float(r.grainScale) / pitch)).size() / 2));
    if (s.stages.shaped)
        reach.print += grain;
    else
        reach.film += grain;
    if (s.stages.grain)
        reach.print += blurReach(3, 0);         // the grain's mean, restored over 3 px
    const EffectsParams &e = s.effects;
    if (e.active()) {
        const int bloom = e.bloom ? blurReach(e.bloomSigma, 0.3f) : 0;
        const int haze = e.haze > 0 ? blurReach(e.hazeSigma, 0.3f) : 0;
        const int glow = e.glow ? blurReach(e.glowSigma, 0.3f) : 0;
        const int halation = e.halation ? blurReach(e.halationSigma, 0.3f) : 0;
        reach.print += std::max({bloom + haze, glow, halation});
    }
    return reach;
}

// [lo, hi) widened by `margin` on both sides, on a grid of `align` so the box
// keeps its size as the loupe moves, within [0, limit) and at most `most`
// wide: its start and its length.
std::pair<int, int> span(double lo, double hi, int margin, int limit, int align, int most)
{
    const double from = std::floor(lo) - margin, to = std::ceil(hi) + margin;
    // one step of the grid more than the margins need, so a start snapped
    // down onto it still covers them
    int size = int(std::ceil((to - from + align) / align)) * align;
    int start = int(std::floor(from / align)) * align;
    if (size > most) {
        // past the most, the margins shrink alike on both sides, the window kept whole
        size = std::max(most / align * align, int(std::ceil((hi - lo) / align)) * align + 2 * align);
        start = int(std::floor(((lo + hi) / 2 - size / 2.0) / align)) * align;
    }
    if (size >= limit)
        return {0, limit};
    start = std::clamp(start, 0, limit - size);
    return {start, size};
}

} // namespace

void RenderEngine::printPart(PartRenderer &part, const Dump &full, const std::string &picture, const Recipe &resolved,
                             const QRect &window, int most, std::vector<uint8_t> *display, std::vector<float> *linear,
                             const RenderSetup *film, bool draftLens)
{
    const int W = full.width, H = full.height;
    const GeometryMap map(resolved.geometry, W, H);
    const int pw = map.outputWidth(), ph = map.outputHeight();
    const int wx = window.x(), wy = window.y(), ww = window.width(), wh = window.height();

    RenderSetup s = film ? *film : setupFor(resolved, W, H, picture, !draftLens).setup;
    shape(s, map, false);
    const Reach reach = reachOf(s);
    constexpr int kAlign = 64;
    // A lens tile needs its complete footprint. Keep its pyramid anchored
    // to the same 32-pixel grid as the full frame, including right/bottom tiles.
    const bool optics = s.lens.aperture.x > 0 || s.lensCharacterActive || s.lensDiffractionActive;
    const int budgetSide = most;
    if (optics || film)
        most = std::max(W, H) + 2 * kAlign;
    QRect box, made;
    if (map.isIdentity) {
        const auto [bx, bw] = span(wx, wx + ww, reach.film + reach.print, W, kAlign, most);
        const auto [by, bh] = span(wy, wy + wh, reach.film + reach.print, H, kAlign, most);
        box = made = QRect(bx, by, bw, bh);
    } else {
        const auto [px, pwide] = span(wx, wx + ww, reach.print, pw, kAlign, most);
        const auto [py, phigh] = span(wy, wy + wh, reach.print, ph, kAlign, most);
        made = QRect(px, py, pwide, phigh);
        // the part's footprint in the frame
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (const PointD corner : {PointD{double(px), double(py)}, PointD{double(px + pwide), double(py)},
                                    PointD{double(px), double(py + phigh)}, PointD{double(px + pwide), double(py + phigh)}}) {
            const PointD f = map.outputToSource.apply(corner);
            x0 = std::min(x0, f.x), y0 = std::min(y0, f.y), x1 = std::max(x1, f.x), y1 = std::max(y1, f.y);
        }
        const auto [bx, bw] = span(x0, x1, reach.film, W, kAlign, most + 2 * reach.film);
        const auto [by, bh] = span(y0, y1, reach.film, H, kAlign, most + 2 * reach.film);
        box = QRect(bx, by, bw, bh);
    }

    if (optics || film) {
        box.setLeft(box.left() / kAlign * kAlign);
        box.setTop(box.top() / kAlign * kAlign);
        if (map.isIdentity) made = box;
        const int maxSide = m_rhi->resourceLimit(QRhi::TextureSizeMax);
        if (qint64(box.width()) * box.height() > qint64(budgetSide) * budgetSide ||
            std::max({box.width(), box.height(), made.width(), made.height()}) > maxSide) {
            if (linear && std::max(ww, wh) > (film ? 1 : 128)) {
                const bool vertical = ww >= wh;
                const int split = (vertical ? ww : wh) / 2;
                QRect first = window, second = window;
                if (vertical) { first.setWidth(split); second.setLeft(wx + split); }
                else { first.setHeight(split); second.setTop(wy + split); }
                std::vector<float> output(size_t(ww) * wh * 4);
                for (const QRect &slice : {first, second}) {
                    std::vector<float> pixels;
                    printPart(part, full, picture, resolved, slice, budgetSide, nullptr, &pixels, film);
                    for (int y = 0; y < slice.height(); ++y)
                        std::memcpy(&output[(size_t(slice.y()-wy+y)*ww + slice.x()-wx)*4],
                                    &pixels[size_t(y)*slice.width()*4], size_t(slice.width())*16);
                }
                *linear = std::move(output);
                return;
            }
            if (film)
                fail("The GPU cannot hold the film input needed for one output pixel.");
            fail("Lens and film effects need more tile memory. Reduce maximum blur radius or downstream glow size.");
        }
    }
    if (!part.renderer) {
        part.renderer = std::make_unique<FilmRenderer>(m_rhi.get(), FilmRenderer::Blur::Own);
        part.renderer->setSkipsUnchangedFilm(true);
        // a part for the screen (the loupe's) at half float, as the preview's print
        part.renderer->setDeepDisplay(display != nullptr);
    }
    m_partUploaded = box != part.box;
    m_partBox = box;
    if (box != part.box) {
        std::vector<float> pixels(size_t(box.width()) * box.height() * 4);
        for (int y = 0; y < box.height(); ++y)
            std::memcpy(&pixels[size_t(y) * box.width() * 4],
                        &full.floats[(size_t(box.y() + y) * W + size_t(box.x())) * 4], size_t(box.width()) * 16);
        part.renderer->setPicture(pixels.data(), box.width(), box.height(), qint64(W) * H);
        part.box = box;
    }
    // the masks at the full size's map, as the export draws them
    if (!part.masks || *part.masks != resolved.masks) {
        const maskraster::Size size = maskraster::mapSize(W, H);
        std::vector<std::vector<float>> coverages;
        std::vector<std::pair<const LocalMask *, const std::vector<float> *>> drawn;
        coverages.reserve(resolved.masks.size());
        for (const LocalMask &mask : resolved.masks)
            if (maskraster::isActive(mask))
                coverages.push_back(maskraster::coverage(mask, size.width, size.height));
        size_t next = 0;
        for (const LocalMask &mask : resolved.masks)
            if (maskraster::isActive(mask))
                drawn.emplace_back(&mask, &coverages[next++]);
        if (drawn.empty())
            part.renderer->setDodgeBurn({}, 0, 0);
        else
            part.renderer->setDodgeBurn(maskraster::combine(drawn, size.width, size.height), size.width, size.height);
        part.masks = resolved.masks;
    }

    // the setup of the whole print, for this part of it
    for (size_t i = 0; i + kGradientVec4s <= s.gradients.size(); i += kGradientVec4s) {
        s.gradients[i].x -= float(box.x());
        s.gradients[i].y -= float(box.y());
        s.gradients[i].z -= float(box.x());
        s.gradients[i].w -= float(box.y());
        s.gradients[i + 1].x -= float(box.x());     // an oval's second axis end
        s.gradients[i + 1].y -= float(box.y());
    }
    s.width = box.width();
    s.height = box.height();
    RenderSetup::Part p;
    p.frameWidth = W;
    p.frameHeight = H;
    p.boxX = box.x();
    p.boxY = box.y();
    p.printX = made.x();
    p.printY = made.y();
    if (map.isIdentity) {
        // the print is the box: the masks found in the frame through where it lies
        s.shape.columns = {1, 0, 0, 1};
        s.shape.offsetSize = {float(box.x()), float(box.y()), float(W), float(H)};
        s.shape.active = {0, 1, 0, 0};
        s.outputWidth = box.width();
        s.outputHeight = box.height();
    } else {
        // the part's pixel to the frame's: the whole print's, moved to where the part lies
        const Affine &t = map.outputToSource;
        s.shape.offsetSize.x += float(t.a * made.x() + t.c * made.y());
        s.shape.offsetSize.y += float(t.b * made.x() + t.d * made.y());
        p.held = s.shape;
        p.held.offsetSize.x -= float(box.x());
        p.held.offsetSize.y -= float(box.y());
        s.outputWidth = made.width();
        s.outputHeight = made.height();
    }
    s.encode.columns = s.shape.columns;
    s.encode.offsetSize = s.shape.offsetSize;
    s.encode.active = s.shape.active;
    s.encode.modes.y = 0;
    s.part = p;
    part.renderer->load(s);
    std::vector<uint8_t> screen;
    std::vector<float> print;
    part.renderer->render(display ? &screen : nullptr, linear ? &print : nullptr);
    const QSize out = part.renderer->outputSize();
    const int ox = wx - made.x(), oy = wy - made.y();
    if (ox < 0 || oy < 0 || ox + ww > out.width() || oy + wh > out.height())
        fail("the window is not inside what was printed for it");
    if (display) {
        const size_t bytes = size_t(part.renderer->displayBytes());
        display->resize(size_t(ww) * wh * bytes);
        for (int y = 0; y < wh; ++y)
            std::memcpy(&(*display)[size_t(y) * ww * bytes],
                        &screen[(size_t(oy + y) * out.width() + size_t(ox)) * bytes], size_t(ww) * bytes);
    }
    if (linear) {
        linear->resize(size_t(ww) * wh * 4);
        for (int y = 0; y < wh; ++y)
            std::memcpy(&(*linear)[size_t(y) * ww * 4], &print[(size_t(oy + y) * out.width() + size_t(ox)) * 4],
                        size_t(ww) * 16);
    }
}

bool RenderEngine::loupeFrameIsShown() const
{
    return !m_full.floats.empty() && m_fullKey && m_fullKey->path == m_picturePath;
}

const RenderEngine::KeptLens *RenderEngine::keptLens(const std::string &key)
{
    if (key.empty())
        return nullptr;
    if (m_lensNow.key == key)
        return &m_lensNow;
    if (m_lensBefore.key == key) {
        // back to the settings before these: their frame is the one in use
        // again, and these settings' frame the one to come back to
        std::swap(m_lensNow, m_lensBefore);
        flxlog::line("loupe: the lens's frame from before is used again; the other one is kept");
        return &m_lensNow;
    }
    return nullptr;
}

QImage RenderEngine::renderLoupe(const Recipe &recipe, QPointF centre, int width, int height, QRect *window,
                                QSize *print, bool *lensFramePending, bool draftParts, PartLens *partLens)
try
{
    if (lensFramePending)
        *lensFramePending = false;
    if (partLens)
        *partLens = PartLens::None;
    if (m_full.floats.empty() || width <= 0 || height <= 0)
        return {};
    // Between another picture's preview and its frame at full size, the
    // frame held is the last picture's, and the readings its recipe would be
    // printed with are the new one's: no part of that.
    if (!loupeFrameIsShown()) {
        flxlog::line("loupe part skipped: the frame held is not the picture on screen's");
        return {};
    }
    ensureDevice();
    QElapsedTimer logClock;
    logClock.start();
    const char *lensPath = "no lens";
    // the values the export would print with, metered on the preview
    const Recipe resolved = resolve(recipe).first;
    const double resolveMs = double(logClock.nsecsElapsed()) / 1e6;
    const GeometryMap map(resolved.geometry, m_full.width, m_full.height);
    const int pw = map.outputWidth(), ph = map.outputHeight();
    const int ww = std::min(width, pw), wh = std::min(height, ph);
    const int wx = std::clamp(int(std::lround(centre.x() * pw - ww / 2.0)), 0, pw - ww);
    const int wy = std::clamp(int(std::lround(centre.y() * ph - wh / 2.0)), 0, ph - wh);
    if (window)
        *window = QRect(wx, wy, ww, wh);
    if (print)
        *print = QSize(pw, ph);
    // A box at most this wide on the GPU, a third of what is free: Bloom &
    // Glow at their widest reach furthest, and past it their farthest light
    // is the box's edge.
    const double beforeFree = double(logClock.nsecsElapsed()) / 1e6;
    const qint64 free = gpuMemoryFree(m_rhi.get());
    const double freeMs = double(logClock.nsecsElapsed()) / 1e6 - beforeFree;
    const int most = free < 0 ? 3072 : std::clamp(int(std::sqrt(double(free) / 3 / 250)), 1024, 3072);
    std::vector<uint8_t> display;
    const QRect part(wx, wy, ww, wh);
    const int side = std::max(most, std::max(ww, wh) + 256);
    // With a lens: from the frame through the lens where one is kept for
    // these settings. Else the frame is asked for (advanceLoupeLens makes it
    // between other work), and for now the part comes from the draft frame
    // where that is made, or the lens is run for this part alone: as the
    // preview draws it where a draft is asked for, else as the export does,
    // which is slow.
    const double beforeSetup = double(logClock.nsecsElapsed()) / 1e6;
    BuiltSetup built = setupFor(resolved, m_full.width, m_full.height, m_fullPath);
    const double setupMs = double(logClock.nsecsElapsed()) / 1e6 - beforeSetup;
    RenderSetup &film = built.setup;
    const bool lens = film.lens.aperture.x > 0 || film.lens.shading.x > 0 || film.lensCharacterActive
                      || film.lensDiffractionActive;
    const std::string key = lens ? lensKey(film) : std::string();
    // a frame being made for other settings is of no use now
    if (m_lensJob && m_lensJobKey != key) {
        m_lensJob.reset();
        m_lensJobKey.clear();
    }
    const KeptLens *kept = lens ? keptLens(key) : nullptr;
    PartLens how = PartLens::None;
    if (lens)
        how = kept                                          ? PartLens::Frame
              : draftParts && m_lensDraft.key == key       ? PartLens::DraftFrame
              : draftParts && film.lens.aperture.x > 0     ? PartLens::DraftPart
                                                           : PartLens::Part;
    static const char *const paths[] = {"no lens", "lens frame kept", "draft lens frame kept", "draft lens for the part",
                                        "lens for the part"};
    lensPath = paths[int(how)];
    if (lensFramePending)
        *lensFramePending = lens && !kept;
    if (partLens)
        *partLens = how;
    const double beforePart = double(logClock.nsecsElapsed()) / 1e6;
    if (how == PartLens::Frame || how == PartLens::DraftFrame) {
        const KeptLens &from = kept ? *kept : m_lensDraft;
        film.lens = {};
        film.lensDiffractionActive = film.lensCharacterActive = false;
        if (m_loupeFrom != from.serial)
            m_loupe.box = {};
        m_loupeFrom = from.serial;
        printPart(m_loupe, from.frame, m_fullPath, resolved, part, side, &display, nullptr, &film);
    } else {
        if (m_loupeFrom != uint64_t(0))
            m_loupe.box = {};
        m_loupeFrom = 0;
        printPart(m_loupe, m_full, m_fullPath, resolved, part, side, &display, nullptr, nullptr,
                  how == PartLens::DraftPart);
    }
    if (flxlog::on()) {
        const double total = double(logClock.nsecsElapsed()) / 1e6;
        flxlog::line("loupe part of %s: %.1f ms (resolve %.1f, GPU memory asked %.1f, setup %.1f, part %.1f); "
                     "%s; window %d,%d %dx%d; box %dx%d %s; GPU free %lld MB, most %d",
                     m_fullFileName.c_str(), total, resolveMs, freeMs, setupMs, total - beforePart, lensPath,
                     wx, wy, ww, wh, m_partBox.width(), m_partBox.height(), m_partUploaded ? "uploaded" : "as held",
                     free >> 20, most);
    }
    // at 16 bits, as the preview's print: the canvas rounds it where it draws it
    QImage image = screenimage::fromHalf(display.data(), qsizetype(display.size()), ww, wh, false);
    image.setColorSpace(outputColorSpace(resolved.outputColorSpace));
    // for the screen, as the print on the canvas is (DisplayColour)
    if (displaycolour::active())
        return displaycolour::toScreen(image);
    if (resolved.outputColorSpace != "sRGB")
        image.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return image;
} catch (const GpuError &) {
    resetDevice();
    throw;
}

// The loupe's frame through the lens, a tile further: made between other
// work rather than all at once, as the whole frame takes seconds of the GPU
// (7 s for 24 MP with a soft-focus lens on a 12 GB card), through which
// nothing else was drawn and a drag stuttered.
//
// Where the lens blurs, a draft of the frame comes first: the blur gathered
// from 192 points a pixel as the preview does, not the export's 1536, so in
// about an eighth of the blur's work. What is in focus is as sharp in it as
// in the frame itself; the edges of blurred discs are softer. The loupe's
// parts come from it until the frame itself is whole.
//
// The frame made for the settings before these stays (m_lensBefore), so that
// undoing and redoing a change of the lens shows each at once. Where the
// system's memory is short, nothing is kept beside the frame in the making
// and no draft is made, as before there were either.
RenderEngine::LensFrame RenderEngine::advanceLoupeLens(const Recipe &recipe)
try
{
    if (!loupeFrameIsShown())
        return {};
    ensureDevice();
    QElapsedTimer clock;
    clock.start();
    const Recipe resolved = resolve(recipe).first;
    BuiltSetup built = setupFor(resolved, m_full.width, m_full.height, m_fullPath);
    RenderSetup &film = built.setup;
    const bool lens = film.lens.aperture.x > 0 || film.lens.shading.x > 0 || film.lensCharacterActive
                      || film.lensDiffractionActive;
    const std::string key = lens ? lensKey(film) : std::string();
    if (!lens || keptLens(key)) {
        m_lensJob.reset();
        m_lensJobKey.clear();
        return {lens ? LensFrame::Ready : LensFrame::None, 1};
    }
    if (!m_lensJob || m_lensJobKey != key) {
        m_lensJob.reset();
        // A frame takes 16 bytes a pixel of the system's memory, and its
        // making up to two more (a stage's source and what it draws). With
        // room for those beside what is held, the frame in use stays for
        // Ctrl+Z to come back to; the one from before it goes, and a draft
        // of other settings.
        const qint64 frameBytes = qint64(m_full.floats.size()) * qint64(sizeof(float));
        const qint64 hostFree = hostMemoryFree();
        const bool room = hostFree < 0 || hostFree > 3 * frameBytes + (qint64(2) << 30);
        m_lensBefore = {};
        if (m_lensDraft.key != key)
            m_lensDraft = {};
        if (!room)
            m_lensNow = m_lensDraft = {};
        // the draft first, where the lens blurs and no draft of these settings is made yet
        m_lensJobDraft = room && film.lens.aperture.x > 0 && m_lensDraft.key != key;
        if (m_lensJobDraft)
            film.lens.shading.y = 0;        // as setupFor's light preview, at full size
        const qint64 free = gpuMemoryFree(m_rhi.get());
        const int most = free < 0 ? 3072 : std::clamp(int(std::sqrt(double(free) / 3 / 250)), 1024, 3072);
        const int tile = std::clamp(most / 2 / 256 * 256, 512, 2048);
        m_lensJob = std::make_unique<TiledLensJob>(m_rhi.get(), m_full, film,
                                                   free < 0 ? qint64(512) << 20 : std::max<qint64>(1, free / 2), tile);
        m_lensJobKey = key;
        m_lensJobClock.start();
        m_lensJobWork = 0;
        flxlog::line("loupe: the lens's %s begun, %d px tiles, GPU free %lld MB, RAM free %lld MB%s",
                     m_lensJobDraft ? "draft frame" : "frame", tile, free >> 20, hostFree >> 20,
                     room ? "" : "; memory is short: nothing kept beside it, no draft");
    }
    const bool draft = m_lensJobDraft;
    const bool done = m_lensJob->advance();
    const double ms = double(clock.nsecsElapsed()) / 1e6;
    m_lensJobWork += ms;
    if (!done) {
        const double fraction = m_lensJob->fraction();
        flxlog::line("loupe: the lens's %s at %.0f%%, this tile %.0f ms", draft ? "draft frame" : "frame", fraction * 100,
                     ms);
        return {LensFrame::Working, fraction, draft, false};
    }
    KeptLens made{key, m_lensJob->take(), ++m_lensSerial};
    m_lensJob.reset();
    m_lensJobKey.clear();
    flxlog::line("loupe: the lens's %s made, last tile %.0f ms; %.0f ms of work over %.1f s; %s",
                 draft ? "draft frame" : "frame", ms, m_lensJobWork, double(m_lensJobClock.elapsed()) / 1000,
                 memoryLine(m_rhi.get()).c_str());
    if (draft) {
        // the frame itself is next: the same call again begins it
        m_lensDraft = std::move(made);
        return {LensFrame::Working, 0, false, true};
    }
    // the frame in use until now is the one to come back to
    m_lensBefore = std::move(m_lensNow);
    m_lensNow = std::move(made);
    m_lensDraft = {};
    return {LensFrame::Ready, 1};
} catch (const GpuError &) {
    resetDevice();
    throw;
} catch (...) {
    m_lensJob.reset();
    m_lensJobKey.clear();
    throw;
}
