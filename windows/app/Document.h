#pragma once

#include "Packs.h"
#include "Presets.h"
#include "EditHistory.h"
#include "FolderBrowser.h"
#include "PrintGate.h"
#include "ImageLibrary.h"
#include "Recipe.h"
#include "RenderEngine.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QImage>
#include <QColor>
#include <QPointF>
#include <QSize>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QProcess>
#include <QTimer>

#include <QRegularExpression>
#include <QString>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

// A new mask's name: its kind and the next number after the highest that
// kind has in the list ("Brush 3" after "Brush 1" and "Brush 2", whatever
// was deleted in between), so that no two masks share a name.
template <class Items>
std::string numberedName(const QString &kind, const Items &items)
{
    const QRegularExpression pattern(QStringLiteral("^%1 (\\d+)$").arg(QRegularExpression::escape(kind)));
    int highest = 0;
    for (const auto &item : items) {
        const QRegularExpressionMatch match = pattern.match(QString::fromStdString(item.name));
        if (match.hasMatch())
            highest = std::max(highest, match.captured(1).toInt());
    }
    return QStringLiteral("%1 %2").arg(kind).arg(highest + 1).toStdString();
}

// The open image, its edits, and the loop that keeps the canvas in step with
// the controls (DocumentModel.swift).
//
// Rendering runs on RenderEngine, on a thread of its own, so a slider drag
// never waits for the GPU: this side records the new value and shows each
// frame as it arrives. Edits render a preview sized for the screen; export
// decodes again at full size.
//
// Opening another image:
// - The image on screen keeps everything until the new one has decoded, so
//   a file that fails to open changes nothing.
// - Each image's edits are remembered for the session, and its own settings
//   and flag between sessions, in the library (ImageLibrary).
// - An image opened for the first time keeps the look (film, paper, film
//   character, output) while everything dialled for one frame starts fresh.
//
// The sidebar lists the folder of the image opened (FolderBrowser); the
// pictures either side of the one on screen are decoded ahead, so stepping
// to one shows it at once.
class Document : public QObject
{
    Q_OBJECT
public:
    Document(const AppData &data, ImageLibrary &library, QObject *parent = nullptr);
    ~Document() override;

    const Recipe &recipe() const { return m_edits.recipe; }
    void setRecipe(const Recipe &recipe);
    // Picks the lens again for a recipe whose lens follows the film
    // (LensSimulation::followFilm): run on every edit, and on a film shown
    // while hovering it, so the film and its lens change in one step. Undo,
    // paste and opening an image keep the lens they bring.
    void setLensFollower(std::function<void(Recipe &)> follow) { m_lensFollower = std::move(follow); }
    WhiteBalance whiteBalance() const { return m_edits.whiteBalance; }
    void setWhiteBalance(WhiteBalance wb);
    double customTemperature() const { return m_edits.customTemperature; }
    double customTint() const { return m_edits.customTint; }
    void setCustomTemperature(double kelvin);
    void setCustomTint(double tint);

    // the print in sRGB, and as the screen is given it (DisplayColour)
    const QImage &displayImage() const { return m_display; }
    const QImage &shownImage() const { return m_shown; }
    // the monitor's colour has changed: the print and the loupe made again for it
    void screenChanged();
    // the print's histogram as it is on screen, and before its curves
    const PrintHistogram &histogram() const { return m_histogram; }
    QString status() const { return m_status; }
    // the picture on screen, as the photograph's settings say it (the status
    // between other notes): camera, focal length, shutter speed, ISO
    QString statusLine() const;
    QString errorMessage() const { return m_error; }
    void clearError();
    QString filePath() const { return m_file; }
    bool isRendering() const { return m_renderInFlight; }
    bool isDecoding() const { return m_isDecoding; }
    // A decode or an open that has taken long enough to show, 0.3 s: what the
    // toolbar, the status line and the white balance's note wait for, so that
    // stepping through pictures decoded ahead, a few ms each, does not flash
    // them. Export and Copy Settings still refuse for as long as one is under
    // way (canExport, canCopySettings).
    bool isBusy() const { return m_isBusy; }
    // A render under way for 0.3 s or more, for the status line.
    bool isRenderingSlowly() const { return m_renderInFlight && m_renderSlow; }
    bool isExporting() const { return m_isExporting; }
    // how far the export is, 0 to 1; -1 when none is under way
    double exportFraction() const { return m_exportFraction; }
    double lastRenderMilliseconds() const { return m_lastMilliseconds; }
    QString lastRenderBreakdown() const { return m_lastBreakdown; }
    const Metered &metered() const { return m_metered; }
    // The recipe as last rendered, the meters' choices in: what the curve
    // plot draws.
    const std::optional<Recipe> &resolvedRecipe() const { return m_resolved; }

    // The preview's long side, one of previewSizes; kept between launches.
    int previewSize() const { return m_previewSize; }
    // `keep`: kept between launches, as the inspector's choice is
    void setPreviewSize(int pixels, bool keep = true);
    // Settings turned the depth map's experiment on or off (DepthSwitch.h):
    // the picture rendered again, with its map or without.
    void depthExperimentSwitched();
    static const std::vector<int> &previewSizes();

    bool hasImage() const { return m_loaded.has_value(); }
    // the frame's width over its height (upright, uncropped: where masks keep their points); 1.5 without a picture
    double frameAspect() const { return m_loaded && m_loaded->height > 0 ? double(m_loaded->width) / m_loaded->height : 1.5; }
    // the f-number the picture on screen was taken at, as its file says; 0 where it does not
    double photoAperture() const { return m_loaded ? m_loaded->aperture : 0; }
    // The camera lens's f-number range at the focal length used; 0 where unknown.
    double photoWidestAperture() const { return m_loaded ? m_loaded->widestAperture : 0; }
    double photoSmallestAperture() const { return m_loaded ? m_loaded->smallestAperture : 0; }
    // Export renders the image on screen with the values on screen, so it
    // waits until nothing is still being decoded.
    bool canExport() const { return m_loaded && m_pending.isEmpty() && !m_isDecoding && !m_isExporting; }
    bool canCopySettings() const { return !m_file.isEmpty() && m_pending.isEmpty(); }
    bool canPasteSettings() const { return m_copied.has_value() && canCopySettings(); }
    QString copiedSource() const { return m_copied ? m_copied->second : QString(); }

    PackLibrary &packs() { return *m_packs; }
    // the app's data folders, for a renderer of another window's own (the lens browser's grid)
    const AppData &appData() const { return m_data; }
    const ProfilePack *filmPack();
    const ProfilePack *paperPack();
    double defaultGrade();

    void open(const QString &path);
    // The film picker's choice, the paper following as Settings say
    // (Recipe.pickingFilm, PaperRule).
    void selectFilm(const std::string &stock);
    // The paper picker's: the paper is then the one last used with this kind
    // of film (PaperMemory).
    void selectPaper(const std::string &stock);
    // The Film and Paper menus' hover preview: the picture rendered with this
    // film or paper in place of the current one, without making it an edit,
    // until endStockPreview. An empty stock ends it too.
    void previewFilm(const std::string &stock);
    void previewPaper(const std::string &stock);
    void endStockPreview();
    // The same for any other menu (the lens profiles): the picture rendered
    // with `change` applied to a copy of the edits, until endStockPreview.
    void previewEdit(std::function<void(Recipe &)> change);
    // The mask view while a Bloom (1) or Glow (2) slider is dragged with Alt:
    // its selection shown alone, spread by its Size or not; 0 the print.
    void setEffectMask(int effect, bool spread);

    void copySettings();
    void pasteSettings();

    const std::vector<Preset> &presets() const { return m_presets; }
    void reloadPresets();
    // `keepsCrop`: the preset keeps this picture's crop too, standing the
    // other way on a picture that does with `cropFollowsOrientation`.
    void savePreset(const QString &name, bool keepsAperture = false, bool keepsCrop = false,
                    bool cropFollowsOrientation = true);
    void applyPreset(const Preset &preset);
    void deletePreset(const QString &name);
    QString presetsFolder();

    // What the decode is balanced for, so the setting is never a guess.
    QString whiteBalanceSummary();
    double filmReferenceTemperature();
    // The stock read off a light table rather than printed.
    bool isTransparency();
    bool printsOnPaper();
    bool printsInSilver();

    // Print the picture on screen at full size and write it to `path`, its
    // long edge shrunk to `longEdge` when that is smaller (0: the full size;
    // ExportSize).
    void exportTo(const QString &path, ExportFormat format, int longEdge = 0);

    // MARK: crop, turn and level
    // While on, the canvas shows the whole frame, turned and levelled, with
    // the crop drawn on it. The meters hold the reading they had until it is
    // done, so the print does not change under the crop while it is drawn.
    bool isCropping() const { return m_isCropping; }
    void setCropping(bool on);
    // the level tool: the next line drawn on the frame levels it
    bool isLevelling() const { return m_isLevelling; }
    void setLevelling(bool on);
    // keeping the crop, or going back to the one from before
    void endCropping(bool keep);
    // the frame as it stands turned, in the preview's pixels: what the crop's
    // proportions are worked out on
    std::optional<PointD> turnedFrame() const;
    void editGeometry(const std::function<void(FrameGeometry &, PointD)> &change);
    void turn(bool clockwise);
    void flip(bool horizontal);
    void setCropAspect(CropAspect aspect);
    void swapCropOrientation();
    void setCustomAspect(double width, double height);
    void setStraighten(double degrees);
    // levelled along a line from `a` to `b` on the frame as it shows while
    // cropping, normalised: the line comes out level, or upright if nearer it
    void level(PointD a, PointD b);
    void resetGeometry();
    // where the image on screen comes from in the frame
    const std::optional<GeometryMap> &displayMap() const { return m_displayMap; }

    // MARK: graduated exposure, dodge & burn
    // The mask or gradient whose handles show on the canvas: identifiers are
    // unique across both. A viewing state, never in the recipe.
    const std::string &selected() const { return m_selected; }
    // The masks' and gradients' lines hidden, to judge the print without them;
    // they go on acting. Hiding puts editing down; choosing a mask or gradient
    // to edit, or adding one, takes it up again, lines and all. A viewing
    // preference, kept between sessions.
    bool maskLinesHidden() const { return m_maskLinesHidden; }
    void setMaskLinesHidden(bool hidden);
    // The print at its real size on the screen (Canvas): the negative's
    // frame at 1:1, as a contact print is, so the plate's grain and
    // sharpness show as on the print in the hand. A viewing preference.
    bool printSizeView() const { return m_printSizeView; }
    void setPrintSizeView(bool on);
    // millimetres of the negative per pixel of the turned frame in the
    // preview; none without a picture
    std::optional<double> printMillimetresPerPixel();
    // The focus map over the picture (Canvas): what the lens keeps sharp and
    // how far the rest lies out of focus. A way of looking, not kept.
    bool focusMapShown() const { return m_focusMapShown; }
    void setFocusMapShown(bool shown);
    // The selected focus mask's area tinted on the canvas (Canvas::tintFocusMask):
    // while a mouse button is held on one of its sliders or on its lines and
    // points (or its menu is open), and for a moment after a change made
    // otherwise (the keys, a reset). Gone as the button is let go. Not kept.
    bool focusMaskTinted() const { return m_tintShown && (m_tintHeld || m_tintPulse.isActive() || rangePicking()); }
    // Off: never tinted (the Lens panel's Tint masks while editing). A viewing
    // preference, kept between sessions, for all focus masks.
    bool focusMaskTintShown() const { return m_tintShown; }
    void setFocusMaskTintShown(bool shown);
    // The colour of a deblurring mask's tint: 0 automatic (white, black over a
    // mostly light area), 1 white, 2 black, 3 a colour of one's own. Kept
    // between sessions.
    int deblurTint() const { return m_deblurTint; }
    QColor deblurTintColour() const { return m_deblurTintColour; }
    void setDeblurTint(int mode, const QColor &colour);
    void holdFocusMaskTint(bool on);
    void pulseFocusMaskTint();
    // MARK: the depth map
    // The picture on screen's depth map (DepthSwitch.h): made by flx-depth
    // with the depth model the first time its lens is given Sharp area from
    // the focus shape and the depth map, from the picture's original at its
    // full size (depthMapLongEdge 0), and kept in the app's data folder. A map
    // of 2560 pixels, enlarged to the picture, drew slanted edges in the blur
    // as stair steps. One is made at a time; the print follows the focus shape
    // alone until it is there.
    static constexpr int depthMapLongEdge = 0;
    bool depthMapBeingMade() const { return !m_depthMaking.isEmpty() && m_depthMaking == m_file; }
    // why the picture on screen's could not be made; empty when it could, or was not tried
    QString depthMapError() const { return !m_file.isEmpty() && m_depthFailed == m_file ? m_depthError : QString(); }
    // Make it, again where there is one.
    void makeDepthMap();
    void setSelected(const std::string &id);
    void addGradient(bool oval = false);
    void addMask(MaskShape shape);
    void removeGradient(const std::string &id);
    void removeMask(const std::string &id);
    // A focus mask (LensSimulation::masks): an area with its own share of the
    // lens's blur, drawn and dragged on the picture as a darkroom mask is.
    void addFocusMask(MaskShape shape);
    // selects the focus mask and has the Lens panel scroll to its row
    void revealFocusMask(const std::string &id)
    {
        setSelected(id);
        emit focusMaskRevealed(id);
    }
    void removeFocusMask(const std::string &id);
    // A copy of the focus mask right below it in the list, selected, with
    // the next number of its kind; `invert`: with Invert the other way, so
    // the copy acts where the mask does not.
    void duplicateFocusMask(const std::string &id, bool invert);
    // MARK: brush masks and the object model (DocumentObjects.cpp)
    // A focus mask painted with a brush (FocusMask shape 3). While brushing
    // is on and a brush mask is selected, a drag on the picture paints a
    // stroke into it (Canvas) instead of moving anything. The brush's size
    // (a fraction of the frame's short side) and Find object are the tool's,
    // kept between sessions, not the mask's.
    void addBrushMask();
    // A mask of the whole frame kept to a range alone (shape 4): every part
    // of the picture with the picked colours (Lightroom's colour range mask).
    // Starts with Range Colour on and picking on; `lightness`: with Range
    // Lightness on instead, the lighter half of the picture (L* 50 to 100).
    void addRangeMask(bool lightness = false);
    bool brushing() const;
    void setBrushing(bool on);
    double brushSize() const { return m_brushSize; }
    void setBrushSize(double size);
    bool brushFindsObject() const { return m_brushFinds; }
    void setBrushFindsObject(bool on);
    // Auto Mask: a stroke stays on the colour under the brush's middle and
    // stops at edges (worked out here, from the picture, without a model).
    // It and Find object exclude each other.
    bool brushAutoMask() const { return m_brushAutoMask; }
    void setBrushAutoMask(bool on);
    // One stroke more in the brush mask `id`, as one step to undo. A Find
    // object stroke has the object model (flx-depth --find-objects, SAM 2.1)
    // find the thing it was drawn over; until it answers the stroke covers
    // nothing, and objectBeingFound() says so.
    void addBrushStroke(const std::string &id, FocusBrushStroke stroke);
    bool objectBeingFound() const { return !m_objectJobs.empty(); }
    // why the last object could not be found; empty when it was
    QString objectError() const { return m_objectError; }
    // whether the object model and its program are there
    static bool objectsCanBeFound();
    // A focus mask's range (FocusMask::rangeColour, rangeLuminance): while
    // picking is on for the selected mask, a click on the picture takes the
    // colour there as the range's (Shift adds it to those picked, up to
    // five) instead of moving anything. `fx`, `fy`: fractions of the frame,
    // upright and uncropped. The range's area is worked out here from the
    // picture (considerObjects), as Auto Mask's is.
    bool rangePicking() const;
    void setRangePicking(bool on);
    // `shown`: the print's colour on screen there (0xRRGGBB), for the swatch
    void pickRangeColour(double fx, double fy, bool add, int shown = -1);
    // takes the selected mask's picked colour `index` out (-1: all of them), as a step to undo
    // Picking a focus mask's blur (FocusMask::fromPoint): while on for the
    // selected mask, a click on the picture sets the point whose blur the
    // mask's Adaptive blur / deblur takes, turns Adaptive on and ends picking.
    // `point` 2 picks a two-point mask's second point (FocusMask::twoPoints).
    bool blurPicking() const;
    int blurPickingPoint() const { return m_blurPickingPoint; }
    void setBlurPicking(bool on, int point = 1);
    void pickBlurPoint(double fx, double fy);
    void removeRangeColour(int index);
    // points given as fractions of the print on screen, in the frame's own
    // normalised coordinates, as masks and gradients keep them: a new one
    // starts on what the crop keeps, the way up the print stands
    std::vector<PointD> framePoints(const std::vector<PointD> &points) const;

    void resetExposure();
    void resetTone();
    void resetColour();
    void resetFilmCharacter();
    // Every setting of the picture on screen as a picture with no settings of
    // its own opens with the default film and paper: film, paper, every
    // slider, lens, white balance, crop, masks and gradients. One step to undo.
    void resetAll();
    // Settings' default output colour space was changed: the picture on
    // screen takes it, unless its space was picked by hand (no undo step).
    void defaultOutputSpaceChanged();
    // One inspector section set back (a click on its count of changed
    // settings): `look` is the picture's settings with that section's as a
    // new picture opens (resetPanel). One step to undo, called `name`.
    void resetSection(const std::string &name, const Look &look);
    // Film & Paper set back: the default film (Settings, Film & Paper) as
    // choosing it does, then its format, camera sharpness, processing, print
    // on paper and paper as a new picture opens on it. One step to undo.
    void resetFilmAndPaper();

    // Undo and redo for the image on screen (EditHistory): one step per
    // gesture, each image with its own history for the session.
    EditHistory<Look> &history() { return *m_history; }

    // Original (\): the picture before film and paper, as Apple renders the
    // RAW by default (AppleRendering), as the Mac app's Original shows it: in
    // the print's place, turned, levelled and cropped as the print is. Decoded
    // the first time it is asked for, with the camera's white balance, for the
    // picture on screen alone, and placed again when the print's shape
    // changes; nothing at all until then.
    bool showOriginal() const { return m_showOriginal; }
    void setShowOriginal(bool on);
    // The original in the print's place as the screen is given it; null while
    // it is on its way (the print shows meanwhile).
    const QImage &originalShown() const { return m_originalShown; }
    const QImage &original() const { return m_original; }

    // The loupe (Ctrl+L): a round magnifier dragged over the print, at a
    // loupe's magnification of the fitted print (Loupe.h) or at 100%. While it
    // is open the picture is held at full size, decoded as the export
    // decodes it, and only the part under the loupe is printed from it.
    bool loupeOn() const { return m_loupeOn; }
    void setLoupeOn(bool on);
    // the loupe's centre, in fractions of the print as it shows
    QPointF loupeCentre() const { return m_loupeCentre; }
    void moveLoupe(QPointF centre);
    // the part printed for the loupe, in pixels of the full-size print; an
    // empty size prints none (the preview's print is enough at that zoom)
    void setLoupeSize(QSize pixels);
    const QImage &loupeImage() const { return m_loupeImage; }
    // where the loupe's image lies in the full-size print, and that print's
    // size, both in its pixels: the image stays where it belongs on the
    // print while the loupe moves on before the next one is printed
    QRect loupeWindow() const { return m_loupeWindow; }
    QSize loupePrintSize() const { return m_loupePrintSize; }
    // the largest side of a part the loupe prints at full size: 1024 at
    // first, halved for the picture each time a part does not fit the GPU
    int loupeMostPrinted() const { return m_loupeMostPrinted; }
    // While the loupe is dragged a slow part (over 40 ms: a lens, wide
    // glows) waits until the drag pauses for 0.4 s or ends; the preview's
    // print moves with the loupe meanwhile.
    void setLoupeDragging(bool dragging);
    // the loupe's magnification of the negative, 0 for 100% (Loupe.h); kept
    // between launches
    double loupeMagnification() const { return m_loupeMagnification; }
    void setLoupeMagnification(double magnification);
    // pixels of the full-size print per pixel of the preview's
    double previewToFull() const;
    bool holdsFullFrame() const { return m_heldLongEdge > 0; }
    bool loupeLoading() const { return m_loupeLoading; }
    // With a lens: the share made of the picture's frame through it, 0 to 1,
    // while it is being made for the loupe; under 0 otherwise.
    double loupeLensProgress() const
    {
        return m_lensFramePending && !m_lensFrameFailed ? std::max(m_lensFraction, 0.0) : -1;
    }
    // That frame is made twice: first a draft, the lens drawn as the preview
    // draws it, which takes far less time. Whether the draft is the one in
    // the making.
    bool loupeLensDrafting() const { return m_lensDrafting; }
    // for the log: the memory the app and the GPU hold now, as the engine sees it
    void logMemory();
    // reading the picture or printing the loupe's part: for the tests
    bool loupeBusy() const
    {
        return m_loupeLoading || m_loupeInFlight || m_loupeAgain || (m_lensFramePending && !m_lensFrameFailed);
    }

    // MARK: the folder, flags and batches
    FolderBrowser &browser() { return m_browser; }
    const AppData &data() const { return m_data; }
    ImageLibrary &library() { return m_library; }
    // A folder's pictures in the sidebar, and the first of them on screen,
    // unless the picture on screen is one of them.
    void openFolder(const QString &folder);
    // Flag the selection, or the picture on screen when nothing is selected:
    // P, X and U in the sidebar.
    void flagSelection(std::optional<ImageLibrary::Flag> flag);
    // those pictures alone, the selection as it is (a row's button)
    void flagPaths(const std::vector<QString> &paths, std::optional<ImageLibrary::Flag> flag);
    // Step to the picture `offset` places along the sidebar.
    void showNeighbour(int offset);
    // The copied settings onto every picture selected but the rejects, as
    // Paste Settings puts them on the one on screen: each keeps its own masks,
    // gradients and crop, and has the paste as a step of its own history.
    void pasteSettingsToSelected();
    // Duplicate `paths`, or the picture on screen (Duplicates.h): for each, a
    // new entry of the same file right after it and its other duplicates, the
    // next number naming it, with its settings and flag as they are now. The
    // picture on screen's duplicate opens.
    void duplicate(std::vector<QString> paths = {});
    // Delete duplicates, never a file: their settings, flags and histories go,
    // kept in the library as deleted so no sidecar brings them back. A
    // duplicate on screen gives way to its file.
    void deleteDuplicates(const std::vector<QString> &paths);
    // Every picture selected but the rejects printed at full size into
    // `folder`, one after another, each with its own settings, or, never
    // opened, the look on screen with its autos as opening it would give it,
    // each written at Export's size (`longEdge`, 0 the full size).
    void exportSelected(const QString &folder, ExportFormat format, int longEdge = 0);
    void cancelBatch();
    bool isBatchExporting() const { return m_browser.batch().has_value(); }
    // The edits on screen into the library, and the library onto the disk.
    void prepareToQuit();
    // For the tests: the pictures decoded ahead, and the undo histories kept.
    std::set<QString> prefetchedPictures() const;
    // whether a decode ahead would wait for the frames to pause now: for the self-test
    bool holdsDecodesAhead() const { return framesComing(); }
    int historiesHeld() const { return int(m_historyByImage.size()); }
    // Only the last 30 pictures visited keep their undo history, so a session
    // through hundreds of pictures does not hold hundreds of histories.
    static constexpr int historiesKept = 30;

signals:
    // Anything the controls, the toolbar or the status show.
    void changed();
    // A new frame for the canvas.
    void imageChanged();
    // A new picture under the loupe, or the loupe opened, moved or put away.
    void loupeChanged();
    // focusMaskTinted() changed: only the canvas redraws
    void tintChanged();
    // the focus mask `id` is to be shown in the Lens panel (revealFocusMask)
    void focusMaskRevealed(const std::string &id);

private:
    struct Loaded {
        DecodeKey key;
        int sourceID = 0;
        int width = 0, height = 0;
        QString camera;
        float focalLength = 0, shutter = 0, iso = 0, aperture = 0;  // mm, seconds, ISO, f-number; 0 where the file has none
        float widestAperture = 0, smallestAperture = 0;              // the camera lens's range there; 0 where unknown
        int fullLongEdge = 0;                                        // the full-size frame's, 0 where unknown
    };

    Look edits(const QString &path);
    DecodeKey decodeKey(const QString &path);
    void syncSource();
    void finishDecode(std::shared_ptr<const DecodedPicture> picture, const QString &error, const DecodeKey &key,
                      int generation);
    void adopt(const RenderEngine::Source &source, const DecodeKey &key);
    // `geometry`: the shape to take instead of the picture's own (a preset's crop)
    void put(const Look &look, const std::optional<FrameGeometry> &geometry = std::nullopt);
    // a whole set of edits at once, decoded and rendered again as need be
    void restore(const Look &look);
    // the edits are about to change: the history's step opens on them as they are
    void edited() { m_history->note([this] { return m_edits; }); }
    void scheduleRender();
    // the lens asks for a depth map the picture on screen does not have yet: make it
    void considerDepthMap();
    // Find object strokes without what they cover yet: filled from what was
    // found before, else asked of the object model, one at a time.
    void considerObjects();
    void pumpObjects();
    void readObjectFrame(const QString &picture);
    void finderSaid(const QString &line);
    void objectFailed(const QString &why);
    void runDepthModel(const QString &picture, const QString &frame, double focal35, const QString &error);
    void finishDepthMap(const QString &picture, const QString &frame, const QString &map, const QString &said,
                        double focal35, const QString &error);
    // the picture held at full size for the loupe as the image on screen
    // decodes, read again when it decodes otherwise
    void syncLoupe();
    void requestLoupe();
    void advanceLensFrame();
    void refineLoupe();
    void closeLoupe();
    void finishRender(std::optional<RenderEngine::Output> output, const QString &error, int sourceID);
    // MARK: the folder
    void showFolder(const QString &path);
    void list(const QString &folder);
    // A picture's own settings, if it has any: none for one that would open
    // with the look on screen.
    std::optional<Look> ownEdits(const QString &path);
    // The edits on screen go into the library once they have settled, if they
    // are its own: changed since it opened, or already kept.
    void scheduleRecord();
    void recordCurrent();
    // The print on screen, shrunk, as the sidebar's picture of a picture with
    // settings of its own.
    void keepPrint(const QString &path);
    // Decode the pictures either side of the one on screen at the preview's
    // size, on an engine of their own, once it has had its first frame; keep
    // no other decodes.
    void prefetchNeighbours();
    void prefetchNext(std::vector<DecodeKey> keys, int generation);
    void decodeNow(const DecodeKey &key, int generation, int settle);
    void updateBusy();
    void finishBatch(const QStringList &failures, int total, bool cancelled, const QString &folder);
    // Runs `work` on the engine's thread.
    template<typename F>
    void onEngine(F &&work);

    AppData m_data;
    std::unique_ptr<PackLibrary> m_packs;      // this thread's
    std::unique_ptr<RenderEngine> m_engine;    // used on m_thread alone
    QThread m_thread;
    QObject *m_engineContext = nullptr;        // lives on m_thread

    Look m_edits;
    QImage m_display, m_shown;
    PrintHistogram m_histogram;
    QString m_status = QStringLiteral("Open a RAW file to begin");
    QString m_error;
    QString m_file;                            // the image on screen
    QString m_pending;                         // opened, not yet decoded
    std::optional<Loaded> m_loaded;
    std::optional<DecodeKey> m_requested;      // the decode in flight
    // Every white balance change decodes again, and a drag asks once a tick:
    // the decode asked for last wins, not the one that finished last.
    std::atomic<int> m_generation{0};
    bool m_isDecoding = false;
    bool m_isExporting = false;
    double m_exportFraction = -1;
    bool m_renderInFlight = false;
    bool m_renderAgain = false;
    // the recipe shown while hovering over a film or paper (previewFilm)
    std::optional<Recipe> m_hoverRecipe;
    std::pair<bool, std::string> m_hoverStock;  // film (true) or paper, waiting for m_hoverTimer
    std::function<void(Recipe &)> m_lensFollower;
    std::function<void(Recipe &)> m_hoverEdit;  // previewEdit's, waiting for m_hoverTimer
    void showHoveredStock();
    int m_effectMask = 0;
    bool m_effectMaskSpread = false;
    // what the screen and the loupe render: the edits, or a hovered stock,
    // with the mask view
    Recipe shownRecipe() const
    {
        Recipe r = m_hoverRecipe ? *m_hoverRecipe : m_edits.recipe;
        r.effectMask = m_effectMask;
        r.effectMaskSpread = m_effectMaskSpread;
        return r;
    }
    // since the last frame of an edit to the picture on screen: with
    // m_renderInFlight, whether its frames are coming, as they do while a
    // slider moves. A picture's first frame is not an edit's: the picture
    // after it is decoded as soon as it has been drawn, so that stepping on a
    // second later finds it ready (m_firstFrameDue).
    QElapsedTimer m_sinceFrame;
    bool m_firstFrameDue = false;               // from a picture's arrival to its first frame
    bool framesComing() const
    {
        return m_renderInFlight || m_firstFrameDue || (m_sinceFrame.isValid() && m_sinceFrame.elapsed() < 500);
    }
    // The neighbour being decoded ahead, and the request of a step to it that
    // waits for that decode rather than starting another of the same picture
    // beside it, which slowed both.
    std::optional<DecodeKey> m_decodingAhead;
    std::shared_ptr<PrintGate> m_printGate;
    void updatePrintGate();
    int m_awaitingAhead = 0;
    bool m_applyingEdits = false;
    double m_lastMilliseconds = 0;
    QString m_lastBreakdown;
    Metered m_metered;
    std::optional<Recipe> m_resolved;
    std::map<QString, Look> m_editsByImage;
    std::unique_ptr<EditHistory<Look>> m_history;
    // every other image's undo history; the one on screen's is m_history's
    std::map<QString, EditHistory<Look>::Stacks> m_historyByImage;
    std::optional<EditHistory<Look>::Mark> m_historyBeforeCropping;
    bool m_loupeOn = false, m_loupeLoading = false, m_loupeInFlight = false, m_loupeAgain = false;
    QPointF m_loupeCentre{0.5, 0.5};
    QSize m_loupeSize;
    QImage m_loupeImage;
    QRect m_loupeWindow;
    QSize m_loupePrintSize;
    int m_loupeMostPrinted = 1024;
    double m_loupeMilliseconds = 0;             // the last part's print
    QTimer m_loupeIdle;                         // a slow part waits for the drag to pause
    bool m_loupeDragging = false;
    double m_loupeMagnification = 8;
    int m_heldLongEdge = 0, m_heldShortEdge = 0;    // the frame held at full size for the loupe, 0 none
    std::optional<DecodeKey> m_fullFrameKey;    // what the picture held at full size, or on its way, decodes with
    // the lens's frame for the loupe (advanceLensFrame): asked for by the last
    // part, a tile of it being made, given up after an error
    bool m_lensFramePending = false, m_lensStepInFlight = false, m_lensFrameFailed = false;
    bool m_lensFrameJustMade = false;           // the next part is the first from it
    double m_lensFraction = -1;
    bool m_lensDrafting = false;                // the frame in the making is the draft
    // Until that frame is made, a part is drawn with the lens as the preview
    // draws it (a draft: an eighth of the blur's work), and once the loupe
    // has rested a moment, the place under it as the export draws it.
    bool m_loupeDrafted = false;                // the part shown is a draft
    bool m_loupeRefining = false;               // the part asked for next is the export's
    QTimer m_loupeRefine;                       // the loupe at rest that long
    QTimer m_lensTimer;                         // tries again while something else wants the GPU
    QElapsedTimer m_sinceLoupeMove;
    int m_logMoves = 0, m_logWaiting = 0;       // for the log: the loupe's moves since its last part
    int m_loupeGeneration = 0;                  // a read made stale by a newer one, or by putting the loupe away
    std::optional<std::pair<Look, QString>> m_copied;
    PresetStore m_presetStore;
    std::vector<Preset> m_presets;
    int m_previewSize = 2560;
    bool m_isCropping = false, m_isLevelling = false;
    std::optional<FrameGeometry> m_shapeBeforeCropping;    // what the meters read meanwhile, and Cancel's
    std::optional<GeometryMap> m_displayMap;
    // the original (showOriginal): the picture's, whole, at the preview's
    // size, sRGB; and placed on the print's shape
    void requestOriginal();
    void placeOriginal();
    bool m_showOriginal = false;
    struct OriginalFrame {
        QString path;
        int previewSize = 0;
        QImage image;
    };
    std::optional<OriginalFrame> m_originalFrame;
    std::optional<GeometryMap> m_originalMap;   // what m_original was placed on
    QImage m_original, m_originalShown;
    int m_originalGeneration = 0;
    QString m_originalDecoding;                 // the path whose original is on its way
    std::string m_selected;
    bool m_maskLinesHidden = false;
    bool m_printSizeView = false;
    bool m_tintHeld = false;
    bool m_tintShown = true;
    QTimer m_tintPulse;
    bool m_focusMapShown = false;
    // the picture whose depth map is being made, the one whose map failed last, and why
    QString m_depthMaking, m_depthFailed, m_depthError;
    // the brush (DocumentObjects.cpp)
    bool m_brushing = false;
    bool m_rangePicking = false;
    bool m_blurPicking = false;
    int m_blurPickingPoint = 1;
    // a colour clicked before the picture was read for it: picked once it is
    struct PendingPick {
        std::string id;
        double x = 0, y = 0;
        bool add = false;
        int shown = -1;
    };
    std::optional<PendingPick> m_pendingPick;
    double m_brushSize = 0.03;
    bool m_brushFinds = true;
    bool m_brushAutoMask = false;
    int m_deblurTint = 0;
    QColor m_deblurTintColour = QColor(0, 200, 255);
    // the picture on screen at the focus field's size, in CIELAB, for Auto Mask
    struct AutoFrame {
        QString picture;
        int width = 0, height = 0;
        std::vector<float> lab;
    } m_autoFrame;
    QString m_autoFrameComing;
    // Feather along object being worked out: mask id -> the key it is made for
    std::map<std::string, std::string> m_featherJobs;
    // the picture's CIELAB for them, shared with the work while it runs
    std::shared_ptr<const std::vector<float>> m_featherLab;
    QString m_featherLabPicture;
    void readAutoFrame(const QString &picture, int width, int height);
    // The object model's program, kept running for the picture it has read.
    struct ObjectJob {
        QString picture, key;      // key: the picture and the stroke's line (objectKey)
        FocusBrushStroke stroke;
        int width = 0, height = 0; // the focus field's map of the frame
    };
    QProcess *m_finder = nullptr;
    QByteArray m_finderOut;
    enum class FinderState { Off, Starting, Idle, Reading, Finding } m_finderState = FinderState::Off;
    QString m_finderPicture;                    // the picture the program has read
    QString m_finderFrame;                      // the file the frame was written to
    QSize m_finderFrameSize;
    std::vector<ObjectJob> m_objectJobs;        // the one being found first
    std::map<QString, FocusObject> m_objectsFound;
    std::set<QString> m_objectsFailed;
    QString m_objectError;

    ImageLibrary &m_library;
    FolderBrowser m_browser;
    // What each picture opened with this session: one whose edits still equal
    // these has nothing of its own to keep in the library.
    std::map<QString, Look> m_openedWith;
    // The picture on screen and the two either side of it in the sidebar,
    // decoded at the preview's size.
    std::vector<std::pair<DecodeKey, std::shared_ptr<const DecodedPicture>>> m_decoded;
    std::atomic<int> m_prefetchGeneration{0};
    QThread m_prefetchThread;
    QObject *m_prefetchContext = nullptr;
    std::unique_ptr<RenderEngine> m_prefetchEngine;     // used on m_prefetchThread alone
    // the pictures visited, the most recent last (historiesKept)
    std::vector<QString> m_visited;
    QTimer m_recordTimer, m_printTimer, m_busyTimer, m_renderSlowTimer;
    QTimer m_hoverTimer;                        // a hovered stock waits for the pointer to settle
    bool m_isBusy = false, m_renderSlow = false;
    std::shared_ptr<std::atomic<bool>> m_batchCancel;
    QPointer<QThread> m_batchThread;
};
