#pragma once

#include "Dump.h"
#include "FrameGeometry.h"
#include "MaskRasterizer.h"
#include "Packs.h"
#include "Provenance.h"
#include "RawDecoder.h"
#include "Recipe.h"
#include "SetupBuilder.h"

#include <QColorSpace>
#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QString>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

class QRhi;
class FilmRenderer;
class TiledLensJob;
class GpuDecoder;
struct DepthMap;

// Where the app's data is: the film packs, Apple's colour per camera,
// Lensfun's lens database and RawSpeed's camera list.
struct AppData {
    QString packs, appleColour, lensfun, camerasXml, noiseProfiles;
};

// One decode: the file and every option that changes its pixels
// (DocumentModel.DecodeKey).
struct DecodeKey {
    QString path;
    std::string whiteBalance = "film";  // DecodeOptions': film, as-shot, daylight, tungsten, custom
    std::string reference = "D55";      // the film's reference illuminant
    double temperature = 5500, tint = 0;
    int maxDimension = 0;               // the long side; 0 keeps the full size
    bool nearSize = false;              // a print's: binned on the CPU (DecodeOptions::nearSize)
    bool operator==(const DecodeKey &) const = default;
};

// A print's histogram (PrintHistogram): how many of its pixels hold each
// value an 8-bit file would, red's 256 bins, then green's, then blue's; of
// the finished print, and of what the curves are given when there are any.
struct PrintHistogram {
    std::vector<uint32_t> after, before;
    // what the curves are given
    const std::vector<uint32_t> &input() const { return before.empty() ? after : before; }
};

// What the meters read, for the controls whose auto is on.
struct Metered {
    std::optional<double> exposureEV, brightness, grade;
};

enum class ExportFormat { Tiff16, Jpeg, Png };

// A GPU device for compute: Metal on a Mac; Direct3D 12 on Windows, else
// Direct3D 11, else Direct3D 11's software rasteriser. Nothing when there is
// none.
std::unique_ptr<QRhi> makeDevice();

// The colour space an output colour space's pixels are encoded in: the sRGB
// curve on each one's primaries, a pure 1.8 power on ProPhoto's
// (Renderer.cgColorSpace, Exporter.transferFunction).
QColorSpace outputColorSpace(const std::string &name);

// The preview's render loop and the export, off the main thread
// (RenderEngine.swift). Its own GPU device is made on the thread that first
// uses it, and every call after comes from that thread. Each stage is
// skipped when nothing it depends on has changed: the picture's upload, the
// auto exposure's reading and the print meters'.
class RenderEngine
{
public:
    explicit RenderEngine(AppData data);
    ~RenderEngine();

    struct Source {
        int id = 0;
        int width = 0, height = 0;
        QString camera;
        // as the file says: mm, seconds, ISO, f-number; 0 where it does not
        float focalLength = 0, shutter = 0, iso = 0, aperture = 0;
        // the camera lens's f-number range at that focal length; 0 where unknown
        float widestAperture = 0, smallestAperture = 0;
        // the full-size frame's long edge, which the preview is a reduced
        // copy of; 0 where the file does not say (a rendered picture)
        int fullLongEdge = 0;
    };
    // The picture `key` names, decoded at its size. Throws std::runtime_error.
    DecodedPicture decode(const DecodeKey &key);
    // The photograph's focal length in 35 mm terms, for judging the depth
    // model's distances (Document::makeDepthMap): the file's own, else its
    // focal length times the camera's crop factor as Lensfun has it (Canon
    // writes none); 0 where neither is known.
    double focal35Of(const DecodedPicture &picture) const;
    // Hold `picture`, decoded from `path`; every cached reading belonged to
    // the last one. Throws std::runtime_error.
    Source setPicture(DecodedPicture &&picture, const QString &path);

    struct Output {
        QImage image;                   // in sRGB, at 8 bits (rounded with dither, ScreenImage)
        // for the screen: the monitor's colour where it has a profile
        // (DisplayColour), still at 16 bits; the canvas rounds it once it has
        // scaled it (ScreenImage)
        QImage shown;
        Recipe resolved;                // the recipe as printed, every metered value in
        Metered metered;
        GeometryMap map;                // where the image's pixels come from in the frame
        PrintHistogram histogram;
        double milliseconds = 0;
        QString breakdown;              // where the time went
    };
    // `recipe` rendered for the picture `expected`, or nothing if that
    // picture has been replaced. `wholeFrame` shows the whole frame, turned
    // and levelled, for drawing the crop on, and `metering` is the shape the
    // meters read meanwhile. Throws std::runtime_error.
    std::optional<Output> render(const Recipe &recipe, int expected, bool wholeFrame = false,
                                 const std::optional<FrameGeometry> &metering = std::nullopt);

    // The recipe as it prints: each control whose auto is on carries the
    // meter's value in place of the stored one. The meters read only what
    // the print keeps of the frame: the recipe's crop, or `metering`'s.
    std::pair<Recipe, Metered> resolve(const Recipe &recipe,
                                       const std::optional<FrameGeometry> &metering = std::nullopt);

    // The picture at full size with `recipe`, metered on the preview as the
    // screen shows it, written to `path`, shrunk to `longEdge` when that is
    // smaller (0: the full size), its comment saying what `comment` asks
    // for (Settings, read on the main thread). Returns the size written.
    // `progress`, where given, hears how far it is, 0 to 1, and the stage
    // ("reading", "lens", "film", "finishing", "writing"), on this thread.
    // Throws std::runtime_error.
    using ExportProgress = std::function<void(double fraction, const char *stage)>;
    QSize exportTo(const Recipe &recipe, const DecodeKey &key, const QString &path, ExportFormat format,
                   int longEdge = 0, const ExportComment &comment = {}, bool forceTiles = false,
                   const ExportProgress &progress = {});

    // The loupe (DocumentModel's on the Mac): the picture at full size,
    // decoded as the export decodes it, held in memory while it is open; on
    // the GPU only the box under the loupe. An export of the same decode
    // prints from it rather than decoding the file again.
    void holdFullFrame(DecodedPicture &&picture, const DecodeKey &key);
    void releaseFullFrame();
    bool holdsFullFrame() const { return !m_full.floats.empty(); }
    // The print at 100% under the loupe: `width` x `height` pixels of the
    // full-size print centred at `centre` (fractions of the print), printed
    // as the export prints those pixels: the box held with margins enough
    // for every blur that reaches into it. A null image when no frame is
    // held. Throws std::runtime_error.
    // `window` and `print`, where given, are set to where in the print they
    // lie (at its edges they are not centred on `centre`) and to the print's
    // size, in its pixels.
    // With a lens, a part is printed from the frame through the lens where
    // that is kept for the recipe's lens (the settings as they are, or the
    // ones before them: see m_lensBefore); where it is not, `lensFramePending`
    // is set, the frame is made by advanceLoupeLens, and until then the lens
    // is drawn for the part: with `draftParts` as the preview draws it (an
    // eighth of the blur's work), from the draft frame once that is made;
    // without, as the export draws it, for the part alone, which is slow.
    // `lens`, where given, says which of these the part is.
    enum class PartLens {
        None,           // the recipe has no lens
        Frame,          // from the frame through the lens, as the export draws it
        DraftFrame,     // from the draft frame
        DraftPart,      // the lens run for this part, as the preview draws it
        Part            // the lens run for this part, as the export draws it
    };
    // The image is for the screen, at 16 bits as Output::shown is.
    QImage renderLoupe(const Recipe &recipe, QPointF centre, int width, int height, QRect *window = nullptr,
                       QSize *print = nullptr, bool *lensFramePending = nullptr, bool draftParts = false,
                       PartLens *lens = nullptr);
    // The frame held through the recipe's lens, whole, one tile further (a
    // tile takes some tenths of a second of the GPU): to call between other
    // work until it says Ready. Begun again when the lens's settings change.
    // Where the lens blurs, a draft of the frame is made first, as the
    // preview draws the lens: `draft` while that is the one being made,
    // `draftMade` once when it is whole (the loupe's parts then come from it
    // until the frame itself is Ready).
    // None: there is no lens, or no frame of the picture on screen is held.
    // Throws std::runtime_error.
    struct LensFrame {
        enum State { None, Working, Ready } state = None;
        double fraction = 0;        // the share made of the frame in the making, 0 to 1
        bool draft = false;
        bool draftMade = false;
    };
    LensFrame advanceLoupeLens(const Recipe &recipe);

    // for the log (DebugLog): the memory the app and the GPU hold
    void logMemory();

    // The backend's name, once there is a device.
    QString backendName() const;

private:
    void ensureDevice();
    void resetDevice();
    bool m_previewNeedsUpload = false;
    QSize exportOnce(const Recipe &recipe, const DecodeKey &key, const QString &path, ExportFormat format,
                     int longEdge, const ExportComment &comment, bool &tiled, const ExportProgress &progress);
    // the part of the frame an upright crop keeps, cut once per crop
    const Dump &meteredArea(const FrameGeometry &upright);
    // the print's shape into the setup
    static void shape(RenderSetup &setup, const GeometryMap &map, bool coverage);
    // Dodge & burn's map made again only when the masks change, and of those
    // only the ones whose geometry moved: dragging a mask's exposure or
    // contrast reweights coverages already drawn.
    void updateMasks(const std::vector<LocalMask> &masks);
    // `picture` is the picture's path: its name seeds the grain, and its depth
    // map is found by the whole path (DepthSwitch.h).
    BuiltSetup setupFor(const Recipe &resolved, int width, int height, const std::string &picture, bool finalQuality = true);
    // This picture's depth map, if it has one, and the last read.
    std::shared_ptr<const DepthMap> depthMapFor(const std::string &picture);
    // The scene's focus distance from that map, in metres, where it gives them and sets the blur; else 0.
    double sceneFocusMetres(const LensSimulation &l, const std::string &picture);

    AppData m_data;
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<GpuDecoder> m_decoder;
    std::unique_ptr<FilmRenderer> m_renderer;
    std::unique_ptr<PackLibrary> m_packs;
    std::unique_ptr<SetupBuilder> m_builder;

    Dump m_picture;                     // the preview's decode, RGBA float32, for the meters
    // A renderer of parts of a frame held at full size: the box it holds,
    // and the masks its map was drawn for.
    struct PartRenderer {
        std::unique_ptr<FilmRenderer> renderer;
        QRect box;
        std::optional<std::vector<LocalMask>> masks;
    };
    // `window` of the whole print of `full` at full size, printed as part of
    // it (RenderSetup::Part): with margins that add up every kernel's radius
    // that reaches into it, the box at most `most` pixels a side. Its screen
    // image (half float, 8 bytes a pixel, where the part's renderer was made
    // for one), its linear print, each where asked for, `window` alone.
    void printPart(PartRenderer &part, const Dump &full, const std::string &picture, const Recipe &resolved,
                   const QRect &window, int most, std::vector<uint8_t> *display, std::vector<float> *linear,
                   const RenderSetup *film = nullptr, bool draftLens = false);
    // the loupe's: the frame at full size, and its renderer
    Dump m_full;
    std::string m_fullFileName;
    std::string m_fullPath;                 // that picture's path, for its depth map
    std::optional<DecodeKey> m_fullKey;     // the decode m_full is
    RawMosaic m_fullMosaic;                 // what its file says, its data released
    PartRenderer m_loupe;
    // The loupe's frames through the lens, whole, in host memory (16 bytes a
    // pixel: 384 MB for 24 MP), from which each loupe part prints only the
    // film and paper around it, not the lens's whole reach. Made a tile at a
    // time (advanceLoupeLens), `m_lensJob` what is made of one so far.
    //   m_lensNow: for the lens's settings as they are, once made.
    //   m_lensBefore: the one made for the settings before those. Going back
    //     to them (Ctrl+Z) and forth again (Ctrl+Y) changes the two over
    //     instead of making either again.
    //   m_lensDraft: the settings' frame as the preview draws the lens, made
    //     first as it takes far less of the GPU; let go once the frame itself
    //     is made.
    // `key` is the lens the frame was made through (lensKey, as the export
    // draws it; empty: no frame), `serial` tells the frames apart.
    struct KeptLens {
        std::string key;
        Dump frame;
        uint64_t serial = 0;
    };
    KeptLens m_lensNow, m_lensBefore, m_lensDraft;
    uint64_t m_lensSerial = 0;
    // The frame kept for this lens, if one is: m_lensNow, which the one from
    // before becomes where it is that one's.
    const KeptLens *keptLens(const std::string &key);
    std::string m_lensJobKey;
    bool m_lensJobDraft = false;
    std::unique_ptr<TiledLensJob> m_lensJob;
    QElapsedTimer m_lensJobClock;       // for the log: since the job began, and its work
    double m_lensJobWork = 0;
    QString m_picturePath;              // the preview's picture
    // the frame held at full size is the preview's picture's
    bool loupeFrameIsShown() const;
    std::optional<uint64_t> m_loupeFrom;    // which frame m_loupe's box holds: a KeptLens's serial, 0 for m_full
    // for the log: the last part's box, and whether its pixels were uploaded
    QRect m_partBox;
    bool m_partUploaded = false;
    double m_focal35 = 0;
    // How Original renders the picture (AppleRendering), which Lens only
    // follows: Apple's exposure for it, the decode's, whether it is a DNG and
    // whether it is a raw file at all (a TIFF or JPEG keeps its own tones).
    struct OriginalLook {
        float baselineExposure = 0, decodedExposure = 0;
        bool dng = false, raw = true;
    } m_originalLook, m_fullOriginalLook;   // the preview's picture's, the loupe's full frame's
    static OriginalLook originalLookOf(const DecodedPicture &picture)
    {
        return {picture.baselineExposure, picture.decodedExposure, picture.dng, picture.mosaic.width > 0};
    }
    double m_shutter = 0, m_iso = 0, m_fNumber = 0, m_widest = 0, m_sensorDiagonal = 0, m_fullLongEdge = 0, m_fullShortEdge = 0; // the picture's exposure, 0 where unknown               // the picture's focal length in 35 mm terms, 0 if unknown
    int m_sourceID = 0;

    struct MeteredArea {
        FrameGeometry geometry;
        Dump pixels;
    };
    std::optional<MeteredArea> m_meteredArea;
    // The simple Highlight boost's reading of the metered area, per crop.
    std::optional<std::pair<FrameGeometry, std::optional<LensSceneLight>>> m_lensLight;
    std::optional<std::vector<LocalMask>> m_lastMasks;
    struct Coverage {
        maskraster::Geometry geometry;
        std::vector<float> alpha;
    };
    std::map<std::string, Coverage> m_coverages;
    struct ExposureReading {
        std::string stock;
        FrameGeometry geometry;
        float ev = 0;
    };
    std::optional<ExposureReading> m_exposureReading;
    // Everything the print meters' reading depends on: it is taken again only
    // when one of these moves, not on every tone or colour slider tick.
    struct PrintReadingKey {
        std::string film, paper;
        std::optional<std::string> lensFilter;
        std::optional<bool> scanFilm;
        double intensification = 0, exposureEV = 0, filterY = 0, filterM = 0, gamma = 0;
        FrameGeometry geometry;
        bool operator==(const PrintReadingKey &) const = default;
    };
    std::optional<std::pair<PrintReadingKey, std::optional<SetupBuilder::PrintReading>>> m_printReading;
    // The film and paper's contrast against Portra 400 on Endura, for a
    // Highlight boost that follows the print; read again when one of these moves.
    struct PrintContrastKey {
        std::string film, paper;
        std::optional<std::string> lensFilter;
        std::optional<bool> scanFilm;
        double intensification = 0;
        std::optional<double> processingTemperature;
        double exposureEV = 0, filterY = 0, filterM = 0, gamma = 0, grade = 0, medianEV = 0;
        bool operator==(const PrintContrastKey &) const = default;
    };
    std::optional<std::pair<PrintContrastKey, double>> m_printContrast;
    void readPrintContrast(Recipe &resolved);
};
