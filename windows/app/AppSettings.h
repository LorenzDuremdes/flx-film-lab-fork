#pragma once

#include "Packs.h"
#include "Provenance.h"

#include <QSettings>
#include <QString>
#include <QStringList>

#include <string>

// The app's settings, kept between launches: on Windows under the
// registry's HKEY_CURRENT_USER\Software\Post-Analog Film Lab. Main thread only.
QSettings &appSettings();

// A test run's settings in a file of their own instead (--library), so it
// never reads or changes the person's. Before the first appSettings().
void setAppSettingsFile(const QString &path);

// The films Settings hides from the Film menu (filmmenu::stored), read once
// and kept, as the inspectors ask on every change.
std::string hiddenFilms();
void setHiddenFilms(const std::string &stored);

// What a picture with no settings of its own opens with, in Stills (Settings,
// Film & Paper; the Mac's NewPictures): the look of the picture on screen, or
// the default film and paper. The first picture after launch, with none on
// screen, takes the defaults either way. Kept as the Mac keeps them.
enum class NewPictures { CarryLook, DefaultStocks };
NewPictures newPictures();
void setNewPictures(NewPictures choice);
// The default film and paper as set, empty where none is (startingRecipe
// falls back to Portra 400 and the film's own paper).
std::string defaultFilmSetting();
std::string defaultPaperSetting();
void setDefaultFilm(const std::string &stock);
void setDefaultPaper(const std::string &stock);

// How the paper follows a change of film (PaperRule), and the paper last used
// with each kind of film (PaperMemory), in Stills and Motion.
PaperRule paperRule();
void setPaperRule(PaperRule rule);
PaperMemory paperMemory();
void setPaperMemory(const PaperMemory &memory);

// How large Export and Export Selected write a print (the Mac's ExportSize),
// chosen beside the format in the toolbar: at its full size, or with its long
// edge a number of pixels, the short edge in proportion, never enlarged. The
// long edge is kept while the full size is chosen, to come back to. Kept
// under the Mac's names.
struct ExportSize {
    bool fullSize = true;
    int longEdge = 2048;

    // the long edge until another is set, and the ones that can be
    static constexpr int kStandardLongEdge = 2048, kFewest = 64, kMost = 65500;
    // the long edge to shrink to, 0 for the full size
    int limit() const { return fullSize ? 0 : longEdge; }
    // "Full Size" or "2048 px", as the toolbar shows it
    QString title() const;
    // after a format in a dialog's words: " at full size", ", 2048 px on the
    // long edge"
    QString phrase() const;
    bool operator==(const ExportSize &) const = default;
};
// Export and Export Selected render a still in tiles, to use less GPU memory
// (Output section and Settings, Export). One setting for the app, kept
// between pictures and launches; no preset or picture's settings change it.
// Hovering over a film or paper in its menu shows it on the picture until the
// menu closes (on by default); off, only choosing one changes the picture.
bool previewsStockOnHover();
void setPreviewsStockOnHover(bool enabled);
// Tooltips show their full text at once (Settings, General); off, they show
// the short text and holding Alt shows the full one (Tooltips.h). Off by
// default.
bool fullTooltips();
void setFullTooltips(bool enabled);
// Single-panel mode (Settings, General): one inspector section open at a time: opening one
// closes the others, as Lightroom's solo mode. Off by default.
bool onePanelAtATime();
void setOnePanelAtATime(bool enabled);
bool renderInTiles();
void setRenderInTiles(bool enabled);
// The output colour space every picture gets as settings come to it from
// elsewhere (Settings, Export): opening with no settings of its own, a
// preset, pasted settings, Reset All. Empty: they keep the one they bring.
std::string defaultOutputColorSpace();
void setDefaultOutputColorSpace(const std::string &space);
ExportSize exportSize();
void setExportSize(const ExportSize &size);

// Settings, Lenses, Experimental: the lens blur following a depth map the
// app makes of the picture (DepthSwitch.h). Off unless turned on.
bool depthBlurExperiment();
void setDepthBlurExperiment(bool enabled);

// What an exported picture's or clip's comment names (Settings, Export; the
// Mac's ExportComment), under the Mac's names: all three unless set.
ExportComment exportComment();
void setExportComment(const ExportComment &comment);

// How the sidebars order a folder: by name, or by the date shot
// (FolderBrowser::Order), one setting for Stills and Motion, under the Mac's
// name and values.
bool foldersByDateShot();
void setFoldersByDateShot(bool byDate);

// The lens list (Lens panel's Optical profile and the lens browser,
// LensBrowser.h): the lenses starred, in the order they were starred; the
// last chosen, newest first; whether the short list shows the base lenses of
// every format or only the current Lens format's. Kept for the app, never in
// a picture's settings or a preset.
QStringList favouriteLenses();
void setFavouriteLenses(const QStringList &ids);
QStringList recentLenses();
// `id` chosen now: first among the recent ones, at most `kept` of them.
void noteRecentLens(const QString &id, int kept = 8);
bool showsAllBaseLenses();
void setShowsAllBaseLenses(bool all);
// The browser's filters and sort as it left them (LensBrowser's own text),
// its comparison grid's cell size and whether the grid traces lenses not
// computed yet.
QString lensBrowserState();
void setLensBrowserState(const QString &state);
// Open previews: each preview's height, % of the window (20 to 100).
int lensPreviewHeight();
void setLensPreviewHeight(int percent);
bool lensGridComputes();
void setLensGridComputes(bool on);
// The lens cache's limit in MB (Settings, Lenses), 0 for none.
int lensCacheLimitMB();
void setLensCacheLimitMB(int megabytes);
