#include "LensBrowser.h"

#include "AppSettings.h"
#include "DebugLog.h"
#include "Theme.h"
#include "Thumbnails.h"
#include "Widgets.h"

#include <QAbstractListModel>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QApplication>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

// The rows: headings and lenses, in the order lenslib::arrange gives them.
class LensRowsModel : public QAbstractListModel
{
public:
    using QAbstractListModel::QAbstractListModel;

    const std::vector<PsfInfo> *lenses = nullptr;
    std::vector<lenslib::Row> rows;
    QSet<QString> favourites;
    QSet<QString> ready; // traced, or needing no trace
    QString currentId;

    void reset(std::vector<lenslib::Row> next)
    {
        beginResetModel();
        rows = std::move(next);
        endResetModel();
    }
    void redraw()
    {
        if (!rows.empty())
            emit dataChanged(index(0), index(int(rows.size()) - 1));
    }
    const PsfInfo *lensAt(int row) const
    {
        if (!lenses || row < 0 || row >= int(rows.size()) || rows[size_t(row)].isHeading())
            return nullptr;
        return &(*lenses)[size_t(rows[size_t(row)].lens)];
    }
    int rowOf(const QString &id) const
    {
        for (int i = 0; i < int(rows.size()); ++i)
            if (const PsfInfo *lens = lensAt(i); lens && lens->id == id)
                return i;
        return -1;
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= int(rows.size()))
            return {};
        const lenslib::Row &row = rows[size_t(index.row())];
        if (role == Qt::DisplayRole)
            return row.isHeading() ? row.heading : lensAt(index.row())->name;
        if (role == Qt::UserRole)
            return row.isHeading() ? QString() : lensAt(index.row())->id;
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (!index.isValid() || index.row() >= int(rows.size()) || rows[size_t(index.row())].isHeading())
            return Qt::NoItemFlags;
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    }
};

// A row of the list, or a cell of the grid: the star, the name, its speed
// and focal length on its own format, its format label; a heading across the
// whole width.
class LensRowDelegate : public QStyledItemDelegate
{
public:
    LensRowDelegate(LensBrowser *browser, LensRowsModel *model) : QStyledItemDelegate(browser), m_browser(browser), m_model(model) {}

    bool grid = false;
    int percent = 100; // Open previews: each preview's height, % of the view's
    double aspect = 1.5; // the picture's width over its height, from its previews
    std::function<void(const QString &id)> starClicked;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const bool heading = !m_model->lensAt(index.row());
        const int width = std::max(100, m_browser->m_view->viewport()->width() - theme::px(4));
        if (heading)
            return {grid ? width - theme::px(8) : width, theme::px(grid ? 26 : 22)};
        if (grid) {
            // at 100% one preview fills the view; smaller, they stand side by
            // side as a grid, each as wide as the picture's shape asks
            const QSize view = m_browser->m_view->viewport()->size();
            if (percent >= 100)
                return {view.width(), view.height()};
            const int height = std::max(theme::px(160), view.height() * percent / 100);
            const int pictureWidth = int((height - theme::px(46)) * aspect) + theme::px(8);
            return {std::min(view.width(), pictureWidth), height};
        }
        Q_UNUSED(option);
        return {width, theme::px(24)};
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect;
        const PsfInfo *lens = m_model->lensAt(index.row());
        if (!lens) {
            QFont f = theme::panelSmall();
            f.setWeight(QFont::DemiBold);
            p->setFont(f);
            p->setPen(theme::tertiary());
            p->drawText(r.adjusted(theme::px(6), 0, -theme::px(6), 0), Qt::AlignLeft | Qt::AlignBottom,
                        index.data().toString());
            p->restore();
            return;
        }
        const bool selected = option.state & QStyle::State_Selected;
        const bool current = lens->id == m_model->currentId;
        if (selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0x3a, 0x4a, 0x60));
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), theme::px(4), theme::px(4));
        } else if (option.state & QStyle::State_MouseOver) {
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0x33, 0x33, 0x33));
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), theme::px(4), theme::px(4));
        }
        const QString speed = lens->apertureMin > 0 ? QStringLiteral("f/%1").arg(QLocale::c().toString(lens->apertureMin, 'g', 3)) : QString();
        const double focal = lenslib::ownFocalLength(*lens);
        const QString speedFocal = speed + (focal > 0 ? (speed.isEmpty() ? QString() : QStringLiteral(" · ")) +
                                                            QStringLiteral("%1 mm").arg(qRound(focal)) : QString());
        QString label = lenslib::rowLabel(*lens);
        if (const QString kind = lenslib::kindLabel(*lens); !kind.isEmpty())
            label += (label.isEmpty() ? QString() : QStringLiteral(" · ")) + kind;
        const bool favourite = m_model->favourites.contains(lens->id);
        if (grid) {
            const QRect image(r.left() + theme::px(4), r.top() + theme::px(4), r.width() - theme::px(8),
                              r.height() - theme::px(46));
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0x20, 0x20, 0x20));
            p->drawRect(image);
            const QImage picture = m_browser->cellImage(lens->id);
            if (!picture.isNull()) {
                const QSize fitted = picture.size().scaled(image.size(), Qt::KeepAspectRatio);
                const QRect at(image.center().x() - fitted.width() / 2 + 1, image.center().y() - fitted.height() / 2 + 1,
                               fitted.width(), fitted.height());
                p->drawImage(at, picture);
            }
            if (const QString held = m_browser->comparisonCaption(); !held.isEmpty()) {
                // what is shown while a comparison is held
                p->setFont(theme::panelLabel());
                const QFontMetrics fm(p->font());
                const QRect badge(image.left() + theme::px(32), image.top() + theme::px(8),
                                  fm.horizontalAdvance(held) + theme::px(16), fm.height() + theme::px(8));
                p->setPen(Qt::NoPen);
                p->setBrush(QColor(0, 0, 0, 170));
                p->drawRoundedRect(badge, theme::px(4), theme::px(4));
                p->setPen(QColor(Qt::white));
                p->drawText(badge, Qt::AlignCenter, held);
            }
            const QString status = m_browser->cellStatus(lens->id);
            if (!status.isEmpty()) {
                p->setFont(theme::panelSmall());
                p->setPen(theme::secondary());
                p->drawText(image, Qt::AlignCenter, status);
            }
            if (current) {
                p->setPen(QPen(theme::accent(), 2));
                p->setBrush(Qt::NoBrush);
                p->drawRect(image.adjusted(1, 1, -1, -1));
            }
            drawStar(p, starRect(r), favourite);
            const QRect caption(r.left() + theme::px(6), image.bottom() + theme::px(3), r.width() - theme::px(12), theme::px(40));
            p->setFont(theme::panelLabel());
            p->setPen(theme::primary());
            const QFontMetrics name(p->font());
            p->drawText(caption.adjusted(0, 0, 0, -caption.height() / 2), Qt::AlignLeft | Qt::AlignVCenter,
                        name.elidedText(lens->name, Qt::ElideRight, caption.width()));
            p->setFont(theme::panelSmall());
            p->setPen(theme::secondary());
            QStringList second;
            if (!speed.isEmpty())
                second << speed;
            if (!label.isEmpty())
                second << label;
            second << lenslib::sharpnessOf(*lens);
            const QFontMetrics small(p->font());
            p->drawText(caption.adjusted(0, caption.height() / 2, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                        small.elidedText(second.join(QStringLiteral(" · ")), Qt::ElideRight, caption.width()));
            p->restore();
            return;
        }
        drawStar(p, starRect(r), favourite);
        const int labelWidth = theme::px(118), speedWidth = theme::px(104);
        const int left = starRect(r).right() + theme::px(6);
        const QRect labelRect(r.right() - labelWidth - theme::px(6), r.top(), labelWidth, r.height());
        const QRect speedRect(labelRect.left() - speedWidth - theme::px(6), r.top(), speedWidth, r.height());
        const QRect nameRect(left, r.top(), speedRect.left() - left - theme::px(6), r.height());
        QFont f = theme::panelLabel();
        if (current)
            f.setWeight(QFont::DemiBold);
        p->setFont(f);
        p->setPen(m_model->ready.contains(lens->id) ? theme::primary() : theme::secondary());
        p->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(f).elidedText(lens->name + (current ? QStringLiteral("  ✓") : QString()), Qt::ElideRight, nameRect.width()));
        p->setFont(theme::panelMono(10));
        p->setPen(theme::secondary());
        p->drawText(speedRect, Qt::AlignRight | Qt::AlignVCenter, speedFocal);
        p->setFont(theme::panelSmall());
        p->drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter,
                    QFontMetrics(p->font()).elidedText(label, Qt::ElideRight, labelRect.width()));
        p->restore();
    }

    bool editorEvent(QEvent *e, QAbstractItemModel *model, const QStyleOptionViewItem &option,
                     const QModelIndex &index) override
    {
        if (e->type() == QEvent::MouseButtonRelease) {
            const auto *mouse = static_cast<QMouseEvent *>(e);
            const PsfInfo *lens = m_model->lensAt(index.row());
            if (lens && starRect(option.rect).adjusted(-3, -3, 3, 3).contains(mouse->position().toPoint())) {
                if (starClicked)
                    starClicked(lens->id);
                return true;
            }
        }
        return QStyledItemDelegate::editorEvent(e, model, option, index);
    }

private:
    QRect starRect(const QRect &r) const
    {
        const int s = theme::px(14);
        if (grid)
            return {r.left() + theme::px(8), r.top() + theme::px(8), s, s};
        return {r.left() + theme::px(6), r.center().y() - s / 2, s, s};
    }
    static void drawStar(QPainter *p, const QRect &r, bool filled)
    {
        QPolygonF star;
        const QPointF c = QRectF(r).center();
        const double outer = r.width() / 2.0, inner = outer * 0.45;
        for (int i = 0; i < 10; ++i) {
            const double a = -1.5707963267948966 + i * 0.6283185307179586;
            const double rad = i % 2 ? inner : outer;
            star << QPointF(c.x() + rad * std::cos(a), c.y() + rad * std::sin(a));
        }
        p->setPen(QPen(filled ? QColor(0xe8, 0xb9, 0x3c) : theme::tertiary(), 1));
        p->setBrush(filled ? QBrush(QColor(0xe8, 0xb9, 0x3c)) : QBrush(Qt::NoBrush));
        p->drawPolygon(star);
    }

    LensBrowser *m_browser;
    LensRowsModel *m_model;
};

namespace {

// While Open previews is up, the keys are its own, even when Windows has
// left another window of the app active (the picture under it would take
// them otherwise): their shortcuts are held back and the keys go to the
// previews.
class KeyRedirect : public QObject
{
public:
    KeyRedirect(QWidget *window, QWidget *target) : QObject(window), m_window(window), m_target(target) {}

protected:
    bool eventFilter(QObject *watched, QEvent *e) override
    {
        const QEvent::Type type = e->type();
        if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease)
            return false;
        auto *widget = qobject_cast<QWidget *>(watched);
        if (!widget || widget->window() == m_window || !m_window->isVisible())
            return false;
        if (type == QEvent::ShortcutOverride) {
            e->accept(); // no shortcut of the other window
            return true;
        }
        const auto *key = static_cast<QKeyEvent *>(e);
        QKeyEvent copy(type, key->key(), key->modifiers(), key->text(), key->isAutoRepeat(), ushort(key->count()));
        QCoreApplication::sendEvent(m_target, &copy);
        return true;
    }

private:
    QWidget *m_window, *m_target;
};

QToolButton *menuButton(const QString &text)
{
    auto *b = new QToolButton;
    b->setText(text);
    b->setFont(theme::panelSmall());
    b->setPopupMode(QToolButton::InstantPopup);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setCursor(Qt::PointingHandCursor);
    b->setMenu(new QMenu(b));
    b->setStyleSheet(QStringLiteral("QToolButton { background: #353535; color: #d8d8d8; border: 1px solid #404040;"
                                    " border-radius: 5px; padding: 2px 8px; }"
                                    "QToolButton:hover { background: #3e3e3e; }"
                                    "QToolButton[active=\"true\"] { border-color: %1; color: #ffffff; }"
                                    "QToolButton::menu-indicator { image: none; width: 0; }")
                         .arg(theme::accent().name()));
    return b;
}

QString escaped(const QString &text)
{
    return text.toHtmlEscaped();
}

QString number(double value)
{
    return QLocale(QLocale::English).toString(qRound(value));
}

} // namespace

LensBrowser::LensBrowser(const AppData &data, QWidget *parent)
    : QWidget(parent, Qt::Tool), m_renderer(std::make_unique<LensGridRenderer>(data))
{
    setWindowTitle(QStringLiteral("Lens Browser"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, theme::inspector());
    setPalette(pal);
    lenslib::readState(lensBrowserState(), m_filters, m_sort, m_ascending);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(theme::px(10), theme::px(10), theme::px(10), theme::px(10));
    layout->setSpacing(theme::px(6));

    // the list's own controls, hidden in Open previews
    m_chrome = new QWidget;
    auto *chrome = new QVBoxLayout(m_chrome);
    chrome->setContentsMargins(0, 0, 0, 0);
    chrome->setSpacing(theme::px(6));
    layout->addWidget(m_chrome);
    auto *top = new QHBoxLayout;
    top->setSpacing(theme::px(6));
    m_search = new QLineEdit;
    m_search->setFont(theme::panelLabel());
    m_search->setPlaceholderText(QStringLiteral("Search by name, maker, camera, format, year, design or patent"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    top->addWidget(m_search, 1);
    m_compare = new QPushButton(QStringLiteral("Open previews"));
    m_compare->setFont(theme::panelSmall());
    m_compare->setCheckable(true);
    m_compare->setCursor(Qt::PointingHandCursor);
    m_compare->setToolTip(QStringLiteral(
        "Opens a full-screen view of this picture through each lens the list shows, with its settings and only the lens "
        "changed.\n\n"
        "- It shows one lens per screen, and the wheel or the arrow keys go to the next lens.\n"
        "- A smaller Cell size shows several as a grid.\n"
        "- The aperture and focus distance are mapped per lens as when choosing one.\n"
        "- Only the previews in view are rendered.\n"
        "- Esc goes back to the list."));
    top->addWidget(m_compare);
    chrome->addLayout(top);

    auto *filters = new QHBoxLayout;
    filters->setSpacing(theme::px(4));
    for (int f = 0; f < lenslib::kFacetCount; ++f) {
        auto *button = menuButton(lenslib::facetName(lenslib::Facet(f)));
        m_facetButtons.push_back(button);
        filters->addWidget(button);
        connect(button->menu(), &QMenu::aboutToShow, this, [this] { showFilterMenus(); });
    }
    filters->addStretch(1);
    chrome->addLayout(filters);

    auto *third = new QHBoxLayout;
    m_sortHome = third;
    third->setSpacing(theme::px(8));
    m_realOnly = new QCheckBox(QStringLiteral("Real lens data only"));
    m_realOnly->setFont(theme::panelSmall());
    m_realOnly->setToolTip(QStringLiteral(
        "**When on**, the list shows only lenses traced from a real prescription, which comes from a patent, a book or "
        "a measured lens.\n\n"
        "**When off**, the list also shows reconstructions of lenses whose prescription is lost, generic models and "
        "the artistic looks, each labelled in its row."));
    third->addWidget(m_realOnly);
    third->addStretch(1);
    auto *sortLabel = new QLabel(QStringLiteral("Sort"));
    m_sortLabel = sortLabel;
    sortLabel->setFont(theme::panelSmall());
    third->addWidget(sortLabel);
    m_sortBox = new QComboBox;
    m_sortBox->setFont(theme::panelSmall());
    for (int k = 0; k < lenslib::kSortCount; ++k)
        m_sortBox->addItem(lenslib::sortName(lenslib::SortKey(k)), k);
    third->addWidget(m_sortBox);
    m_direction = new QToolButton;
    m_direction->setFont(theme::panelSmall());
    m_direction->setCursor(Qt::PointingHandCursor);
    m_direction->setToolTip(QStringLiteral("Sorts ascending or descending. Choosing the same sort again also reverses "
                                           "the order."));
    third->addWidget(m_direction);
    chrome->addLayout(third);

    auto *countRow = new QHBoxLayout;
    m_counter = new QLabel;
    m_counter->setFont(theme::panelSmall());
    m_counter->setStyleSheet(QStringLiteral("color: %1;").arg(theme::secondary().name()));
    countRow->addWidget(m_counter);
    countRow->addStretch(1);
    m_clear = new LinkButton(QStringLiteral("Clear filters"));
    countRow->addWidget(m_clear);
    chrome->addLayout(countRow);

    // the grid's own controls, shown with it
    m_gridBar = new QWidget;
    auto *gridLayout = new QHBoxLayout(m_gridBar);
    m_previewBar = gridLayout;
    gridLayout->setContentsMargins(0, 0, 0, 0);
    auto *sizeLabel = new QLabel(QStringLiteral("Cell size"));
    sizeLabel->setFont(theme::panelSmall());
    gridLayout->addWidget(sizeLabel);
    m_cellSize = new QSlider(Qt::Horizontal);
    m_cellSize->setRange(20, 100);
    m_cellSize->setSingleStep(10);
    m_cellSize->setPageStep(20);
    m_cellSize->setValue(lensPreviewHeight());
    m_cellSize->setFixedWidth(theme::px(160));
    m_cellSize->setToolTip(QStringLiteral(
        "Sets each preview's height, from 20 to 100% of the screen. At 100% one lens fills the screen, and smaller "
        "sizes show several side by side as a grid. Larger previews take longer to render."));
    gridLayout->addWidget(m_cellSize);
    gridLayout->addSpacing(theme::px(16));
    // compare: held, every preview shows the picture without the lens shown
    m_holdNow = new QPushButton(QStringLiteral("Current lens (hold C)"));
    m_holdNow->setToolTip(QStringLiteral(
        "While held, every preview shows the picture as it is now, with the lens chosen in the panel, to compare "
        "with the lens shown. Hold C for the same."));
    m_holdNoLens = new QPushButton(QStringLiteral("No lens (hold X)"));
    m_holdNoLens->setToolTip(QStringLiteral(
        "While held, every preview shows the picture with Lens off. The film and every other setting stay. Hold X for the same."));
    for (QPushButton *hold : {m_holdNow, m_holdNoLens}) {
        hold->setFont(theme::panelSmall());
        hold->setCursor(Qt::PointingHandCursor);
        hold->setFocusPolicy(Qt::NoFocus);
        gridLayout->addWidget(hold);
    }
    connect(m_holdNow, &QPushButton::pressed, this, [this] { holdComparison(asNow); });
    connect(m_holdNoLens, &QPushButton::pressed, this, [this] { holdComparison(noLens); });
    connect(m_holdNow, &QPushButton::released, this, [this] { holdComparison({}); });
    connect(m_holdNoLens, &QPushButton::released, this, [this] { holdComparison({}); });
    gridLayout->addStretch(1);
    m_computes = new QCheckBox(QStringLiteral("Compute lenses not traced yet"));
    m_computes->setFont(theme::panelSmall());
    m_computes->setChecked(lensGridComputes());
    m_computes->setToolTip(QStringLiteral(
        "**When on**, a lens not traced yet is traced for its cell in the background, one at a time. Each lens takes 1 "
        "to 2 s once, and approx. 3.5 MB in the lens cache (Settings, Lenses).\n\n"
        "**When off**, those cells stay empty.\n\n"
        "Trace all lenses in Settings > Lenses traces every lens at once."));
    gridLayout->addWidget(m_computes);
    gridLayout->addSpacing(theme::px(16));
    m_bigUse = new QPushButton(QStringLiteral("Use this lens (Enter)"));
    m_bigUse->setFont(theme::panelSmall());
    m_bigUse->setCursor(Qt::PointingHandCursor);
    gridLayout->addWidget(m_bigUse);
    m_back = new QPushButton(QStringLiteral("Back to the list (Esc)"));
    m_back->setFont(theme::panelSmall());
    m_back->setCursor(Qt::PointingHandCursor);
    gridLayout->addWidget(m_back);
    m_gridBar->setVisible(false);
    layout->addWidget(m_gridBar);

    m_model = new LensRowsModel(this);
    m_model->lenses = &m_lenses;
    m_delegate = new LensRowDelegate(this, m_model);
    m_delegate->percent = m_cellSize->value();
    m_view = new QListView;
    m_view->setModel(m_model);
    m_view->setItemDelegate(m_delegate);
    m_view->setMouseTracking(true);
    m_view->setUniformItemSizes(false);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setStyleSheet(QStringLiteral("QListView { background: %1; }").arg(theme::window().name()));
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    layout->addWidget(m_view, 1);

    m_detailBox = new QWidget;
    auto *detailLayout = new QVBoxLayout(m_detailBox);
    detailLayout->setContentsMargins(0, 0, 0, 0);
    detailLayout->setSpacing(theme::px(4));
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFixedHeight(theme::px(170));
    m_detail = new QLabel;
    m_detail->setWordWrap(true);
    m_detail->setTextFormat(Qt::RichText);
    m_detail->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_detail->setFont(theme::panelSmall());
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    scroll->setWidget(m_detail);
    detailLayout->addWidget(scroll);
    m_use = new QPushButton(QStringLiteral("Use this lens"));
    m_use->setFont(theme::panelSmall());
    m_use->setCursor(Qt::PointingHandCursor);
    detailLayout->addWidget(m_use, 0, Qt::AlignRight);
    layout->addWidget(m_detailBox);

    m_gridTimer = new QTimer(this);
    m_gridTimer->setSingleShot(true);
    connect(m_gridTimer, &QTimer::timeout, this, [this] { fillGrid(); });

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_filters.search = text;
        rebuild();
    });
    connect(m_realOnly, &QCheckBox::toggled, this, [this](bool on) {
        m_filters.realOnly = on;
        storeState();
        rebuild();
    });
    connect(m_sortBox, &QComboBox::activated, this, [this](int i) {
        const auto key = lenslib::SortKey(m_sortBox->itemData(i).toInt());
        if (key == m_sort)
            m_ascending = !m_ascending;
        m_sort = key;
        storeState();
        rebuild();
    });
    connect(m_direction, &QToolButton::clicked, this, [this] {
        m_ascending = !m_ascending;
        storeState();
        rebuild();
    });
    connect(m_clear, &QPushButton::clicked, this, [this] {
        const QString search = m_filters.search;
        m_filters = {};
        m_filters.search = search;
        m_search->clear();
        storeState();
        rebuild();
    });
    connect(m_compare, &QPushButton::toggled, this, [this](bool on) { setGrid(on); });
    connect(m_cellSize, &QSlider::valueChanged, this, [this](int value) {
        setLensPreviewHeight(value);
        m_delegate->percent = value;
        m_view->doItemsLayout();
        dropWaiting();
        scheduleGrid(300);
    });
    connect(m_computes, &QCheckBox::toggled, this, [this](bool on) {
        setLensGridComputes(on);
        m_notComputed.clear();
        m_view->viewport()->update();
        scheduleGrid(0);
    });
    connect(m_use, &QPushButton::clicked, this, [this] { chooseHighlighted(); });
    connect(m_bigUse, &QPushButton::clicked, this, [this] { chooseHighlighted(); });
    connect(m_back, &QPushButton::clicked, this, [this] { setGrid(false); });
    // Ctrl+Z and Ctrl+Y undo and redo what was done here, then the picture's edits
    for (const QKeySequence &keys : {QKeySequence(QKeySequence::Undo)}) {
        auto *shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, [this] { undo(); });
    }
    for (const QKeySequence &keys : {QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)}) {
        auto *shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, [this] { redo(); });
    }
    connect(m_view, &QListView::doubleClicked, this, [this](const QModelIndex &) { chooseHighlighted(); });
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &) {
        const QString id = highlighted();
        if (!m_replaying && !m_lastHighlight.isEmpty() && !id.isEmpty() && id != m_lastHighlight)
            record({Step::Highlight, m_lastHighlight, id});
        if (!id.isEmpty())
            m_lastHighlight = id;
        showDetail();
        if (m_grid) {
            // the picture under the window stays as it is
            m_bigUse->setEnabled(!id.isEmpty() && id != m_currentId);
            scheduleGrid(0);
        } else {
            emit lensHighlighted(id);
        }
    });
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (!m_grid)
            return;
        // what was waiting is for cells no longer in view
        dropWaiting();
        scheduleGrid(150);
    });
    m_delegate->starClicked = [this](const QString &id) { toggleFavourite(id); };

    m_realOnly->setChecked(m_filters.realOnly);
    m_lastState = lenslib::storeState(m_filters, m_sort, m_ascending);
    resize(theme::px(560), theme::px(640));
}

LensBrowser::~LensBrowser() = default;

void LensBrowser::setLenses(const std::vector<PsfInfo> &lenses, const QString &currentFormat, double designDiagonal,
                            const QString &currentId)
{
    bool same = lenses.size() == m_lenses.size() && currentFormat == m_currentFormat;
    for (size_t i = 0; same && i < lenses.size(); ++i)
        same = lenses[i].id == m_lenses[i].id && lenses[i].name == m_lenses[i].name
            && lenses[i].character.empty() == m_lenses[i].character.empty();
    m_designDiagonal = designDiagonal;
    QSet<QString> ready;
    for (const PsfInfo &lens : lenses)
        if (psf::isReady(lens.id))
            ready.insert(lens.id);
    const bool readyChanged = ready != m_model->ready;
    m_model->ready = ready;
    if (currentId != m_currentId) {
        m_currentId = currentId;
        m_model->currentId = currentId;
        m_view->viewport()->update();
        showDetail();
    }
    if (same) {
        if (readyChanged) {
            m_view->viewport()->update();
            showDetail();
        }
        return;
    }
    const QString keep = highlighted();
    m_lenses = lenses;
    m_currentFormat = currentFormat;
    rebuild();
    highlight(keep.isEmpty() ? currentId : keep);
}

void LensBrowser::setPicture(const QString &path, std::function<std::optional<Look>(const QString &)> lookFor)
{
    if (path != m_path) {
        m_renders.clear();
        m_keyOf.clear();
        m_lastRender.clear();
        dropWaiting();
    }
    m_path = path;
    m_lookFor = std::move(lookFor);
    if (m_grid)
        scheduleGrid(500);
}

void LensBrowser::pictureChanged()
{
    if (m_grid)
        scheduleGrid(500);
}

void LensBrowser::showFavourites()
{
    const QStringList favourites = favouriteLenses();
    m_model->favourites = QSet<QString>(favourites.begin(), favourites.end());
    m_view->viewport()->update();
}

void LensBrowser::setSearch(const QString &text)
{
    m_search->setText(text);
}

void LensBrowser::setFilters(const lenslib::Filters &filters)
{
    const QString search = m_filters.search;
    m_filters = filters;
    m_filters.search = search;
    m_realOnly->setChecked(filters.realOnly);
    rebuild();
}

void LensBrowser::highlight(const QString &id)
{
    const int row = m_model->rowOf(id);
    if (row < 0)
        return;
    m_view->setCurrentIndex(m_model->index(row));
    m_view->scrollTo(m_model->index(row));
}

QString LensBrowser::highlighted() const
{
    const PsfInfo *lens = m_model->lensAt(m_view->currentIndex().row());
    return lens ? lens->id : QString();
}

QString LensBrowser::counterText() const
{
    return m_counter->text();
}

QStringList LensBrowser::listedIds() const
{
    QStringList ids;
    for (int i = 0; i < int(m_model->rows.size()); ++i)
        if (const PsfInfo *lens = m_model->lensAt(i))
            ids << lens->id;
    return ids;
}

void LensBrowser::rebuild()
{
    const QString keep = highlighted();
    const QStringList favourites = favouriteLenses();
    m_model->favourites = QSet<QString>(favourites.begin(), favourites.end());
    {
        // a new list: the selection's signal would preview a lens that is no longer under the pointer
        const QSignalBlocker quiet(m_view->selectionModel());
        m_model->reset(lenslib::arrange(m_lenses, m_filters, m_currentFormat, m_sort, m_ascending));
    }
    const int shown = lenslib::countPassing(m_lenses, m_filters, m_currentFormat);
    m_counter->setText(QStringLiteral("%1 of %2 lenses").arg(shown).arg(m_lenses.size()));
    m_clear->setVisible(!m_filters.empty());
    m_sortBox->setCurrentIndex(int(m_sort));
    m_direction->setText(m_ascending ? QStringLiteral("↑") : QStringLiteral("↓"));
    showFilterMenus();
    const int row = m_model->rowOf(keep);
    if (row >= 0) {
        const QSignalBlocker quiet(m_view->selectionModel());
        m_view->setCurrentIndex(m_model->index(row));
    }
    showDetail();
    showHeadings(!m_grid);
    if (m_grid) {
        dropWaiting();
        scheduleGrid(150);
    }
}

void LensBrowser::showFilterMenus()
{
    for (int f = 0; f < lenslib::kFacetCount; ++f) {
        const auto facet = lenslib::Facet(f);
        QToolButton *button = m_facetButtons[size_t(f)];
        QMenu *menu = button->menu();
        menu->clear();
        const std::set<QString> &chosen = m_filters.chosen[facet];
        for (const QString &option : lenslib::optionsOf(facet, m_lenses)) {
            const int n = lenslib::countWith(m_lenses, m_filters, m_currentFormat, facet, option);
            QAction *a = menu->addAction(QStringLiteral("%1 (%2)").arg(lenslib::optionName(facet, option)).arg(n));
            a->setCheckable(true);
            a->setChecked(chosen.count(option) > 0);
            // an option that leaves no lens is grey, unless it is chosen
            a->setEnabled(n > 0 || chosen.count(option));
            connect(a, &QAction::toggled, this, [this, facet, option](bool on) {
                if (on)
                    m_filters.chosen[facet].insert(option);
                else
                    m_filters.chosen[facet].erase(option);
                storeState();
                rebuild();
            });
        }
        QString text = lenslib::facetName(facet);
        if (chosen.size() == 1)
            text += QStringLiteral(": ") + lenslib::optionName(facet, *chosen.begin());
        else if (chosen.size() > 1)
            text += QStringLiteral(" (%1)").arg(chosen.size());
        button->setText(text);
        button->setProperty("active", !chosen.empty());
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
}

void LensBrowser::showDetail()
{
    const PsfInfo *lens = m_model->lensAt(m_view->currentIndex().row());
    m_use->setEnabled(lens && lens->id != m_currentId);
    if (!lens) {
        m_detail->setText(QStringLiteral("<span style='color:%1'>Highlight a lens to see its details. Click it to show it on the "
                                         "picture, and double-click it or press Enter to use it.</span>")
                              .arg(theme::secondary().name()));
        return;
    }
    // the name, the description as its own paragraph, then the facts in
    // labelled rows
    QString title;
    QString description;
    std::vector<std::pair<QString, QString>> rows;
    title = QStringLiteral("<b>%1</b>").arg(escaped(lens->name));
    if (const QString kind = lenslib::kindLabel(*lens); !kind.isEmpty())
        title += QStringLiteral(" &nbsp;<span style='color:%1'>%2</span>").arg(theme::secondary().name(), kind);
    if (!lens->description.isEmpty())
        description = escaped(lens->description);
    if (const QString line = lenslib::formatLine(*lens, m_currentFormat, m_designDiagonal); !line.isEmpty())
        rows.push_back({QStringLiteral("Format"), escaped(line)});
    QStringList who;
    if (!lens->maker.isEmpty())
        who << lens->maker;
    if (!lens->designer.isEmpty())
        who << QStringLiteral("designed by ") + lens->designer;
    if (!lens->camera.isEmpty())
        who << QStringLiteral("for ") + lens->camera;
    if (!who.isEmpty())
        rows.push_back({QStringLiteral("Made by"), escaped(who.join(QStringLiteral(", ")))});
    QStringList build;
    if (lens->elements > 0)
        build << QStringLiteral("%1 %2 in %3 %4")
                     .arg(lens->elements).arg(lens->elements == 1 ? "element" : "elements")
                     .arg(lens->groups).arg(lens->groups == 1 ? "group" : "groups");
    if (!lens->designType.isEmpty())
        build << lenslib::designName(lens->designType);
    if (lens->apertureMin > 0)
        build << QStringLiteral("f/%1 to f/%2").arg(QLocale::c().toString(lens->apertureMin, 'g', 3),
                                                     QLocale::c().toString(lens->apertureMax, 'g', 3));
    if (const double focal = lenslib::ownFocalLength(*lens); focal > 0)
        build << QStringLiteral("%1 mm on its own format").arg(qRound(focal));
    if (const double angle = lenslib::angleOfView(*lens); angle > 0)
        build << QStringLiteral("%1° diagonal").arg(qRound(angle));
    if (!build.isEmpty())
        rows.push_back({QStringLiteral("Build"), escaped(build.join(QStringLiteral(" · ")))});
    static const QHash<QString, QString> matches = {
        {"stated", "the patent or the maker names the lens"},
        {"by-specification", "focal length, aperture, elements and year match the lens"},
        {"design-family", "the patent is the design the lens is a version of"}};
    if (!lens->patentNumber.isEmpty()) {
        QString source = lens->patentNumber;
        if (!lens->patentExample.isEmpty())
            source += QStringLiteral(", example %1").arg(lens->patentExample);
        if (lens->patentPublished > 0)
            source += QStringLiteral(", published %1").arg(lens->patentPublished);
        if (matches.contains(lens->productMatch))
            source += QStringLiteral(" (%1)").arg(matches.value(lens->productMatch));
        rows.push_back({QStringLiteral("Source"), escaped(source)});
    } else if (!lens->attribution.isEmpty()) {
        rows.push_back({QStringLiteral("Source"), escaped(lens->attribution)});
    }
    if (lens->mtf50PictureOpen > 0) {
        // the audit's numbers (lens-index.json): the verdict is for the average over the picture
        QString verdict = lenslib::sharpnessOf(*lens);
        if (!verdict.isEmpty())
            verdict[0] = verdict[0].toUpper();
        QString sharp = QStringLiteral("%1 over the whole picture, wide open. MTF50 on its own format, with diffraction, is "
                                       "%2 lp/ph averaged over the picture, %3 at the centre and %4 in the corners")
                            .arg(verdict, number(lens->mtf50PictureOpen), number(lens->mtf50CentreOpen), number(lens->mtf50CornerOpen));
        if (lens->mtf50PictureStopped > 0 && lens->stoppedF > lens->apertureMin * 1.01)
            sharp += QStringLiteral(". At f/%1 the average is %2 lp/ph, the centre %3 and the corners %4")
                         .arg(QLocale::c().toString(lens->stoppedF, 'g', 3), number(lens->mtf50PictureStopped),
                              number(lens->mtf50CentreStopped), number(lens->mtf50CornerStopped));
        rows.push_back({QStringLiteral("Sharpness"), escaped(sharp + QStringLiteral("."))});
    } else {
        rows.push_back({QStringLiteral("Sharpness"), escaped(QStringLiteral("Sharpness in focus is not modelled, "
                                                                            "because the model draws no blur of its "
                                                                            "own in focus."))});
    }
    QStringList more;
    if (lens->cornerEVOpen < 0)
        more << QStringLiteral("corner fall-off wide open %1 EV").arg(QLocale::c().toString(lens->cornerEVOpen, 'f', 1));
    if (!lens->character.distortion.empty())
        more << QStringLiteral("distortion at the corner %1%").arg(QLocale::c().toString(lens->character.distortion.back() * 100, 'f', 1));
    if (lens->axialLimitF > 0)
        more << QStringLiteral("the patent example passes its whole axial bundle only from f/%1")
                    .arg(QLocale::c().toString(lens->axialLimitF, 'g', 3));
    if (!more.isEmpty()) {
        QString line = more.join(QStringLiteral("; "));
        line[0] = line[0].toUpper();
        rows.push_back({QStringLiteral("Character"), escaped(line + QStringLiteral("."))});
    }
    QString html = QStringLiteral("<p style='margin:0'>%1</p>").arg(title);
    if (!description.isEmpty())
        html += QStringLiteral("<p style='margin-top:4px; margin-bottom:0'>%1</p>").arg(description);
    if (!rows.empty()) {
        html += QStringLiteral("<table cellspacing='0' cellpadding='0' style='margin-top:8px'>");
        for (const auto &[label, text] : rows)
            html += QStringLiteral("<tr><td valign='top' style='color:%1; padding-right:12px; padding-bottom:4px'>%2</td>"
                                   "<td valign='top' style='padding-bottom:4px'>%3</td></tr>")
                        .arg(theme::secondary().name(), label, text);
        html += QStringLiteral("</table>");
    }
    if (!m_model->ready.contains(lens->id))
        html += QStringLiteral("<p style='margin-top:6px; margin-bottom:0; color:%1'>%2</p>")
                     .arg(theme::secondary().name(),
                          escaped(QStringLiteral("This lens is not computed yet. It is traced from its prescription "
                              "once, in 1 to 2 s, when it is chosen, or together with every other lens by Trace all lenses "
                              "in Settings > Lenses. Until then the picture does not show it on highlight.")));
    m_detail->setText(html);
}

void LensBrowser::storeState()
{
    const QString state = lenslib::storeState(m_filters, m_sort, m_ascending);
    if (!m_replaying && state != m_lastState)
        record({Step::Filters, m_lastState, state});
    m_lastState = state;
    setLensBrowserState(state);
}

void LensBrowser::record(const Step &step)
{
    m_undo.push_back(step);
    if (m_undo.size() > 200)
        m_undo.erase(m_undo.begin());
    m_redo.clear();
}

void LensBrowser::replay(const Step &step, bool forward)
{
    m_replaying = true;
    switch (step.kind) {
    case Step::Highlight:
        highlight(forward ? step.after : step.before);
        break;
    case Step::Favourite:
        toggleFavourite(step.before);
        break;
    case Step::Filters: {
        const QString search = m_filters.search;
        lenslib::readState(forward ? step.after : step.before, m_filters, m_sort, m_ascending);
        m_filters.search = search;
        {
            const QSignalBlocker quiet(m_realOnly);
            m_realOnly->setChecked(m_filters.realOnly);
        }
        storeState();
        rebuild();
        break;
    }
    case Step::Chosen:
        if (forward)
            emit redoEdit();
        else
            emit undoEdit();
        break;
    }
    m_replaying = false;
}

void LensBrowser::undo()
{
    if (m_undo.empty()) {
        // nothing done here: the picture's own edits
        emit undoEdit();
        return;
    }
    const Step step = m_undo.back();
    m_undo.pop_back();
    m_redo.push_back(step);
    replay(step, false);
}

void LensBrowser::redo()
{
    if (m_redo.empty()) {
        emit redoEdit();
        return;
    }
    const Step step = m_redo.back();
    m_redo.pop_back();
    m_undo.push_back(step);
    replay(step, true);
}

void LensBrowser::toggleFavourite(const QString &id)
{
    QStringList favourites = favouriteLenses();
    if (favourites.contains(id))
        favourites.removeAll(id);
    else
        favourites << id;
    setFavouriteLenses(favourites);
    if (!m_replaying)
        record({Step::Favourite, id, id});
    m_model->favourites = QSet<QString>(favourites.begin(), favourites.end());
    m_view->viewport()->update();
    emit favouritesChanged();
}

void LensBrowser::step(int rows)
{
    int row = m_view->currentIndex().row();
    const int n = int(m_model->rows.size());
    for (int i = 0; i < n; ++i) {
        row = row < 0 ? (rows > 0 ? 0 : n - 1) : row + rows;
        if (row < 0 || row >= n)
            return;
        if (m_model->lensAt(row)) {
            m_view->setCurrentIndex(m_model->index(row));
            m_view->scrollTo(m_model->index(row));
            return;
        }
    }
}

void LensBrowser::chooseHighlighted()
{
    const QString id = highlighted();
    if (id.isEmpty() || id == m_currentId)
        return;
    record({Step::Chosen, m_currentId, id});
    emit lensChosen(id);
}

void LensBrowser::restoreListGeometry()
{
    if (m_grid || !m_listGeometry.isValid() || isFullScreen())
        return;
    QRect g = m_listGeometry;
    QScreen *screen = QGuiApplication::screenAt(g.center());
    if (!screen && parentWidget())
        screen = parentWidget()->screen();
    if (screen) {
        const QRect room = screen->availableGeometry();
        g.setSize(g.size().boundedTo(room.size()));
        g.moveLeft(std::clamp(g.left(), room.left(), room.right() - g.width() + 1));
        g.moveTop(std::clamp(g.top(), room.top(), room.bottom() - g.height() + 1));
    }
    if (geometry() != g)
        setGeometry(g);
}

void LensBrowser::setGrid(bool on)
{
    m_held.clear();
    if (on == m_grid)
        return;
    m_grid = on;
    {
        const QSignalBlocker quiet(m_compare);
        m_compare->setChecked(on);
    }
    m_delegate->grid = on;
    m_gridBar->setVisible(on);
    // the sort goes along: at the head of the previews' bar, back in the list's row after
    if (on) {
        m_previewBar->insertWidget(0, m_sortLabel);
        m_previewBar->insertWidget(1, m_sortBox);
        m_previewBar->insertWidget(2, m_direction);
        m_previewBar->insertSpacing(3, theme::px(16));
    } else {
        m_sortHome->addWidget(m_sortLabel);
        m_sortHome->addWidget(m_sortBox);
        m_sortHome->addWidget(m_direction);
        if (QLayoutItem *gap = m_previewBar->itemAt(0); gap && gap->spacerItem())
            delete m_previewBar->takeAt(0);
    }
    m_chrome->setVisible(!on);
    m_detailBox->setVisible(!on);
    showHeadings(!on);
    if (on) {
        // full screen on the app's screen, one lens a preview, scrolled
        // through; the picture under the window goes back to the lens in
        // use, so it is not rendered twice
        emit lensHighlighted(QString());
        m_listGeometry = geometry();
        if (QWidget *main = parentWidget())
            if (QScreen *screen = main->screen())
                setGeometry(screen->geometry());
        showFullScreen();
        if (!m_keyRedirect)
            m_keyRedirect = new KeyRedirect(this, m_view);
        qApp->installEventFilter(m_keyRedirect);
        // the keys work at once: the window active and the previews focused
        raise();
        activateWindow();
        m_view->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(0, this, [this] {
            if (!m_grid)
                return;
            raise();
            activateWindow();
            m_view->setFocus(Qt::OtherFocusReason);
        });
        m_view->setViewMode(QListView::IconMode);
        m_view->setFlow(QListView::LeftToRight);
        m_view->setWrapping(true);
        m_view->setMovement(QListView::Static);
        m_view->setSpacing(0);
        m_bigUse->setEnabled(!highlighted().isEmpty() && highlighted() != m_currentId);
        scheduleGrid(0);
    } else {
        dropWaiting();
        m_gridTimer->stop();
        if (m_keyRedirect)
            qApp->removeEventFilter(m_keyRedirect);
        m_view->setViewMode(QListView::ListMode);
        m_view->setFlow(QListView::TopToBottom);
        m_view->setWrapping(false);
        showNormal();
        // back where the list was, once the window has left full screen
        // (set at once, Windows may still be restoring and place it wrongly),
        // and wholly on a screen
        restoreListGeometry();
        QTimer::singleShot(0, this, [this] { restoreListGeometry(); });
        QTimer::singleShot(150, this, [this] { restoreListGeometry(); });
        activateWindow();
        m_view->setFocus(Qt::OtherFocusReason);
        emit lensHighlighted(highlighted());
    }
    m_view->doItemsLayout();
    const QModelIndex current = m_view->currentIndex();
    if (current.isValid())
        m_view->scrollTo(current, on ? QAbstractItemView::PositionAtTop : QAbstractItemView::EnsureVisible);
}

void LensBrowser::showHeadings(bool shown)
{
    for (int row = 0; row < int(m_model->rows.size()); ++row)
        if (!m_model->lensAt(row))
            m_view->setRowHidden(row, !shown);
}

int LensBrowser::previewSide() const
{
    // the picture's room in a preview, less its caption, in device pixels
    const QSize cell = m_delegate->sizeHint(QStyleOptionViewItem(), m_model->index(0));
    const qreal ratio = m_view->devicePixelRatioF();
    return std::clamp(int(std::max(cell.width(), cell.height() - theme::px(46)) * ratio), 256, 2560);
}

void LensBrowser::scheduleGrid(int milliseconds)
{
    if (m_grid)
        m_gridTimer->start(milliseconds);
}

void LensBrowser::dropWaiting()
{
    m_renderer->cancelAll();
    m_waiting.clear();
}

void LensBrowser::fillGrid()
{
    if (!m_grid || !isVisible() || !m_lookFor || m_path.isEmpty())
        return;
    const int side = previewSide();
    const bool computes = m_computes->isChecked();
    // the lens most in view is the one Enter and Use this lens choose
    if (const QModelIndex middle = m_view->indexAt(m_view->viewport()->rect().center());
        middle.isValid() && m_model->lensAt(middle.row()) && middle != m_view->currentIndex()) {
        m_replaying = true;
        m_view->setCurrentIndex(middle);
        m_replaying = false;
    }
    const QRect shown = m_view->viewport()->rect();
    // the cells in view, top to bottom, then the two pictures held to
    // compare with (the one held first)
    QStringList ids;
    for (int row = 0; row < int(m_model->rows.size()); ++row) {
        const PsfInfo *lens = m_model->lensAt(row);
        if (lens && m_view->visualRect(m_model->index(row)).intersects(shown))
            ids << lens->id;
    }
    if (!m_held.isEmpty())
        ids.prepend(m_held);
    for (const QString &compare : {asNow, noLens})
        if (compare != m_held)
            ids << compare;
    for (const QString &id : std::as_const(ids)) {
        const bool comparison = id == asNow || id == noLens;
        const std::optional<Look> look = m_lookFor(id);
        if (!look)
            continue;
        const QString key = ThumbnailStore::printKey(m_path, *look, side);
        m_keyOf.insert(id, key);
        if (m_renders.contains(key) || m_waiting.contains(key))
            continue;
        const bool ready = comparison || psf::isReady(id);
        if (!ready && !computes) {
            m_notComputed.insert(id);
            continue;
        }
        m_notComputed.remove(id);
        m_waiting.insert(key);
        m_renderer->render(m_path, *look, side, this, [this, key, id, side, ready](QImage image, double ms) {
            m_waiting.remove(key);
            if (image.isNull())
                return;
            flxlog::line("lens grid: %s at %d px in %.1f ms%s", qPrintable(id), side, ms,
                         ready ? "" : " (traced first)");
            // a few hundred renders at most: the oldest settings' go first
            if (m_renders.size() > 300)
                m_renders.clear();
            m_renders.insert(key, image);
            m_lastRender.insert(id, image);
            if (image.height() > 0 && std::abs(double(image.width()) / image.height() - m_delegate->aspect) > 0.01) {
                m_delegate->aspect = double(image.width()) / image.height();
                m_view->doItemsLayout();
            }
            if (!ready) {
                m_model->ready.insert(id);
                if (highlighted() == id)
                    showDetail();
            }
            m_view->viewport()->update();
        });
    }
    m_view->viewport()->update();
}

QImage LensBrowser::cellImage(const QString &id) const
{
    if (!m_held.isEmpty())
        return m_renders.value(m_keyOf.value(m_held));
    const QString key = m_keyOf.value(id);
    if (const auto it = m_renders.constFind(key); it != m_renders.constEnd())
        return *it;
    return m_lastRender.value(id);
}

QString LensBrowser::cellStatus(const QString &id) const
{
    if (m_path.isEmpty())
        return QStringLiteral("No picture");
    if (!m_held.isEmpty())
        return m_renders.contains(m_keyOf.value(m_held)) ? QString() : QStringLiteral("Rendering…");
    const QString key = m_keyOf.value(id);
    if (m_renders.contains(key))
        return {};
    if (m_notComputed.contains(id))
        return QStringLiteral("Not computed yet");
    if (!m_model->ready.contains(id))
        return QStringLiteral("Computing lens…");
    return m_lastRender.contains(id) ? QString() : QStringLiteral("Rendering…");
}

void LensBrowser::holdComparison(const QString &which)
{
    if (which == m_held)
        return;
    m_held = which;
    if (!m_held.isEmpty() && !m_renders.contains(m_keyOf.value(m_held)))
        fillGrid();
    m_view->viewport()->update();
}

QString LensBrowser::comparisonCaption() const
{
    if (m_held == noLens)
        return QStringLiteral("No lens (Lens off)");
    if (m_held != asNow)
        return {};
    for (const PsfInfo &lens : m_lenses)
        if (lens.id == m_currentId)
            return QStringLiteral("Current lens: %1").arg(lens.name);
    return QStringLiteral("Current lens: Custom Lens");
}

void LensBrowser::closeEvent(QCloseEvent *e)
{
    if (m_keyRedirect)
        qApp->removeEventFilter(m_keyRedirect);
    dropWaiting();
    m_gridTimer->stop();
    emit closed();
    QWidget::closeEvent(e);
}

void LensBrowser::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        if (m_grid)
            setGrid(false);
        else
            close();
        return;
    }
    QWidget::keyPressEvent(e);
}

bool LensBrowser::eventFilter(QObject *watched, QEvent *e)
{
    if (!m_view) // still being built
        return QWidget::eventFilter(watched, e);
    if (m_grid && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
        // C or X held: the comparison, until let go
        auto *key = static_cast<QKeyEvent *>(e);
        if ((key->key() == Qt::Key_C || key->key() == Qt::Key_X) && !(key->modifiers() & ~Qt::KeypadModifier)) {
            if (!key->isAutoRepeat())
                holdComparison(e->type() == QEvent::KeyPress ? (key->key() == Qt::Key_C ? asNow : noLens) : QString());
            return true;
        }
    }
    if (e->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(e);
        // the arrows go through the rows (in the grid, Left and Right through
        // the cells), Enter uses the lens, from the search field too
        if (key->matches(QKeySequence::Undo)) {
            undo();
            return true;
        }
        if (key->matches(QKeySequence::Redo) || (key->key() == Qt::Key_Y && key->modifiers() == Qt::ControlModifier)) {
            redo();
            return true;
        }
        switch (key->key()) {
        case Qt::Key_Down:
            step(1);
            return true;
        case Qt::Key_Up:
            step(-1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            chooseHighlighted();
            return true;
        default:
            break;
        }
    }
    if (watched == m_view->viewport() && e->type() == QEvent::Wheel && m_grid && m_delegate->percent >= 100) {
        // a notch of the wheel: the next or the previous lens, at the top
        const auto *wheel = static_cast<QWheelEvent *>(e);
        m_wheel += wheel->angleDelta().y();
        while (std::abs(m_wheel) >= 120) {
            const int dir = m_wheel < 0 ? 1 : -1;
            m_wheel += dir * 120;
            step(dir);
        }
        return true;
    }
    if (e->type() == QEvent::FocusOut || e->type() == QEvent::WindowDeactivate)
        holdComparison({}); // a key let go elsewhere is not seen here
    if (watched == m_view && e->type() == QEvent::Resize) {
        // the headings span the new width
        // and in the previews the lens in view fills the screen again
        QTimer::singleShot(0, this, [this] {
            m_view->doItemsLayout();
            if (m_grid && m_view->currentIndex().isValid())
                m_view->scrollTo(m_view->currentIndex(), QAbstractItemView::PositionAtTop);
        });
        scheduleGrid(200);
    }
    return QWidget::eventFilter(watched, e);
}
