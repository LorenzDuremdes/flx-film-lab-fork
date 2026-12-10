#pragma once

#include "LensLibrary.h"
#include "Presets.h"

#include <QHash>
#include <QImage>
#include <QSet>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class LensGridRenderer;
class LensRowsModel;
class LensRowDelegate;
struct AppData;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;
class QWidget;

// The Lens Browser (the Optical profile menu's last line): a window beside the
// Lens panel, not modal, so the picture stays in view and follows the lens
// highlighted. Search, seven filters with counts, Real lens data only, six
// sorts with the list grouped under headings, a star for favourites and a
// detail pane for the lens highlighted. "Open previews" turns it into a full screen view
// to a grid of the picture rendered small through each lens the list shows
// (LensGridRenderer), the cells in view first. The list never traces a lens;
// the grid traces the ones in view, one at a time, unless told not to.
class LensBrowser : public QWidget
{
    Q_OBJECT
public:
    explicit LensBrowser(const AppData &data, QWidget *parent = nullptr);
    ~LensBrowser() override;

    // The lenses to list, the Lens format in use (a lensFormats key, empty
    // for a profile's own) and the diagonal a lens is used on then, and the
    // lens chosen. Listed again only when they change.
    void setLenses(const std::vector<PsfInfo> &lenses, const QString &currentFormat, double designDiagonal,
                   const QString &currentId);
    // The picture the grid renders and each lens's render: the picture's
    // settings with that lens chosen; none without a picture. lookFor is
    // also asked for asNow (the picture's settings as they are) and noLens
    // (as they are with Lens off), which the previews show while held.
    static inline const QString asNow = QStringLiteral("@now"), noLens = QStringLiteral("@none");
    void setPicture(const QString &path, std::function<std::optional<Look>(const QString &id)> lookFor);
    // The picture's settings changed: the grid renders again 0.5 s after the
    // last change.
    void pictureChanged();
    // The favourites changed elsewhere: their stars drawn again.
    void showFavourites();

    // For the tests, as a person would: the search, the filters, the rows.
    void setSearch(const QString &text);
    void setFilters(const lenslib::Filters &filters);
    void highlight(const QString &id);
    QString highlighted() const;
    QString counterText() const;
    QStringList listedIds() const;
    bool isGrid() const { return m_grid; }
    void setGrid(bool on);

signals:
    // The lens highlighted (the picture shows it); empty for none.
    void lensHighlighted(const QString &id);
    // Double click, Enter or Use this lens.
    void lensChosen(const QString &id);
    void favouritesChanged();
    // Ctrl+Z / Ctrl+Y in the window past what was done in it, or on a lens
    // chosen in it: the picture's undo and redo.
    void undoEdit();
    void redoEdit();
    // The window closed: the picture shows the lens chosen again.
    void closed();

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *watched, QEvent *e) override;

private:
    void rebuild();
    void showFilterMenus();
    void showDetail();
    void storeState();
    void toggleFavourite(const QString &id);
    void step(int rows);
    void chooseHighlighted();
    // the grid
    void scheduleGrid(int milliseconds);
    void fillGrid();
    void dropWaiting();
    QImage cellImage(const QString &id) const;
    QString cellStatus(const QString &id) const;
    // Held (a button or C / X): every preview shows the picture as it is now,
    // or with Lens off, to compare with. Empty when nothing is held.
    void holdComparison(const QString &which);
    QString comparisonCaption() const;
    QString m_held;
    QPushButton *m_holdNow = nullptr, *m_holdNoLens = nullptr;
    // Open previews: the headings hidden, and the size a preview renders at
    void showHeadings(bool shown);
    void restoreListGeometry();
    QObject *m_keyRedirect = nullptr; // the keys of other windows, sent to the previews
    int previewSide() const;
    int m_wheel = 0;
    // Undo and redo of what is done in the window: a lens highlighted, a
    // star, the filters and sort, a lens chosen (the picture's own step)
    struct Step {
        enum Kind { Highlight, Favourite, Filters, Chosen } kind;
        QString before, after;
    };
    void record(const Step &step);
    void replay(const Step &step, bool forward);
    void undo();
    void redo();
    std::vector<Step> m_undo, m_redo;
    bool m_replaying = false;
    QString m_lastHighlight, m_lastState;

    std::vector<PsfInfo> m_lenses;
    QString m_currentFormat, m_currentId;
    double m_designDiagonal = 0;
    lenslib::Filters m_filters;
    lenslib::SortKey m_sort = lenslib::SortKey::Format;
    bool m_ascending = true;
    bool m_grid = false;
    QRect m_listGeometry;
    QWidget *m_chrome;
    QHBoxLayout *m_sortHome = nullptr, *m_previewBar = nullptr;
    QLabel *m_sortLabel = nullptr;
    QPushButton *m_bigUse, *m_back;

    LensRowsModel *m_model;
    LensRowDelegate *m_delegate;
    QListView *m_view = nullptr;
    QLineEdit *m_search;
    std::vector<QToolButton *> m_facetButtons; // in Facet's order
    QCheckBox *m_realOnly;
    QComboBox *m_sortBox;
    QToolButton *m_direction;
    QLabel *m_counter;
    QPushButton *m_clear, *m_compare, *m_use;
    QLabel *m_detail;
    QWidget *m_detailBox, *m_gridBar;
    QSlider *m_cellSize;
    QCheckBox *m_computes;

    // the grid's renders, by ThumbnailStore::printKey; the key each lens
    // shows now, and the last render each has had, shown until its new one
    std::unique_ptr<LensGridRenderer> m_renderer;
    QString m_path;
    std::function<std::optional<Look>(const QString &)> m_lookFor;
    QHash<QString, QImage> m_renders;
    QHash<QString, QString> m_keyOf;
    QHash<QString, QImage> m_lastRender;
    QSet<QString> m_waiting;     // keys asked for and not back yet
    QSet<QString> m_notComputed; // lenses left blank: not traced and the grid may not trace
    QTimer *m_gridTimer;

    friend class LensRowDelegate;
};
