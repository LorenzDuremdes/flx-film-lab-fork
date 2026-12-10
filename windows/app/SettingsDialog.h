#pragma once

#include "AppSettings.h"
#include "Packs.h"
#include "Theme.h"
#include "Vocabulary.h"

#include <QDialog>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class Document;
class LinkButton;
class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QRadioButton;
class Segmented;
class StockPicker;
class Switch;

// The app's own settings (File > Settings…, Ctrl+,; SettingsView.swift): how
// it looks and works, the same for every picture and clip, kept between
// launches. What belongs to a picture, its output colour space among it,
// stays in the inspector and travels with its settings and presets; Export
// can put one colour space on every picture over them. Each change applies at
// once; the window stays open beside the app's. Six tabs, each short enough
// to need no scrolling: General, the interface, the library and updates;
// Preview, how the picture is drawn on screen; Lenses, the lens list and
// cache, with Experimental for unfinished lens work; Film & Paper, what a
// picture opens with and how the paper follows the film; Films, which the
// Film menu lists; and Export, how exports are made and what their comment
// says.
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(Document &document, QWidget *parent = nullptr);

    enum class Page { General, Preview, Lenses, FilmAndPaper, Films, Export };
    void showPage(Page page);
    Page page() const { return m_page; }

    // What each control does when it is changed, for the tests as for a click.
    void chooseTextSize(theme::TextSize size);
    void chooseVocabulary(Vocabulary vocabulary);
    void choosePreviewSize(int pixels);
    void chooseSidecars(bool on);
    // What an exported picture's or clip's comment names (ExportComment).
    void chooseExportComment(const ExportComment &comment);
    // The output colour space put on every picture over its presets and
    // pasted settings, empty for none (defaultOutputColorSpace), and Render
    // in tiles.
    void chooseDefaultOutputColorSpace(const std::string &space);
    void chooseRenderInTiles(bool on);
    // Lenses: the short list's base lenses of every format or the current
    // one's; the lens cache's limit in MB (0 none), and clearing it.
    void chooseAllBaseLenses(bool all);
    void chooseLensCacheLimit(int megabytes);
    void clearLensCache();
    QString lensCacheText() const;       // "52 MB in 15 traced lenses"
    // Trace all lenses: starts tracing every lens not traced yet in the
    // background, or stops it after the lens being traced.
    void traceAllLenses();
    QString traceAllText() const;        // "22 lenses not traced yet: about 85 MB"
    // Experimental: the lens blur following a depth map (DepthSwitch.h).
    void chooseDepthBlur(bool on);
    // A film in the Film menu or left out; a group's films, every film with
    // an empty group.
    void chooseFilmShown(const std::string &stock, bool shown);
    void chooseGroupShown(const std::string &group, bool shown);
    // What a picture with no settings of its own opens with; the default film,
    // which brings its own paper, and the default paper; how the paper follows
    // a change of film.
    void chooseNewPictures(NewPictures choice);
    void chooseDefaultFilm(const std::string &stock);
    void chooseDefaultPaper(const std::string &stock);
    void choosePaperRule(PaperRule rule);
    // The default film and paper as the pickers show them, and whether the
    // paper's is shown: a slide or an instant print has none.
    std::string shownDefaultFilm() const;
    std::string shownDefaultPaper() const;
    bool defaultPaperShown() const;
    // Every control shown as things are, and what the previews do on the
    // monitor the window is on.
    void refresh();
    QString monitorText() const;
    QString filmsShownText() const;      // "58 of 61 films shown"
    // The comment the switches would write, on Tri-X through a red filter on
    // Multigrade, or that nothing is.
    QString commentExampleText();

signals:
    // MainWindow builds the inspectors and the sidebars again
    void textSizeChanged();
    void vocabularyChanged(Vocabulary vocabulary);
    // the Film menus list the films again
    void filmsChanged();
    // the inspector shows Render in tiles again
    void exportChanged();
    // the picture renders again, with or without its depth map
    void experimentsChanged();
    // Single-panel mode turned on or off
    void panelsChanged();
    // the Lens panel lists its lenses again
    void lensesChanged();

protected:
    void showEvent(QShowEvent *) override;

private:
    QWidget *buildGeneral();
    QWidget *buildPreview();
    QWidget *buildLenses();
    QWidget *buildFilmAndPaper();
    QWidget *buildFilms();
    QWidget *buildExport();

    Document &m_doc;
    Page m_page = Page::General;
    Segmented *m_tabs;
    QWidget *m_general, *m_previewPage, *m_lensesPage, *m_filmAndPaper, *m_films, *m_export;
    Segmented *m_textSize;
    QComboBox *m_names, *m_preview;
    Switch *m_sidecars;
    Switch *m_hoverPreview;
    Switch *m_onePanel;
    Switch *m_fullTooltips;
    QComboBox *m_outputSpace;
    Switch *m_tiles;
    Switch *m_depthBlur;
    Switch *m_allBaseLenses;
    QComboBox *m_lensCacheLimit;
    QLabel *m_lensCache;
    QPushButton *m_clearLensCache;
    QPushButton *m_traceAll;
    QLabel *m_traceAllText;
    QProgressBar *m_traceAllBar;
    std::shared_ptr<std::atomic<bool>> m_traceStop; // set while Trace all lenses runs
    int m_traceDone = 0, m_traceTotal = 0;
    QString m_traceName;                            // the lens being traced
    bool m_traceStopped = false;
    void showTraceAll();
    Switch *m_commentEditedWith, *m_commentFilm, *m_commentPaper, *m_commentFilter, *m_commentLens;
    QLabel *m_commentExample;
    QLabel *m_monitor;
    Switch *m_checkUpdates;
    QLabel *m_lastCheck;
    QPushButton *m_checkNow;
    QRadioButton *m_carryLook, *m_defaultStocks, *m_followsFilm, *m_staysWithKind;
    StockPicker *m_defaultFilm, *m_defaultPaper;
    QWidget *m_defaultPaperRow;
    QLabel *m_noPaper;
    std::vector<StockGroup> m_groups;
    QLabel *m_filmsShown;
    QPushButton *m_showAll;
    std::vector<std::pair<std::string, QCheckBox *>> m_filmBoxes;
    std::vector<LinkButton *> m_groupButtons;       // each group's Hide All or Show All, in m_groups' order
};
