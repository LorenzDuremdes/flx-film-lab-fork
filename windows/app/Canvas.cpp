#include "Canvas.h"
#include <QScreen>
#include "DepthMap.h"
#include "DepthSwitch.h"
#include "DisplayColour.h"
#include "ScreenImage.h"
#include "FocusMap.h"
#include "FocusField.h"

#include "Document.h"
#include "Loupe.h"
#include "DebugLog.h"
#include <QElapsedTimer>
#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kPadding = 28;
constexpr double kPi = 3.14159265358979323846;

QColor surroundColour(Surround s)
{
    switch (s) {
    // not pure black: an absolute black surround makes everything look milky
    case Surround::Dark: return QColor::fromRgbF(0.07f, 0.07f, 0.07f);
    // L* 50, the neutral a print is normally assessed against
    case Surround::MiddleGrey: return QColor::fromRgbF(0.4663f, 0.4663f, 0.4663f);
    case Surround::White: return QColor(255, 255, 255);
    }
    return Qt::black;
}

// A pill of text, as the Mac's capsules.
// Text on a rounded capsule, centred above `centreBottom`; wrapped onto more
// lines where it is wider than `maxWidth` (0: one line however long). Returns
// its height.
qreal capsule(QPainter &p, const QPointF &centreBottom, const QString &text, const QFont &font, const QColor &fill,
              const QColor &ink, qreal maxWidth = 0)
{
    p.setFont(font);
    const QFontMetricsF m(font);
    QRectF r(0, 0, m.horizontalAdvance(text) + 24, m.height() + 10);
    int flags = Qt::AlignCenter;
    if (maxWidth > 0 && r.width() > maxWidth) {
        flags |= Qt::TextWordWrap;
        const QRectF wrapped = m.boundingRect(QRectF(0, 0, maxWidth - 24, 1e6), flags, text);
        r = QRectF(0, 0, wrapped.width() + 24, wrapped.height() + 10);
    }
    const QRectF placed = r.translated(centreBottom.x() - r.width() / 2, centreBottom.y() - r.height());
    const qreal radius = std::min(placed.height(), m.height() + 10) / 2;
    QPainterPath path;
    path.addRoundedRect(placed, radius, radius);
    p.fillPath(path, fill);
    p.setPen(ink);
    p.drawText(placed.adjusted(12, 0, -12, 0), flags, text);
    return placed.height();
}

} // namespace

Canvas::Canvas(Document &document, QWidget *parent)
    : QWidget(parent), m_doc(document)
{
    setMinimumSize(600, 400);
    setAttribute(Qt::WA_OpaquePaintEvent);
    m_open = new QPushButton(QStringLiteral("Open…"), this);
    m_open->setCursor(Qt::PointingHandCursor);
    m_open->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: white; border: none; border-radius: 5px;"
                                         " padding: 4px 14px; }"
                                         "QPushButton:hover { background: %2; }")
                              .arg(theme::accent().name(), theme::accent().lighter(115).name()));
    connect(m_open, &QPushButton::clicked, this, &Canvas::openRequested);
    setMouseTracking(true);
    connect(&m_doc, &Document::loupeChanged, this, qOverload<>(&QWidget::update));
    connect(&m_doc, &Document::tintChanged, this, qOverload<>(&QWidget::update));

    // while cropping: what the drags do, and the way out
    m_cropBar = new QWidget(this);
    m_cropBar->setObjectName(QStringLiteral("cropBar"));
    m_cropBar->setAttribute(Qt::WA_StyledBackground);
    m_cropBar->setStyleSheet(QStringLiteral(
        "#cropBar { background: rgba(40, 40, 40, 225); border-radius: 14px; }"
        "QLabel { color: #a0a0a0; }"
        "QPushButton { background: #3a3a3a; color: #e6e6e6; border: none; border-radius: 5px; padding: 3px 10px; }"
        "QPushButton:checked { background: %1; color: white; }"
        "QPushButton:hover:!checked { background: #474747; }").arg(theme::accent().name()));
    auto *bar = new QHBoxLayout(m_cropBar);
    bar->setContentsMargins(12, 4, 6, 4);
    bar->setSpacing(8);
    m_cropHint = new QLabel;
    m_cropHint->setFont(theme::small());
    m_levelButton = new QPushButton(QStringLiteral("Level"));
    m_levelButton->setCheckable(true);
    m_levelButton->setToolTip(QStringLiteral("Draw a line on the picture along a horizon, or along an upright, and "
                                             "the picture is levelled to it."));
    auto *cancel = new QPushButton(QStringLiteral("Cancel"));
    auto *done = new QPushButton(QStringLiteral("Done"));
    for (QPushButton *b : {m_levelButton, cancel, done}) {
        b->setFont(theme::small());
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
    }
    bar->addWidget(m_cropHint);
    bar->addWidget(m_levelButton);
    bar->addWidget(cancel);
    bar->addWidget(done);
    m_cropBar->hide();
    connect(m_levelButton, &QPushButton::clicked, this, [this](bool on) { m_doc.setLevelling(on); });
    connect(cancel, &QPushButton::clicked, this, [this] { m_doc.endCropping(false); });
    connect(done, &QPushButton::clicked, this, [this] { m_doc.endCropping(true); });
    connect(&m_doc, &Document::imageChanged, this, [this] {
        m_cropBar->setVisible(m_doc.isCropping() && !originalShowing());
        update();
    });
    connect(&m_doc, &Document::changed, this, [this] {
        m_open->setVisible(m_doc.displayImage().isNull());
        m_cropBar->setVisible(m_doc.isCropping() && !originalShowing());
        m_levelButton->setChecked(m_doc.isLevelling());
        m_cropHint->setText(m_doc.isLevelling()
                                ? QStringLiteral("Draw a line along something that should be level or upright")
                                : QStringLiteral("Drag a corner or an edge · drag inside to move"));
        layoutCropBar();
        update();
    });
}

void Canvas::setSurround(Surround surround)
{
    m_surround = surround;
    update();
}

bool Canvas::originalShowing() const
{
    return m_doc.showOriginal() && !m_doc.originalShown().isNull();
}

QRect Canvas::pictureRect() const
{
    const QImage &image = m_doc.displayImage();
    if (image.isNull())
        return {};
    const QRectF area = QRectF(rect()).adjusted(kPadding, kPadding, -kPadding, -kPadding);
    double scale = std::min(area.width() / image.width(), area.height() / image.height());
    // at the print's real size, as the screen reports its own (never larger
    // than the window): the display image is the preview's, its pixels the
    // turned frame's
    if (m_doc.printSizeView() && screen()) {
        if (const auto mm = m_doc.printMillimetresPerPixel()) {
            const double screenPerMM = screen()->physicalDotsPerInchX() / 25.4 / devicePixelRatioF();
            const double preview = m_doc.shownImage().isNull() ? 1.0
                : double(image.width()) / m_doc.shownImage().width();
            scale = std::min(scale, *mm * screenPerMM / std::max(preview, 1e-9));
        }
    }
    const QSizeF size(image.width() * scale, image.height() * scale);
    return QRectF(area.center().x() - size.width() / 2, area.center().y() - size.height() / 2, size.width(),
                  size.height())
        .toRect();
}

void Canvas::resizeEvent(QResizeEvent *)
{
    layoutPlaceholder();
    layoutCropBar();
}

void Canvas::layoutCropBar()
{
    m_cropBar->adjustSize();
    m_cropBar->move(width() / 2 - m_cropBar->width() / 2, 8);
}

void Canvas::layoutPlaceholder()
{
    m_open->adjustSize();
    m_open->move(width() / 2 - m_open->width() / 2, height() / 2 + 40);
}

void Canvas::paintEvent(QPaintEvent *)
{
    // for the log: a paint slow enough to make a drag stutter
    struct Timed {
        QElapsedTimer clock;
        Timed() { clock.start(); }
        ~Timed()
        {
            const double ms = double(clock.nsecsElapsed()) / 1e6;
            if (ms > 12)
                flxlog::line("canvas painted in %.1f ms", ms);
        }
    } timed;
    QPainter p(this);
    p.fillRect(rect(), displaycolour::toScreen(surroundColour(m_surround)));
    p.setRenderHint(QPainter::Antialiasing);
    const bool light = m_surround == Surround::White;
    // as the screen is given it (DisplayColour): the print, or its original
    // in its place while that shows
    const bool original = originalShowing();
    const QImage &image = original ? m_doc.originalShown() : m_doc.shownImage();

    if (!image.isNull()) {
        const QRect target = pictureRect();
        // a contact shadow, lighter on a light surround, so the frame reads as an edge
        const int radius = light ? 10 : 18;
        const double strength = light ? 0.22 : 0.5;
        p.setPen(Qt::NoPen);
        // none behind a frame whose levelled corners are empty
        for (int i = image.hasAlphaChannel() ? 0 : radius; i > 0; i -= 2) {
            const double a = strength * (1.0 - double(i) / radius) * 2.0 / radius * 2.5;
            p.setBrush(QColor::fromRgbF(0, 0, 0, std::min(a, 1.0)));
            p.drawRoundedRect(QRectF(target).adjusted(-i * 0.6, -i * 0.6 + 5, i * 0.6, i * 0.6 + 5), i * 0.6, i * 0.6);
        }
        // The frame scaled once to the pixels it fills, with a good filter: the
        // print at the 16 bits it comes in, and rounded to the screen's 8 only
        // then, with dither (ScreenImage), so a dark smooth area keeps its
        // gradient where the scaling has averaged its grain away.
        const qreal dpr = devicePixelRatioF();
        const QSize pixels = (QSizeF(target.size()) * dpr).toSize();
        if (m_scaledKey != image.cacheKey() || m_scaledSize != pixels) {
            m_scaled = QPixmap::fromImage(
                screenimage::dithered(image.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
            m_scaled.setDevicePixelRatio(dpr);
            m_scaledKey = image.cacheKey();
            m_scaledSize = pixels;
        }
        // Under the focus map the picture is drawn in grey: its own colours
        // would hide the map's (orange for what lies in front does not show
        // on an orange fruit, nor blue on a sky).
        const bool grey = !original && !m_doc.isCropping() && focusMapVisible();
        if (grey && (m_greyKey != image.cacheKey() || m_greySize != pixels)) {
            QImage plain = m_scaled.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            for (int y = 0; y < plain.height(); ++y) {
                auto *line = reinterpret_cast<QRgb *>(plain.scanLine(y));
                for (int x = 0; x < plain.width(); ++x) {
                    const int value = qGray(line[x]);
                    line[x] = qRgba(value, value, value, qAlpha(line[x]));
                }
            }
            m_grey = QPixmap::fromImage(plain);
            m_grey.setDevicePixelRatio(dpr);
            m_greyKey = image.cacheKey();
            m_greySize = pixels;
        }
        p.drawPixmap(target.topLeft(), grey ? m_grey : m_scaled);
        if (original) {
            // what is shown, where the crop's bar is while cropping
            QFont font = theme::small();
            font.setWeight(QFont::DemiBold);
            capsule(p, QPointF(width() / 2.0, 8 + QFontMetricsF(font).height() + 10), QStringLiteral("Original"), font,
                    light ? QColor(235, 235, 235, 230) : QColor(40, 40, 40, 220),
                    light ? QColor(40, 40, 40) : QColor(230, 230, 230));
        } else if (m_doc.isCropping()) {
            paintCrop(p);
        } else {
            if (focusMapVisible()) paintFocusMap(p);
            paintMasks(p);
            if (lensGuidesVisible() && !brushShowing()) paintLensGuides(p);
            paintBrush(p);
            paintRangePicks(p);
            paintBlurPoint(p);
        }
        if (m_doc.loupeOn() && !m_doc.isCropping() && !original)
            paintLoupe(p);
    } else {
        // the placeholder
        const QColor ink = light ? QColor(60, 60, 60) : theme::secondary();
        const QColor faint = light ? QColor(130, 130, 130) : theme::tertiary();
        const QPointF c(width() / 2.0, height() / 2.0 - 30);
        p.setPen(QPen(faint, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 21, 21);
        for (int i = 0; i < 6; ++i) {
            const double a = i * kPi / 3;
            p.drawLine(QPointF(c.x() + 21 * std::cos(a), c.y() + 21 * std::sin(a)),
                       QPointF(c.x() + 9 * std::cos(a + 1.1), c.y() + 9 * std::sin(a + 1.1)));
        }
        QFont title = theme::label();
        title.setPixelSize(15);
        title.setWeight(QFont::Medium);
        p.setFont(title);
        p.setPen(ink);
        p.drawText(QRectF(0, c.y() + 30, width(), 22), Qt::AlignCenter, QStringLiteral("Drop a RAW file here"));
        p.setFont(theme::small());
        p.setPen(faint);
        p.drawText(QRectF(0, c.y() + 52, width(), 18), Qt::AlignCenter,
                   QStringLiteral("Nikon NEF, Canon CR3, Sony ARW, Fujifilm RAF, DNG and the other RAW formats"));
    }

    // an error above the status, then the status
    double bottom = height() - 10;
    QStringList parts{m_doc.status()};
    // only once they have taken a while, so stepping through pictures does
    // not make the line jump
    if (m_doc.isBusy() && m_doc.isDecoding())
        parts << QStringLiteral("decoding…");
    else if (m_doc.isRenderingSlowly())
        parts << QStringLiteral("rendering…");
    // some seconds, once per picture (Document::makeDepthMap); the lens blurs
    // by its focus shape alone until the map is there
    if (m_doc.depthMapBeingMade())
        parts << QStringLiteral("making the depth map…");
    capsule(p, QPointF(width() / 2.0, bottom), parts.join(QStringLiteral("   ")), theme::mono(11),
            light ? QColor(235, 235, 235, 230) : QColor(40, 40, 40, 220), light ? QColor(70, 70, 70) : theme::secondary());
    bottom -= 34;
    // the export's progress, a thin bar above the status
    if (m_doc.isExporting() && m_doc.exportFraction() >= 0) {
        const QRectF track(width() / 2.0 - 90, bottom + 4, 180, 4);
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(light ? QColor(0, 0, 0, 40) : QColor(255, 255, 255, 40));
        p.drawRoundedRect(track, 2, 2);
        p.setBrush(theme::accent());
        p.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * m_doc.exportFraction(), track.height())), 2, 2);
        p.restore();
        bottom -= 10;
    }
    if (!m_doc.errorMessage().isEmpty())
        capsule(p, QPointF(width() / 2.0, bottom), m_doc.errorMessage(), theme::small(), QColor(215, 45, 45, 217),
                Qt::white, std::min(width() - 80.0, 760.0));
}

// MARK: - The crop (CropOverlay)

PointD Canvas::frame() const
{
    if (const auto f = m_doc.turnedFrame())
        return *f;
    const QRect r = pictureRect();
    return {double(r.width()), double(r.height())};
}

double Canvas::scale() const
{
    return pictureRect().width() / std::max(frame().x, 1.0);
}

// After a turn, until the turned frame has rendered, the crop is not drawn.
bool Canvas::frameShowing() const
{
    const auto &map = m_doc.displayMap();
    if (!map)
        return false;
    const PointD f = frame();
    return std::abs(map->frame.x - f.x) < 1 && std::abs(map->frame.y - f.y) < 1;
}

QRectF Canvas::view(const RectD &r) const
{
    const QRect picture = pictureRect();
    const double s = scale();
    return QRectF(picture.left() + r.x * s, picture.top() + r.y * s, r.w * s, r.h * s);
}

Canvas::Hit Canvas::hit(QPointF v, const QRectF &r) const
{
    if (m_doc.isLevelling())
        return {Part::Level};
    const double reach = 10;
    const bool nearLeft = std::abs(v.x() - r.left()) < reach, nearRight = std::abs(v.x() - r.right()) < reach;
    const bool nearTop = std::abs(v.y() - r.top()) < reach, nearBottom = std::abs(v.y() - r.bottom()) < reach;
    const bool withinX = v.x() > r.left() - reach && v.x() < r.right() + reach;
    const bool withinY = v.y() > r.top() - reach && v.y() < r.bottom() + reach;
    const int x = nearLeft ? -1 : (nearRight ? 1 : 0), y = nearTop ? -1 : (nearBottom ? 1 : 0);
    if (x != 0 && y != 0 && withinX && withinY)
        return {Part::Corner, x, y};
    if (x != 0 && withinY)
        return {Part::Edge, x, 0};
    if (y != 0 && withinX)
        return {Part::Edge, 0, y};
    if (r.contains(v))
        return {Part::Move};
    return {};
}

void Canvas::paintCrop(QPainter &p)
{
    if (!frameShowing())
        return;
    const QRect picture = pictureRect();
    const QRectF rect = view(m_liveRect.value_or(m_doc.recipe().geometry.cropRect(frame())));
    p.save();
    // everything the crop leaves out, dimmed
    QPainterPath outside;
    outside.addRect(picture);
    outside.addRect(rect);
    outside.setFillRule(Qt::OddEvenFill);
    p.fillPath(outside, QColor(0, 0, 0, 140));
    // the thirds
    p.setPen(QPen(QColor(255, 255, 255, m_drag.part == Part::None ? 56 : 128), 0.5));
    for (int i = 1; i <= 2; ++i) {
        const double x = rect.left() + rect.width() * i / 3, y = rect.top() + rect.height() * i / 3;
        p.drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
        p.drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
    }
    p.setPen(QPen(QColor(255, 255, 255, 230), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect);
    // L-shaped corners and short bars at the middle of each edge, just
    // inside the crop, so they never hide what it leaves out
    const double longSide = std::min({18.0, rect.width() / 3, rect.height() / 3}), thick = 3;
    QPainterPath handles;
    for (const QPointF c : {rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight()}) {
        const double sx = c.x() == rect.left() ? 1 : -1, sy = c.y() == rect.top() ? 1 : -1;
        handles.addRect(QRectF(std::min(c.x(), c.x() + sx * longSide), std::min(c.y(), c.y() + sy * thick),
                               longSide, thick));
        handles.addRect(QRectF(std::min(c.x(), c.x() + sx * thick), std::min(c.y(), c.y() + sy * longSide),
                               thick, longSide));
    }
    const double bar = std::min({16.0, rect.width() / 4, rect.height() / 4});
    handles.addRect(QRectF(rect.center().x() - bar / 2, rect.top(), bar, thick));
    handles.addRect(QRectF(rect.center().x() - bar / 2, rect.bottom() - thick, bar, thick));
    handles.addRect(QRectF(rect.left(), rect.center().y() - bar / 2, thick, bar));
    handles.addRect(QRectF(rect.right() - thick, rect.center().y() - bar / 2, thick, bar));
    handles.setFillRule(Qt::WindingFill);
    p.fillPath(handles.translated(0, 1), QColor(0, 0, 0, 120));
    p.fillPath(handles, Qt::white);
    if (m_drag.part == Part::Level) {
        p.setPen(QPen(theme::accent(), 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(m_dragStart, m_dragNow);
    }
    p.restore();
}

void Canvas::mousePressEvent(QMouseEvent *e)
{
    // the original is only looked at
    if (originalShowing())
        return QWidget::mousePressEvent(e);
    // the loupe, over everything else on the print: held where it was taken,
    // so it moves with the pointer instead of jumping to centre on it
    if (m_doc.loupeOn() && !m_doc.isCropping() && e->button() == Qt::LeftButton && overLoupe(e->position())) {
        m_loupeGrab = e->position() - loupeRect().center();
        m_doc.setLoupeDragging(true);
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    // the brush paints a stroke into the selected brush mask; Alt takes away
    if (brushShowing() && e->button() == Qt::LeftButton) {
        const PointD at = fromView(e->position());
        m_brushLine = {{at.x, at.y}};
        m_brushSubtract = e->modifiers() & Qt::AltModifier;
        m_brushAt = e->position();
        update();
        return;
    }
    // picking a focus mask's blur: the click sets the point its Adaptive blur / deblur takes
    if (m_doc.blurPicking() && !m_doc.isCropping() && e->button() == Qt::LeftButton && !m_doc.displayImage().isNull()) {
        const PointD at = fromView(e->position());
        m_doc.pickBlurPoint(at.x, at.y);
        unsetCursor();
        update();
        return;
    }
    // picking a focus mask's range colour: the click takes the colour there; Shift adds it
    if (m_doc.rangePicking() && !m_doc.isCropping() && e->button() == Qt::LeftButton && !m_doc.displayImage().isNull()) {
        // Alt + click on a picked colour's ring takes that colour out
        if (e->modifiers() & Qt::AltModifier) {
            for (const FocusMask &m : m_doc.recipe().lens.masks) {
                if (m.id != m_doc.selected())
                    continue;
                int nearest = -1;
                double best = 16;
                for (size_t i = 0; i < m.rangeColours.size(); ++i) {
                    const QPointF v = toView({m.rangeColours[i].x, m.rangeColours[i].y});
                    const double d = std::hypot(v.x() - e->position().x(), v.y() - e->position().y());
                    if (d < best) {
                        best = d;
                        nearest = int(i);
                    }
                }
                if (nearest >= 0)
                    m_doc.removeRangeColour(nearest);
            }
            update();
            return;
        }
        const PointD at = fromView(e->position());
        // the print's colour there as the screen shows it, for the swatch
        int shown = -1;
        const QImage &print = m_doc.displayImage();
        const QRect picture = pictureRect();
        if (!print.isNull() && picture.width() > 0 && picture.contains(e->position().toPoint())) {
            const int px = std::clamp(int((e->position().x() - picture.left()) * print.width() / picture.width()), 0,
                                      print.width() - 1);
            const int py = std::clamp(int((e->position().y() - picture.top()) * print.height() / picture.height()), 0,
                                      print.height() - 1);
            shown = int(print.pixel(px, py) & 0xffffff);
        }
        m_doc.pickRangeColour(at.x, at.y, e->modifiers() & Qt::ShiftModifier, shown);
        update();
        return;
    }
    if (!m_doc.isCropping() && e->button() == Qt::LeftButton && !m_doc.displayImage().isNull()) {
        // A selected focus mask's handles come before the focus guides': both
        // lie in the sharp area, and the mask is what is being edited.
        const std::string &chosen = m_doc.selected();
        const auto &focusMasks = m_doc.recipe().lens.masks;
        const bool maskFirst = !chosen.empty() && std::any_of(focusMasks.begin(), focusMasks.end(),
                                                              [&](const FocusMask &m) { return m.id == chosen; });
        auto overHandle = [&] {
            std::vector<PointD> unused;
            if (onTurningLine(e->position(), unused))
                return true;
            for (const PointD &h : selectedHandles()) {
                const QPointF v = toView(h);
                if (std::hypot(v.x() - e->position().x(), v.y() - e->position().y()) < 13.5)
                    return true;
            }
            return false;
        };
        if (lensGuidesVisible() && !(maskFirst && overHandle())) {
            m_lensStartTransform = lensTransform();
            m_lensStartOuter = lensTransform(true);
            m_lensHandle = lensguides::hit(e->position(), m_lensStartTransform, m_lensStartOuter, m_doc.recipe().lens);
            m_lensDrag = LensDrag::Undecided;
        }
        if (m_lensHandle != lensguides::Part::None) {
            m_lensStart = m_doc.recipe().lens;
            m_lensGrab = e->position();
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        // A click on a focus mask's line, point or inside selects it, as its
        // row in the Lens panel does, and can drag that point at once.
        if (!overHandle()) {
            const std::string picked = focusMaskAt(e->position());
            if (!picked.empty() && picked != chosen)
                m_doc.setSelected(picked);
        }
        // the nearest of the selected item's handles, within reach
        const std::vector<PointD> handles = selectedHandles();
        double best = 13.5;
        for (size_t i = 0; i < handles.size(); ++i) {
            const QPointF h = toView(handles[i]);
            const double d = std::hypot(h.x() - e->position().x(), h.y() - e->position().y());
            if (d < best) {
                best = d;
                m_handle = int(i);
            }
        }
        if (m_handle >= 0) {
            m_handleOrigin = handles;
        } else if (std::vector<PointD> turning; onTurningLine(e->position(), turning)) {
            m_handle = 2;
            m_handleOrigin = turning;
        }
        if (m_handle >= 0) {
            m_handleStart = e->position();
            setCursor(Qt::ClosedHandCursor);
            // a focus mask's area shows while it is held
            const auto &masks = m_doc.recipe().lens.masks;
            if (std::any_of(masks.begin(), masks.end(), [&](const FocusMask &m) { return m.id == m_doc.selected(); }))
                m_doc.holdFocusMaskTint(true);
        }
        return;
    }
    if (!m_doc.isCropping() || !frameShowing() || e->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(e);
    const RectD start = m_doc.recipe().geometry.cropRect(frame());
    m_drag = hit(e->position(), view(start));
    m_startRect = start;
    m_dragStart = m_dragNow = e->position();
}

void Canvas::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_brushLine.empty() || brushShowing()) {
        m_brushAt = e->position();
        if (!m_brushLine.empty()) {
            // a point every two screen pixels or so is line enough
            const FocusMaskPoint &last = m_brushLine.back();
            const QPointF was = toView({last.x, last.y});
            if (std::hypot(was.x() - e->position().x(), was.y() - e->position().y()) >= 2) {
                const PointD at = fromView(e->position());
                m_brushLine.push_back({at.x, at.y});
            }
        } else {
            m_brushSubtract = e->modifiers() & Qt::AltModifier;
        }
        setCursor(Qt::BlankCursor);
        update();
        return;
    }
    if (m_lensHandle != lensguides::Part::None) {
        dragLens(e->position(), e->modifiers());
        return;
    }
    if ((m_doc.rangePicking() || m_doc.blurPicking()) && !m_doc.isCropping() && !originalShowing() && m_handle < 0 && m_drag.part == Part::None
        && !m_loupeGrab) {
        setCursor(Qt::CrossCursor);
        return;
    }
    if (originalShowing() && !m_loupeGrab && m_handle < 0 && m_drag.part == Part::None) {
        unsetCursor();
        return;
    }
    if (m_loupeGrab) {
        const QRect target = pictureRect();
        const QPointF at = e->position() - *m_loupeGrab;
        m_doc.moveLoupe(QPointF((at.x() - target.left()) / std::max(target.width(), 1),
                                (at.y() - target.top()) / std::max(target.height(), 1)));
        return;
    }
    if (m_handle >= 0) {
        // the handle moves by the drag, not to the cursor
        const QPointF shift = e->position() - m_handleStart;
        auto dragged = [&](PointD p) { return fromView(toView(p) + shift); };
        // With Shift a gradient stays level or upright on the screen, and an
        // oval's axis too: the dragged point keeps to the nearer of the two
        // lines through the point it is measured from.
        const bool square = e->modifiers() & Qt::ShiftModifier;
        auto squared = [&](PointD p, PointD from) {
            QPointF v = toView(p) + shift;
            const QPointF o = toView(from);
            if (std::abs(v.x() - o.x()) >= std::abs(v.y() - o.y()))
                v.setY(o.y());
            else
                v.setX(o.x());
            return fromView(v);
        };
        // the point a handle is measured from: a gradient's other end, an oval's centre
        auto anchor = [&](MaskShape shape) -> int {
            if (!square)
                return -1;
            if (shape == MaskShape::Gradient && m_handleOrigin.size() == 2)
                return 1 - m_handle;
            if (shape == MaskShape::Oval && m_handle > 0)
                return 0;
            return -1;
        };
        Recipe r = m_doc.recipe();
        const std::string &id = m_doc.selected();
        for (LocalMask &m : r.masks) {
            if (m.id != id || m.points.size() != m_handleOrigin.size())
                continue;
            if (m.shape == MaskShape::Oval && m_handle == 0) {
                // an oval's axes go with its centre, so it moves rather than reshapes
                const PointD moved = dragged(m_handleOrigin[0]);
                for (size_t j = 0; j < m.points.size(); ++j)
                    m.points[j] = {m_handleOrigin[j].x + moved.x - m_handleOrigin[0].x,
                                   m_handleOrigin[j].y + moved.y - m_handleOrigin[0].y};
            } else {
                const int from = anchor(m.shape);
                m.points[size_t(m_handle)] = from >= 0 ? squared(m_handleOrigin[size_t(m_handle)], m_handleOrigin[size_t(from)])
                                                       : dragged(m_handleOrigin[size_t(m_handle)]);
            }
        }
        for (FocusMask &m : r.lens.masks) {
            if (m.id != id)
                continue;
            if (m.shape == int(MaskShape::Gradient) && m.points.size() == 2 && m_handleOrigin.size() >= 2 &&
                (m_handle < 2 || m_handleOrigin.size() == 3)) {
                // A gradient's two points move only across its lines, so a
                // drag never turns it however close together they lie; a drag
                // on its line of full effect (handle 2, the grabbed place)
                // turns both about that line's point, with Shift in steps of 15
                // degrees. The farther out it is grabbed, the finer it turns.
                QPointF a = toView(m_handleOrigin[0]), b = toView(m_handleOrigin[1]);
                const QPointF d = b - a;
                const double length = std::hypot(d.x(), d.y());
                if (m_handle == 2) {
                    // about the line's own point, which stays where it was put
                    const QPointF c = m.inverted ? b : a, from = toView(m_handleOrigin[2]) - c, to = from + shift;
                    double turn = std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x());
                    if (square && length > 1e-6) {
                        const double step = kPi / 12, along = std::atan2(d.y(), d.x()) + turn;
                        turn += std::round(along / step) * step - along;
                    }
                    const double cs = std::cos(turn), sn = std::sin(turn);
                    auto turned = [&](QPointF q) {
                        const QPointF v = q - c;
                        return c + QPointF(v.x() * cs - v.y() * sn, v.x() * sn + v.y() * cs);
                    };
                    a = turned(a);
                    b = turned(b);
                } else if (length > 2) {
                    const QPointF u = d / length;
                    const QPointF across = u * (shift.x() * u.x() + shift.y() * u.y());
                    (m_handle == 0 ? a : b) += across;
                } else {
                    (m_handle == 0 ? a : b) += shift;
                }
                const PointD na = fromView(a), nb = fromView(b);
                m.points[0] = {na.x, na.y};
                m.points[1] = {nb.x, nb.y};
                continue;
            }
            if (m.points.size() != m_handleOrigin.size())
                continue;
            if (m.shape == int(MaskShape::Oval) && m_handle > 0 && square && m_handleOrigin.size() == 3) {
                // Shift on an axis end keeps the oval's ratio: the other axis
                // turns and grows with the dragged one. Ctrl as well keeps the
                // dragged axis level or upright on the screen.
                const QPointF c = toView(m_handleOrigin[0]), from = toView(m_handleOrigin[size_t(m_handle)]) - c;
                const QPointF other = toView(m_handleOrigin[size_t(3 - m_handle)]) - c;
                QPointF to = from + shift;
                if (e->modifiers() & Qt::ControlModifier) {
                    if (std::abs(to.x()) >= std::abs(to.y()))
                        to.setY(0);
                    else
                        to.setX(0);
                }
                const double was = std::hypot(from.x(), from.y()), now = std::hypot(to.x(), to.y());
                if (was > 1e-6 && now > 1e-6) {
                    const double turn = std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x());
                    const double grow = now / was, cs = std::cos(turn) * grow, sn = std::sin(turn) * grow;
                    const PointD a = fromView(c + to);
                    const PointD b = fromView(c + QPointF(other.x() * cs - other.y() * sn, other.x() * sn + other.y() * cs));
                    m.points[size_t(m_handle)] = {a.x, a.y};
                    m.points[size_t(3 - m_handle)] = {b.x, b.y};
                }
                continue;
            }
            if (m.shape == int(MaskShape::Oval) && m_handle == 0) {
                const PointD moved = dragged(m_handleOrigin[0]);
                for (size_t j = 0; j < m.points.size(); ++j)
                    m.points[j] = {m_handleOrigin[j].x + moved.x - m_handleOrigin[0].x,
                                   m_handleOrigin[j].y + moved.y - m_handleOrigin[0].y};
            } else {
                const int from = anchor(MaskShape(m.shape));
                const PointD moved = from >= 0 ? squared(m_handleOrigin[size_t(m_handle)], m_handleOrigin[size_t(from)])
                                               : dragged(m_handleOrigin[size_t(m_handle)]);
                m.points[size_t(m_handle)] = {moved.x, moved.y};
            }
        }
        for (ExposureGradient &g : r.gradients) {
            if (g.id != id || m_handleOrigin.size() != 3)
                continue;
            if (g.isOval()) {
                // the centre carries the oval; an axis end shapes it
                PointD c = m_handleOrigin[0], u = m_handleOrigin[1], v = m_handleOrigin[2];
                if (m_handle == 0) {
                    const PointD moved = dragged(c);
                    const double dx = moved.x - c.x, dy = moved.y - c.y;
                    c = moved;
                    u = {u.x + dx, u.y + dy};
                    v = {v.x + dx, v.y + dy};
                } else if (m_handle == 1) {
                    u = dragged(u);
                } else {
                    v = dragged(v);
                }
                g.ax = c.x;
                g.ay = c.y;
                g.bx = u.x;
                g.by = u.y;
                g.cx = v.x;
                g.cy = v.y;
                continue;
            }
            // the middle handle slides the whole transition
            const PointD a = m_handle == 1 ? m_handleOrigin[0] : dragged(m_handleOrigin[0]);
            const PointD b = m_handle == 0 ? m_handleOrigin[1] : dragged(m_handleOrigin[1]);
            g.ax = a.x;
            g.ay = a.y;
            g.bx = b.x;
            g.by = b.y;
        }
        m_doc.setRecipe(r);
        return;
    }
    if (!m_doc.isCropping()) {
        // over a handle, the cursor says it can be dragged
        bool over = lensGuidesVisible() && !m_doc.displayImage().isNull() &&
                    lensguides::hit(e->position(), lensTransform(), lensTransform(true), m_doc.recipe().lens)
                        != lensguides::Part::None;
        over = over || (m_doc.loupeOn() && overLoupe(e->position()));
        for (const PointD &h : selectedHandles()) {
            const QPointF v = toView(h);
            over = over || std::hypot(v.x() - e->position().x(), v.y() - e->position().y()) < 13.5;
        }
        std::vector<PointD> turning;
        if (!over && onTurningLine(e->position(), turning)) {
            setCursor(Qt::CrossCursor);
            return;
        }
        if (over)
            setCursor(Qt::OpenHandCursor);
        else
            unsetCursor();
        return;
    }
    if (!frameShowing()) {
        unsetCursor();
        return;
    }
    if (m_drag.part == Part::None) {
        // the cursor says what a drag from here does
        const Hit h = hit(e->position(), view(m_doc.recipe().geometry.cropRect(frame())));
        switch (h.part) {
        case Part::Edge: setCursor(h.x != 0 ? Qt::SizeHorCursor : Qt::SizeVerCursor); break;
        case Part::Corner: setCursor(h.x == h.y ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor); break;
        case Part::Move: setCursor(Qt::OpenHandCursor); break;
        case Part::Level: setCursor(Qt::CrossCursor); break;
        case Part::None: unsetCursor(); break;
        }
        return;
    }
    m_dragNow = e->position();
    if (m_drag.part != Part::Level && m_startRect) {
        const double s = scale();
        m_liveRect = dragged(m_drag, *m_startRect, (m_dragNow.x() - m_dragStart.x()) / s,
                             (m_dragNow.y() - m_dragStart.y()) / s);
    }
    update();
}

void Canvas::mouseReleaseEvent(QMouseEvent *e)
{
    if (!m_brushLine.empty() && e->button() == Qt::LeftButton) {
        FocusBrushStroke stroke;
        stroke.points = std::move(m_brushLine);
        m_brushLine.clear();
        stroke.radius = m_doc.brushSize();
        stroke.subtract = m_brushSubtract;
        stroke.smart = m_doc.brushFindsObject();
        stroke.autoMask = !stroke.smart && m_doc.brushAutoMask();
        m_doc.addBrushStroke(m_doc.selected(), std::move(stroke));
        update();
        return;
    }
    if (m_lensHandle != lensguides::Part::None) {
        m_lensHandle = lensguides::Part::None;
        unsetCursor();
        return;
    }
    if (m_loupeGrab) {
        m_loupeGrab.reset();
        m_doc.setLoupeDragging(false);
        setCursor(Qt::OpenHandCursor);
        return;
    }
    if (m_handle >= 0) {
        m_handle = -1;
        m_handleOrigin.clear();
        m_doc.holdFocusMaskTint(false);
        setCursor(Qt::OpenHandCursor);
        return;
    }
    if (m_drag.part == Part::None)
        return QWidget::mouseReleaseEvent(e);
    const Hit drag = m_drag;
    const std::optional<RectD> rect = m_liveRect;
    m_drag = {};
    m_startRect.reset();
    m_liveRect.reset();
    if (drag.part == Part::Level) {
        const QRect picture = pictureRect();
        auto normalised = [&](QPointF v) {
            return PointD{(v.x() - picture.left()) / std::max(picture.width(), 1),
                          (v.y() - picture.top()) / std::max(picture.height(), 1)};
        };
        m_doc.level(normalised(m_dragStart), normalised(e->position()));
        m_doc.setLevelling(false);
    } else if (rect) {
        m_doc.editGeometry([&](FrameGeometry &g, PointD f) { g.setCrop(*rect, f); });
    }
    update();
}

// The crop moved or resized by a drag of (dx, dy) frame pixels, as far as it
// can go inside the picture.
RectD Canvas::dragged(const Hit &h, const RectD &s, double dx, double dy) const
{
    const auto ratio = m_doc.recipe().geometry.ratio(frame());
    const double minimum = std::max(24 / scale(), 8.0);
    auto anchored = [](PointD anchor, int x, int y, double w, double hh) {
        return RectD{x < 0 ? anchor.x - w : anchor.x, y < 0 ? anchor.y - hh : anchor.y, w, hh};
    };
    switch (h.part) {
    case Part::Move: {
        // one axis at a time, so a crop pushed against an edge slides along it
        const RectD across = furthest(s, s.offset(dx, 0));
        return furthest(across, across.offset(0, dy));
    }
    case Part::Corner: {
        // the opposite corner stays put
        const PointD anchor{h.x < 0 ? s.maxX() : s.minX(), h.y < 0 ? s.maxY() : s.minY()};
        double w = std::max(h.x < 0 ? s.maxX() - (s.minX() + dx) : s.maxX() + dx - s.minX(), minimum);
        double hh = std::max(h.y < 0 ? s.maxY() - (s.minY() + dy) : s.maxY() + dy - s.minY(), minimum);
        if (ratio) {
            const double r = *ratio;
            // whichever side the drag moved further sets the size
            if (w / r > hh)
                hh = w / r;
            else
                w = hh * r;
            if (hh < minimum) {
                hh = minimum;
                w = hh * r;
            }
            if (w < minimum) {
                w = minimum;
                hh = w / r;
            }
            return furthest(s, anchored(anchor, h.x, h.y, w, hh));
        }
        // a free corner one side at a time, so it slides along an edge it meets
        const RectD wide = furthest(s, anchored(anchor, h.x, h.y, w, s.h));
        return furthest(wide, anchored(anchor, h.x, h.y, wide.w, hh));
    }
    case Part::Edge: {
        const bool sideways = h.x != 0;     // the left or the right edge, which sets the width
        const double wanted = sideways ? std::max(h.x < 0 ? s.maxX() - (s.minX() + dx) : s.w + dx, minimum)
                                       : std::max(h.y < 0 ? s.maxY() - (s.minY() + dy) : s.h + dy, minimum);
        if (!ratio) {
            const RectD target = sideways ? RectD{h.x < 0 ? s.maxX() - wanted : s.minX(), s.minY(), wanted, s.h}
                                          : RectD{s.minX(), h.y < 0 ? s.maxY() - wanted : s.minY(), s.w, wanted};
            return furthest(s, target);
        }
        // with fixed proportions the other sides follow about the crop's
        // middle, moved as little as keeps it inside the picture
        const double r = *ratio;
        auto fit = [&](double side) -> std::optional<RectD> {
            const PointD size = sideways ? PointD{side, side / r} : PointD{side * r, side};
            return sideways ? place(size, h.x < 0 ? s.maxX() - size.x : s.minX(), true, s.midY() - size.y / 2)
                            : place(size, h.y < 0 ? s.maxY() - size.y : s.minY(), false, s.midX() - size.x / 2);
        };
        if (const auto whole = fit(wanted))
            return *whole;
        // as large as fits between the crop as it was and the size asked for
        double lo = sideways ? s.w : s.h, hi = wanted;
        RectD best = s;
        for (int i = 0; i < 24; ++i) {
            const double mid = (lo + hi) / 2;
            if (const auto rect = fit(mid)) {
                best = *rect;
                lo = mid;
            } else {
                hi = mid;
            }
        }
        return best;
    }
    default:
        return s;
    }
}

// A crop of `size` at `fixed` along one axis, placed along the other as near
// `near` as it can be inside the picture, if it fits anywhere. The picture is
// convex, so the places that fit are one stretch.
std::optional<RectD> Canvas::place(PointD size, double fixed, bool fixedIsX, double near) const
{
    const FrameGeometry &g = m_doc.recipe().geometry;
    const PointD f = frame();
    auto rect = [&](double v) { return fixedIsX ? RectD{fixed, v, size.x, size.y} : RectD{v, fixed, size.x, size.y}; };
    const double span = fixedIsX ? f.y - size.y : f.x - size.x;
    if (span < 0)
        return std::nullopt;
    const double start = std::clamp(near, 0.0, span);
    if (g.contains(rect(start), f))
        return rect(start);
    std::optional<double> inside;
    for (int i = 0; i <= 32; ++i) {
        const double v = span * i / 32;
        if (g.contains(rect(v), f) && (!inside || std::abs(v - start) < std::abs(*inside - start)))
            inside = v;
    }
    if (!inside)
        return std::nullopt;
    double in = *inside, out = start;
    for (int i = 0; i < 24; ++i) {
        const double mid = (in + out) / 2;
        if (g.contains(rect(mid), f))
            in = mid;
        else
            out = mid;
    }
    return rect(in);
}

// As far from `a`, which lies inside the picture, towards `b` as stays inside it.
RectD Canvas::furthest(const RectD &a, const RectD &b) const
{
    const FrameGeometry &g = m_doc.recipe().geometry;
    const PointD f = frame();
    if (g.contains(b, f))
        return b;
    auto between = [&](double t) {
        return RectD{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t};
    };
    double lo = 0, hi = 1;
    for (int i = 0; i < 24; ++i) {
        const double mid = (lo + hi) / 2;
        if (g.contains(between(mid), f))
            lo = mid;
        else
            hi = mid;
    }
    return between(lo);
}

bool Canvas::lensGuidesVisible() const
{
    const auto &l = m_doc.recipe().lens;
    return l.enabled && l.guides && l.usesFocusShape() && !m_doc.maskLinesHidden();
}

// Transform a unit ellipse in lens space through source pixels and the
// existing crop/rotate/preview mapping. Its inverse also drives the handles.
QTransform Canvas::lensTransform(bool outer) const
{
    const auto &l = m_doc.recipe().lens;
    const auto &map = m_doc.displayMap();
    const double w = map ? map->sourceWidth : pictureRect().width();
    const double h = map ? map->sourceHeight : pictureRect().height();
    const double base = std::min(w,h) * l.size / 100 * (outer ? 1 + l.falloff / 100 : 1);
    const double aspect = outer ? l.outerAspect() : l.aspect, angle = outer ? l.outerAngle() : l.angle;
    const double a = base * std::sqrt(aspect), b = base / std::sqrt(aspect);
    const double c = std::cos(angle*kPi/180), s = std::sin(angle*kPi/180);
    const PointD center{l.cx/100, l.cy/100};
    const QPointF origin = toView(center);
    const QPointF x = toView({center.x + a*c/w, center.y + a*s/h}) - origin;
    const QPointF y = toView({center.x - b*s/w, center.y + b*c/h}) - origin;
    return QTransform(x.x(), x.y(), y.x(), y.y(), origin.x(), origin.y());
}

// MARK: - Focus map

bool Canvas::focusMapVisible() const
{
    const auto &l = m_doc.recipe().lens;
    return m_doc.focusMapShown() && l.enabled && l.usesFocusMask();
}

// What the lens keeps sharp, before any blur is drawn: the picture is shown
// in grey, untinted where it is sharp, blue where it lies behind the focus
// and orange in front of it, stronger the further out of focus. Worked out
// as the lens stage does (FocusMap.h), from the focus shape and, with Sharp
// area from the depth map, the picture's depth; in the frame's own shape at a
// reduced size, drawn through where the picture on screen comes from.
void Canvas::paintFocusMap(QPainter &p)
{
    const auto &l = m_doc.recipe().lens;
    const auto &map = m_doc.displayMap();
    const QRect picture = pictureRect();
    const double w = map ? map->sourceWidth : picture.width();
    const double h = map ? map->sourceHeight : picture.height();
    if (w < 1 || h < 1)
        return;
    std::shared_ptr<const DepthMap> depth;
    if (l.sharpFrom == 1)
        depth = depthMapOf(m_doc.filePath());
    const quint64 depthId = depth ? depth->id : 0;
    // the picture's focus masks, as the lens stage takes them (RenderEngine::setupFor)
    const std::shared_ptr<const FocusField> masks = FocusField::of(l.fieldMasks(), int(std::lround(w)), int(std::lround(h)), {},
                                                                    FocusSurround::of(l, std::max(w, h)));
    const quint64 masksId = masks ? masks->id : 0;
    const std::vector<double> key{w, h, l.cx, l.cy, l.size, l.falloff, l.aspect, l.angle, double(l.mode),
                                  double(l.inverted), double(l.falloffLocked), l.falloffAspect, l.falloffAngle,
                                  double(l.falloffMode), l.depthField, l.depthRange, l.signedDefocus, l.field,
                                  double(l.profileId.empty()), double(l.focusShapeOn)};
    if (m_focusMap.isNull() || key != m_focusMapKey || depthId != m_focusMapDepth || masksId != m_focusMapMasks) {
        const double scale = std::min(1.0, 640 / std::max(w, h));
        const int mw = std::max(1, int(std::lround(w * scale))), mh = std::max(1, int(std::lround(h * scale)));
        if (depth && (m_focusPlaneDepth != depthId || m_focusPlaneSize != QSize(mw, mh))) {
            m_focusPlane = depth->plane(mw, mh, 0, 0, mw, mh);
            m_focusPlaneDepth = depthId;
            m_focusPlaneSize = QSize(mw, mh);
        }
        const FocusMap focus(l, w, h, depth ? double(depth->focus(l.cx / 100, l.cy / 100)) : 0.0, masks.get());
        QImage image(mw, mh, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < mh; ++y) {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < mw; ++x) {
                const double inverse = depth ? m_focusPlane[size_t(y) * mw + x] / 65535.0 : 0.0;
                const double s = focus.at((x + 0.5) / mw, (y + 0.5) / mh, inverse);
                // a little defocus already shows: the tint grows with its root
                const double a = 0.7 * std::sqrt(std::abs(s));
                const double r = s < 0 ? 40 : 255, g = s < 0 ? 120 : 140, b = s < 0 ? 255 : 30;
                line[x] = qRgba(int(r * a), int(g * a), int(b * a), int(255 * a));
            }
        }
        m_focusMap = image;
        m_focusMapKey = key;
        m_focusMapDepth = depthId;
        m_focusMapMasks = masksId;
    }
    // the frame's unit square on the canvas, through the crop and the turns
    const QPointF origin = toView({0, 0});
    const QPointF x = toView({1, 0}) - origin, y = toView({0, 1}) - origin;
    p.save();
    p.setClipRect(picture);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setTransform(QTransform(x.x(), x.y(), y.x(), y.y(), origin.x(), origin.y()), true);
    p.drawImage(QRectF(0, 0, 1, 1), m_focusMap);
    p.restore();
    const bool light = m_surround == Surround::White;
    QFont font = theme::small();
    font.setWeight(QFont::DemiBold);
    capsule(p, QPointF(width() / 2.0, 8 + QFontMetricsF(font).height() + 10),
            depth ? QStringLiteral("Focus map   grey: sharp   blue: behind the focus   orange: in front of it")
                  : QStringLiteral("Focus map   grey: sharp   tinted: blurred, stronger with more blur"),
            font, light ? QColor(235, 235, 235, 230) : QColor(40, 40, 40, 220),
            light ? QColor(40, 40, 40) : QColor(230, 230, 230));
}

void Canvas::paintLensGuides(QPainter &p)
{
    const auto &l = m_doc.recipe().lens;
    const QTransform inner = lensTransform(), outer = lensTransform(true);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor guide(246,187,69,205);
    p.setPen(QPen(guide, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(lensguides::outline(inner, l.mode == 0));
    // an unlocked fall-off, its own shape, dashed
    QPen outerPen(guide, 1.4);
    if (!l.falloffLocked) outerPen.setDashPattern({5, 3});
    p.setPen(outerPen);
    p.drawPath(lensguides::outline(outer, l.outerMode() == 0));

    p.setPen(QPen(guide, 1.4));
    p.setBrush(QColor(245,184,68));
    p.drawEllipse(inner.map(QPointF()), 4, 4);
    for (const auto &[t, elliptical] : {std::pair{inner, l.mode == 0}, std::pair{outer, l.outerMode() == 0}}) {
        for (double side : {-1.0, 1.0}) {
            if (elliptical) p.drawEllipse(t.map(QPointF(side, 0)), 4, 4);
            p.drawEllipse(t.map(QPointF(0, side)), 4, 4);
        }
    }
    p.restore();
}

void Canvas::dragLens(QPointF at, Qt::KeyboardModifiers modifiers)
{
    Recipe r = m_doc.recipe();
    auto &l = r.lens;
    const QPointF centre = m_lensStartTransform.map(QPointF());
    if (m_lensHandle == lensguides::Part::Center) {
        const PointD c = fromView(centre + (at - m_lensGrab));
        l.cx = std::clamp(100 * c.x, 0.0, 100.0);
        l.cy = std::clamp(100 * c.y, 0.0, 100.0);
        m_doc.setRecipe(r);
        return;
    }
    if (lensguides::isDot(m_lensHandle) && m_lensDrag == LensDrag::Undecided) {
        // Toward or away from the centre resizes at once; along the shape
        // turns it only past rotateAfter, so a resize that wanders sideways
        // never turns it.
        const QPointF out = m_lensGrab - centre, moved = at - m_lensGrab;
        const double length = std::hypot(out.x(), out.y());
        if (length < 1)
            return;
        const double radial = (moved.x() * out.x() + moved.y() * out.y()) / length;
        const double along = (out.x() * moved.y() - out.y() * moved.x()) / length;
        if (std::abs(along) >= lensguides::rotateAfter && std::abs(along) > 1.5 * std::abs(radial)) {
            m_lensDrag = LensDrag::Rotate;
            m_lensRotateFrom = std::atan2(at.y() - centre.y(), at.x() - centre.x());
        } else if (std::abs(radial) >= lensguides::resizeAfter && std::abs(radial) >= std::abs(along)) {
            m_lensDrag = LensDrag::Resize;
        } else {
            return;
        }
    }
    if (m_lensDrag == LensDrag::Rotate) {
        // the shape follows the pointer around the centre from where turning
        // began, so it never jumps; a mirrored view turns the other way
        double turned = (std::atan2(at.y() - centre.y(), at.x() - centre.x()) - m_lensRotateFrom) * 180 / kPi;
        if (m_lensStartTransform.determinant() < 0) turned = -turned;
        double LensSimulation::*angle = lensguides::rotated(m_lensHandle, m_lensStart);
        double next = lensguides::wrapDegrees(m_lensStart.*angle + turned);
        if (modifiers & Qt::ShiftModifier) next = lensguides::wrapDegrees(15 * std::round(next / 15));
        l.*angle = next;
        l.preset = 8;
    } else {
        const QTransform inverse = (lensguides::isFalloff(m_lensHandle) ? m_lensStartOuter : m_lensStartTransform).inverted();
        lensguides::resize(l, m_lensStart, m_lensHandle, inverse.map(m_lensGrab), inverse.map(at));
    }
    m_doc.setRecipe(r);
}

// MARK: - Masks and gradients (MaskOverlay)

// Points belong to the frame, not the print: on a turned, levelled or cropped
// print they are drawn through where the image on screen comes from.
QPointF Canvas::toView(PointD p) const
{
    const QRect picture = pictureRect();
    const auto &map = m_doc.displayMap();
    if (!map || map->isIdentity)
        return QPointF(picture.left() + p.x * picture.width(), picture.top() + p.y * picture.height());
    const PointD o = map->outputPoint(p);
    return QPointF(picture.left() + o.x / map->outputWidth() * picture.width(),
                   picture.top() + o.y / map->outputHeight() * picture.height());
}

PointD Canvas::fromView(QPointF v) const
{
    const QRect picture = pictureRect();
    PointD n{(v.x() - picture.left()) / std::max(picture.width(), 1),
             (v.y() - picture.top()) / std::max(picture.height(), 1)};
    const auto &map = m_doc.displayMap();
    if (map && !map->isIdentity)
        n = map->normalisedSource({n.x * map->outputWidth(), n.y * map->outputHeight()});
    return {std::clamp(n.x, -0.5, 1.5), std::clamp(n.y, -0.5, 1.5)};
}

// The selected mask's points, or the selected gradient's two and the one
// between them; `kinds` 1 for a handle that moves the whole (an oval's
// centre, a gradient's middle).
std::vector<PointD> Canvas::selectedHandles(std::vector<int> *kinds) const
{
    const std::string &id = m_doc.selected();
    if (id.empty() || m_doc.maskLinesHidden())
        return {};
    for (const LocalMask &m : m_doc.recipe().masks) {
        if (m.id == id && m.enabled) {
            if (kinds)
                for (size_t i = 0; i < m.points.size(); ++i)
                    kinds->push_back(m.shape == MaskShape::Oval && i == 0 ? 1 : 0);
            return m.points;
        }
    }
    // a focus mask's, while the lens has a focus shape for it to act on
    const LensSimulation &lens = m_doc.recipe().lens;
    if (lens.enabled && lens.usesFocusMask()) {
        for (const FocusMask &m : lens.masks) {
            if (m.id == id && m.enabled) {
                std::vector<PointD> points;
                for (size_t i = 0; i < m.points.size(); ++i) {
                    points.push_back({m.points[i].x, m.points[i].y});
                    if (kinds)
                        kinds->push_back(m.shape == int(MaskShape::Oval) && i == 0 ? 1 : 0);
                }
                return points;
            }
        }
    }
    for (const ExposureGradient &g : m_doc.recipe().gradients) {
        if (g.id == id && g.enabled && g.isOval() && g.points >= 3) {
            // the centre carries the oval; each axis end shapes it
            if (kinds)
                *kinds = {1, 0, 0};
            return {{g.ax, g.ay}, {g.bx, g.by}, {g.cx, g.cy}};
        }
        if (g.id == id && g.enabled && !g.isOval() && g.points >= 2) {
            if (kinds)
                *kinds = {0, 0, 1};
            return {{g.ax, g.ay}, {g.bx, g.by}, {(g.ax + g.bx) / 2, (g.ay + g.by) / 2}};
        }
    }
    return {};
}

namespace {

// A gradient's card edge through `at`, perpendicular to its handles, right across.
QPainterPath acrossLine(QPointF a, QPointF b, QPointF at, double reach)
{
    const QPointF d = b - a;
    const double length = std::max(std::hypot(d.x(), d.y()), 1.0);
    const QPointF n(-d.y() / length, d.x() / length);
    QPainterPath path;
    path.moveTo(at - n * reach);
    path.lineTo(at + n * reach);
    return path;
}

// A mask's outline from its points on the canvas: a darkroom mask's and a
// focus mask's alike.
QPainterPath maskOutline(MaskShape shape, const std::vector<QPointF> &pts, double reach)
{
    QPainterPath path;
    if (shape == MaskShape::Polygon && pts.size() >= 3) {
        path.moveTo(pts[0]);
        for (size_t i = 1; i < pts.size(); ++i)
            path.lineTo(pts[i]);
        path.closeSubpath();
    } else if (shape == MaskShape::Oval && pts.size() >= 3) {
        const QPointF c = pts[0], u = pts[1] - c, v = pts[2] - c;
        for (int i = 0; i <= 64; ++i) {
            const double t = 2 * kPi * i / 64;
            const QPointF q = c + u * std::cos(t) + v * std::sin(t);
            if (i == 0)
                path.moveTo(q);
            else
                path.lineTo(q);
        }
    } else if (shape == MaskShape::Gradient && pts.size() >= 2) {
        path.addPath(acrossLine(pts[0], pts[1], pts[0], reach));
        path.addPath(acrossLine(pts[0], pts[1], pts[1], reach));
        path.moveTo(pts[0]);
        path.lineTo(pts[1]);
    }
    return path;
}

// Short ticks on a focus mask's line, on the side where the mask acts: a
// gradient's side of full effect, an outline's inside, or its outside when
// the mask is inverted.
QPainterPath maskTicks(const FocusMask &m, const std::vector<QPointF> &pts, double reach, const QRectF &within)
{
    QPainterPath path;
    auto tick = [&](QPointF at, QPointF toward) {
        const double length = std::hypot(toward.x(), toward.y());
        if (length < 1e-6 || !within.contains(at))
            return;
        path.moveTo(at + toward / length * 2.5);
        path.lineTo(at + toward / length * 7);
    };
    if (m.shape == int(MaskShape::Gradient) && pts.size() >= 2) {
        const QPointF full = m.inverted ? pts[1] : pts[0], none = m.inverted ? pts[0] : pts[1];
        const QPointF d = full - none;
        const double length = std::max(std::hypot(d.x(), d.y()), 1.0);
        const QPointF n(-d.y() / length, d.x() / length);
        for (double along = 14; along <= reach; along += 28) {
            tick(full + n * along, d);
            tick(full - n * along, d);
        }
    } else if (m.shape == int(MaskShape::Oval) && pts.size() >= 3) {
        const QPointF c = pts[0], u = pts[1] - c, v = pts[2] - c;
        for (int i = 0; i < 16; ++i) {
            const double t = 2 * kPi * (i + 0.5) / 16;
            const QPointF q = c + u * std::cos(t) + v * std::sin(t);
            tick(q, m.inverted ? q - c : c - q);
        }
    } else if (m.shape == int(MaskShape::Polygon) && pts.size() >= 3) {
        double area = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const QPointF a = pts[i], b = pts[(i + 1) % pts.size()];
            area += a.x() * b.y() - b.x() * a.y();
        }
        const double side = (area >= 0) == !m.inverted ? 1 : -1;
        for (size_t i = 0; i < pts.size(); ++i) {
            const QPointF a = pts[i], b = pts[(i + 1) % pts.size()], e = b - a;
            tick((a + b) / 2, QPointF(-e.y(), e.x()) * side);
        }
    }
    return path;
}

} // namespace

// Whether `at` lies on the selected focus gradient's line of full effect,
// away from its point: a drag there turns the gradient about that point.
// `origin` gets its two points and the grabbed place, as a drag's handles.
bool Canvas::onTurningLine(QPointF at, std::vector<PointD> &origin) const
{
    const LensSimulation &lens = m_doc.recipe().lens;
    if (!lens.enabled || !lens.usesFocusMask() || m_doc.maskLinesHidden())
        return false;
    for (const FocusMask &m : lens.masks) {
        if (m.id != m_doc.selected() || !m.enabled || m.shape != int(MaskShape::Gradient) || m.points.size() != 2)
            continue;
        const QPointF a = toView({m.points[0].x, m.points[0].y}), b = toView({m.points[1].x, m.points[1].y});
        const QPointF d = b - a, full = m.inverted ? b : a, v = at - full;
        const double length = std::hypot(d.x(), d.y());
        if (length < 1e-6)
            return false;
        // across the gradient, from its full line; and along that line
        const double off = std::abs(v.x() * d.x() + v.y() * d.y()) / length;
        const double along = std::abs(v.x() * d.y() - v.y() * d.x()) / length;
        if (off > 6 || along < 13.5 || !QRectF(pictureRect()).contains(at))
            return false;
        origin = {{m.points[0].x, m.points[0].y}, {m.points[1].x, m.points[1].y}, fromView(at)};
        return true;
    }
    return false;
}

// The focus mask under a point of the canvas: the selected one if it lies
// there, else the last in the list, which acts over the others.
std::string Canvas::focusMaskAt(QPointF at) const
{
    const LensSimulation &lens = m_doc.recipe().lens;
    if (!lens.enabled || !lens.usesFocusMask() || m_doc.maskLinesHidden() || m_doc.displayImage().isNull())
        return {};
    const QRect picture = pictureRect();
    const double reach = std::max(picture.width(), picture.height()) * 2;
    std::string found;
    for (const FocusMask &m : lens.masks) {
        if ((!m.enabled && m.id != m_doc.selected()) || m.points.empty())
            continue;
        std::vector<QPointF> pts;
        for (const FocusMaskPoint &q : m.points)
            pts.push_back(toView({q.x, q.y}));
        const QPainterPath outline = maskOutline(MaskShape(m.shape), pts, reach);
        QPainterPathStroker near;
        near.setWidth(18);
        bool hit = near.createStroke(outline).contains(at) ||
                   (m.shape != int(MaskShape::Gradient) && outline.contains(at));
        for (const QPointF &q : pts)
            hit = hit || std::hypot(q.x() - at.x(), q.y() - at.y()) < 13.5;
        if (!hit)
            continue;
        if (m.id == m_doc.selected())
            return m.id;
        found = m.id;
    }
    return found;
}

// A right click on a focus mask: the mask is selected, so that its lines
// show which one the menu is about, and the menu holds what its row in the
// Lens panel does.
void Canvas::contextMenuEvent(QContextMenuEvent *e)
{
    if (originalShowing() || m_doc.isCropping())
        return QWidget::contextMenuEvent(e);
    const std::string id = focusMaskAt(e->pos());
    if (id.empty())
        return QWidget::contextMenuEvent(e);
    m_doc.setSelected(id);
    FocusMask mask;
    for (const FocusMask &m : m_doc.recipe().lens.masks)
        if (m.id == id)
            mask = m;
    QMenu menu(this);
    auto check = [&](const QString &text, bool on) {
        QAction *action = menu.addAction(text);
        action->setCheckable(true);
        action->setChecked(on);
        return action;
    };
    QAction *select = menu.addAction(QStringLiteral("Select Mask in Panel"));
    menu.addSeparator();
    QAction *enabled = check(QStringLiteral("Mask On"), mask.enabled);
    QAction *invert = check(QStringLiteral("Invert"), mask.inverted);
    menu.addSeparator();
    QAction *duplicate = menu.addAction(QStringLiteral("Duplicate Focus Mask"));
    QAction *duplicateInverted = menu.addAction(QStringLiteral("Duplicate and Invert"));
    menu.addSeparator();
    QAction *remove = menu.addAction(QStringLiteral("Delete Focus Mask"));
    m_doc.holdFocusMaskTint(true);
    const QAction *chosen = menu.exec(e->globalPos());
    m_doc.holdFocusMaskTint(false);
    if (!chosen)
        return;
    if (chosen == remove) {
        m_doc.removeFocusMask(id);
        return;
    }
    if (chosen == duplicate || chosen == duplicateInverted) {
        m_doc.duplicateFocusMask(id, chosen == duplicateInverted);
        return;
    }
    if (chosen == select) {
        m_doc.revealFocusMask(id);
        return;
    }
    Recipe r = m_doc.recipe();
    for (FocusMask &m : r.lens.masks) {
        if (m.id != id)
            continue;
        if (chosen == enabled)
            m.enabled = !m.enabled;
        else if (chosen == invert)
            m.inverted = !m.inverted;
    }
    m_doc.setRecipe(r);
}

// The selected focus mask's area, faintly tinted, so that it shows where the
// mask acts without reading its lines: white where it deblurs, red where it
// blurs, grey while it is at the neutral middle. A gradient's tint runs from
// its full-effect line (and all behind it) to nothing at its other line; an
// outline's fills its inside, or its outside when inverted. The feather is
// left out: the focus map (F) shows the result itself.
// Whether the print is mostly light where `inside` holds: its mean
// brightness over a grid of points there is above 60 %. A white tint does
// not show on a light area: there deblurring is tinted black.
bool Canvas::lightUnder(const std::function<bool(QPointF)> &inside) const
{
    const QImage &image = m_doc.displayImage();
    const QRect picture = pictureRect();
    if (image.isNull() || picture.isEmpty())
        return false;
    double sum = 0;
    int count = 0;
    constexpr int steps = 40;
    for (int j = 0; j < steps; ++j) {
        for (int i = 0; i < steps; ++i) {
            const QPointF v(picture.left() + (i + 0.5) * picture.width() / steps,
                            picture.top() + (j + 0.5) * picture.height() / steps);
            if (!inside(v))
                continue;
            const int x = std::clamp(int((v.x() - picture.left()) * image.width() / picture.width()), 0, image.width() - 1);
            const int y = std::clamp(int((v.y() - picture.top()) * image.height() / picture.height()), 0, image.height() - 1);
            const QRgb c = image.pixel(x, y);
            sum += (0.2126 * qRed(c) + 0.7152 * qGreen(c) + 0.0722 * qBlue(c)) / 255;
            ++count;
        }
    }
    return count > 0 && sum / count > 0.6;
}

void Canvas::tintFocusMask(QPainter &p, const FocusMask &m, const std::vector<QPointF> &pts, const QRect &picture,
                           double reach)
{
    const double a = std::clamp(std::abs(m.amount) / 100, 0.0, 1.0);
    QColor tint = m.amount < 0 ? QColor(255, 255, 255) : m.amount > 0 ? QColor(230, 40, 40) : QColor(200, 200, 200);
    if (m.amount < 0 && m_doc.deblurTint() != 0) {
        tint = m_doc.deblurTint() == 2 ? QColor(0, 0, 0) : m_doc.deblurTint() == 3 ? m_doc.deblurTintColour()
                                                                                   : QColor(255, 255, 255);
    } else if (m.amount < 0) {
        bool light = false;
        if (m.shape == int(MaskShape::Gradient) && pts.size() >= 2) {
            // the side where it acts in full, up to the middle between its lines
            const QPointF full = m.inverted ? pts[1] : pts[0], none = m.inverted ? pts[0] : pts[1];
            const QPointF d = none - full;
            const double length2 = std::max(d.x() * d.x() + d.y() * d.y(), 1e-9);
            light = lightUnder([&](QPointF v) {
                return ((v.x() - full.x()) * d.x() + (v.y() - full.y()) * d.y()) / length2 < 0.5;
            });
        } else if (pts.size() >= 3) {
            const QPainterPath inside = maskOutline(MaskShape(m.shape), pts, reach);
            light = lightUnder([&](QPointF v) { return inside.contains(v) != m.inverted; });
        }
        if (light)
            tint = QColor(0, 0, 0);
    }
    tint.setAlpha(int(std::lround(28 + 42 * a)));
    p.save();
    p.setPen(Qt::NoPen);
    if (m.shape == int(MaskShape::Gradient) && pts.size() >= 2) {
        const QPointF full = m.inverted ? pts[1] : pts[0], none = m.inverted ? pts[0] : pts[1];
        QLinearGradient ramp(full, none);
        QColor clear = tint;
        clear.setAlpha(0);
        ramp.setColorAt(0, tint);
        ramp.setColorAt(1, clear);
        ramp.setSpread(QGradient::PadSpread);
        p.setBrush(ramp);
        p.drawRect(picture);
    } else if (pts.size() >= 3) {
        QPainterPath inside = maskOutline(MaskShape(m.shape), pts, reach);
        QPainterPath area = inside;
        if (m.inverted) {
            area = QPainterPath();
            area.addRect(QRectF(picture));
            area = area.subtracted(inside);
        }
        p.setBrush(tint);
        p.drawPath(area);
    }
    p.restore();
}

void Canvas::paintMasks(QPainter &p)
{
    const Recipe &r = m_doc.recipe();
    // hidden, to see the print without them: they still act
    const bool focusMasks = r.lens.enabled && r.lens.usesFocusMask() && !r.lens.masks.empty();
    if ((r.masks.empty() && r.gradients.empty() && !focusMasks) || m_doc.maskLinesHidden())
        return;
    const bool light = m_surround == Surround::White;
    const QRect picture = pictureRect();
    const double reach = std::max(picture.width(), picture.height()) * 2;
    const std::string &selected = m_doc.selected();
    auto colour = [&](bool isSelected) {
        return isSelected ? theme::accent() : light ? QColor(0, 0, 0, 115) : QColor(255, 255, 255, 115);
    };
    auto stroke = [&](const QPainterPath &path, bool isSelected, bool dashed) {
        // a soft dark (or light) edge first, so the line reads on any picture
        QPen halo(light ? QColor(255, 255, 255, 120) : QColor(0, 0, 0, 120), isSelected ? 3 : 2.5);
        if (dashed)
            halo.setDashPattern({4 / 2.5, 3 / 2.5});
        p.strokePath(path, halo);
        QPen pen(colour(isSelected), isSelected ? 1.5 : 1);
        if (dashed)
            pen.setDashPattern(isSelected ? QList<qreal>{4 / 1.5, 3 / 1.5} : QList<qreal>{4, 3});
        p.strokePath(path, pen);
    };
    // the two card edges of a gradient, perpendicular to its handles, right across
    auto across = [&](QPointF a, QPointF b, QPointF at) { return acrossLine(a, b, at, reach); };
    p.save();
    p.setClipRect(picture);
    p.setRenderHint(QPainter::Antialiasing);
    auto outline = [&](MaskShape shape, const std::vector<QPointF> &pts) { return maskOutline(shape, pts, reach); };
    for (const LocalMask &m : r.masks) {
        if (!m.enabled || m.points.empty())
            continue;
        std::vector<QPointF> pts;
        for (const PointD &q : m.points)
            pts.push_back(toView(q));
        // a dodge dashed, a burn solid
        stroke(outline(m.shape, pts), m.id == selected, m.stops < 0);
    }
    if (focusMasks) {
        for (const FocusMask &m : r.lens.masks) {
            // a mask turned off shows only while selected, faintly, so its menu can turn it on again
            if ((!m.enabled && m.id != selected) || m.points.empty())
                continue;
            p.setOpacity(m.enabled ? 1.0 : 0.45);
            std::vector<QPointF> pts;
            for (const FocusMaskPoint &q : m.points)
                pts.push_back(toView({q.x, q.y}));
            // a mask with a range is tinted where its range keeps it, by paintBrush's map
            if (m.id == selected && m_doc.focusMaskTinted() && !rangeShown(m))
                tintFocusMask(p, m, pts, picture, reach);
            if (m.shape == int(MaskShape::Gradient) && pts.size() >= 2) {
                // solid where the mask acts in full, dashed where it has faded out
                const QPointF full = m.inverted ? pts[1] : pts[0], none = m.inverted ? pts[0] : pts[1];
                QPainterPath solid = across(pts[0], pts[1], full);
                solid.moveTo(pts[0]);
                solid.lineTo(pts[1]);
                stroke(solid, m.id == selected, false);
                stroke(across(pts[0], pts[1], none), m.id == selected, true);
            } else {
                stroke(outline(MaskShape(m.shape), pts), m.id == selected, false);
            }
            // the ticks stand on the side where the mask acts
            stroke(maskTicks(m, pts, reach, QRectF(picture)), m.id == selected, false);
        }
        p.setOpacity(1.0);
    }
    for (const ExposureGradient &g : r.gradients) {
        if (!g.enabled || g.points < (g.isOval() ? 3 : 2))
            continue;
        if (g.isOval()) {
            // the oval itself, where its compensation has faded out, and the
            // oval shrunk by its feather, inside which it is full; swapped when
            // it acts outside. Each sample through toView, so a turned or
            // levelled print draws it where the frame's pixels went.
            auto ellipse = [&](double scale) {
                QPainterPath path;
                for (int i = 0; i <= 96; ++i) {
                    const double t = 2 * kPi * i / 96;
                    const QPointF q = toView({g.ax + scale * ((g.bx - g.ax) * std::cos(t) + (g.cx - g.ax) * std::sin(t)),
                                              g.ay + scale * ((g.by - g.ay) * std::cos(t) + (g.cy - g.ay) * std::sin(t))});
                    if (i == 0)
                        path.moveTo(q);
                    else
                        path.lineTo(q);
                }
                return path;
            };
            const QPainterPath outer = ellipse(1), inner = ellipse(1 - std::clamp(g.featherAmount(), 0.0, 1.0));
            stroke(g.isInverted() ? outer : inner, g.id == selected, false);
            stroke(g.isInverted() ? inner : outer, g.id == selected, true);
            continue;
        }
        const QPointF a = toView({g.ax, g.ay}), b = toView({g.bx, g.by});
        // solid where the compensation is full, dashed where it has faded out
        QPainterPath full = across(a, b, a);
        full.moveTo(a);
        full.lineTo(b);
        stroke(full, g.id == selected, false);
        stroke(across(a, b, b), g.id == selected, true);
    }
    p.setClipping(false);
    std::vector<int> kinds;
    const std::vector<PointD> handles = selectedHandles(&kinds);
    for (size_t i = 0; i < handles.size(); ++i) {
        const bool whole = kinds[i] == 1;
        const double radius = whole ? 5.5 : 4.5;
        p.setPen(QPen(whole ? theme::accent() : Qt::white, 1.4));
        p.setBrush(whole ? QColor(Qt::white) : theme::accent());
        p.drawEllipse(toView(handles[i]), radius, radius);
    }
    p.restore();
}

// MARK: - The loupe

QRectF Canvas::loupeRect() const
{
    const QRect target = pictureRect();
    const QPointF c(target.left() + m_doc.loupeCentre().x() * target.width(),
                    target.top() + m_doc.loupeCentre().y() * target.height());
    return {c.x() - kLoupe / 2, c.y() - kLoupe / 2, kLoupe, kLoupe};
}

double Canvas::fittedZoom() const
{
    const QImage &shown = m_doc.shownImage();
    if (shown.isNull())
        return 0;
    return pictureRect().width() * devicePixelRatioF() / (shown.width() * m_doc.previewToFull());
}

bool Canvas::overLoupe(QPointF at) const
{
    const QPointF d = at - loupeRect().center();
    return d.x() * d.x() + d.y() * d.y() <= kLoupe * kLoupe / 4;
}

// The wheel over the loupe steps its magnification: up for more, as 4x to 8x.
void Canvas::wheelEvent(QWheelEvent *e)
{
    // Ctrl + wheel sizes the brush, a tenth a notch
    if (brushShowing() && (e->modifiers() & Qt::ControlModifier)) {
        m_doc.setBrushSize(m_doc.brushSize() * std::pow(1.1, e->angleDelta().y() / 120.0));
        update();
        e->accept();
        return;
    }
    if (!m_doc.loupeOn() || m_doc.isCropping() || originalShowing() || !overLoupe(e->position()))
        return QWidget::wheelEvent(e);
    m_loupeWheel += e->angleDelta().y();
    const loupe::Scale scale{fittedZoom()};
    while (std::abs(m_loupeWheel) >= 120) {
        const bool up = m_loupeWheel > 0;
        m_loupeWheel -= up ? 120 : -120;
        m_doc.setLoupeMagnification(loupe::next(scale, m_doc.loupeMagnification(), up, loupe::vocabulary()));
    }
    e->accept();
}

namespace {

// `image` drawn so that its pixel (0, 0) lands at `corner` and each of its
// pixels takes `zoom` pixels of the screen: one to one where zoom is 1,
// averaged down into `cache` where it is under 1, filtered up where over.
// The print comes at 16 bits (ScreenImage) and is rounded to the screen's 8
// here, after the scaling, with dither.
void drawZoomed(QPainter &p, const QImage &image, QPointF corner, double zoom, qreal dpr, QImage &cache, qint64 &key,
                QSize &size)
{
    if (image.isNull())
        return;
    const bool deep = screenimage::isDeep(image);
    // whole pixels of the screen, so none is filtered (nor a dither blurred)
    const QPointF whole(std::round(corner.x() * dpr) / dpr, std::round(corner.y() * dpr) / dpr);
    if (zoom < 1 + 1e-6) {
        const bool same = std::abs(zoom - 1) < 1e-6;
        const QSize wanted = same ? image.size()
                                  : QSize(std::max(1, int(std::lround(image.width() * zoom))),
                                          std::max(1, int(std::lround(image.height() * zoom))));
        if (same && !deep) {
            QImage one = image;
            one.setDevicePixelRatio(dpr);
            p.drawImage(whole, one);
            return;
        }
        if (key != image.cacheKey() || size != wanted) {
            cache = screenimage::dithered(
                same ? image : image.scaled(wanted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            cache.setDevicePixelRatio(dpr);
            key = image.cacheKey();
            size = wanted;
        }
        p.drawImage(same || deep ? whole : corner, cache);
        return;
    }
    if (deep) {
        // only what the painter's clip shows of it (the loupe's circle), in the
        // screen's pixels: blended between the print's pixels at 16 bits
        const QPointF origin = corner * dpr;
        const QRectF covered(origin, QSizeF(image.width(), image.height()) * zoom);
        const QRectF clip = p.hasClipping() ? p.clipBoundingRect() : QRectF(p.window());
        const QRectF seen = QRectF(clip.topLeft() * dpr, clip.size() * dpr).adjusted(-1, -1, 1, 1) & covered;
        const QRect device = QRectF(QPointF(std::floor(seen.left()), std::floor(seen.top())),
                                    QPointF(std::ceil(seen.right()), std::ceil(seen.bottom()))).toRect()
                             & QRect(QPoint(int(std::lround(covered.left())), int(std::lround(covered.top()))),
                                     QPoint(int(std::lround(covered.right())) - 1, int(std::lround(covered.bottom())) - 1));
        if (device.isEmpty())
            return;
        QImage part = screenimage::magnified(image, origin, zoom, device);
        part.setDevicePixelRatio(dpr);
        p.drawImage(QPointF(device.topLeft()) / dpr, part);
        return;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(corner, QSizeF(image.width(), image.height()) * (zoom / dpr)), image);
}

} // namespace

// A round loupe over the print, at a loupe's magnification of the print as
// the window fits it (Loupe.h): 8x shows it 8 times as large. Where
// that needs few enough pixels of the full-size print, they are printed as
// the export prints them and scaled to the zoom; further out, where a part
// would be too large to print at each move, the preview's print is scaled
// instead, as it is under the loupe meanwhile.
void Canvas::paintLoupe(QPainter &p)
{
    const qreal dpr = devicePixelRatioF();
    const QRectF square = loupeRect();
    const QPointF centre = square.center();
    const loupe::Scale scale{fittedZoom()};
    const Vocabulary vocabulary = loupe::vocabulary();
    const double magnification = loupe::effective(scale, m_doc.loupeMagnification(), vocabulary);
    // screen pixels per pixel of the full-size print
    const double zoom = scale.valid() ? scale.zoom(magnification) : 1;
    // the full-size print's pixels under the loupe, printed where few enough
    // a side (1024 at most, fewer where a lens and wide glows will not fit)
    const int side = int(std::ceil(kLoupe * dpr / zoom)) + 2;
    const bool printed = side <= m_doc.loupeMostPrinted();
    m_doc.setLoupeSize(printed ? QSize(side, side) : QSize());

    p.save();
    for (int i = 8; i > 0; i -= 2) {                // its shadow
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 18));
        p.drawEllipse(square.adjusted(-i * 0.5, -i * 0.5 + 3, i * 0.5, i * 0.5 + 3));
    }
    QPainterPath clip;
    clip.addEllipse(square);
    // beyond the print's edges, the surround it lies on
    p.fillPath(clip, displaycolour::toScreen(surroundColour(m_surround)));
    p.setClipPath(clip);
    // the preview's print, under it all: at once, and wherever no part is printed
    const QImage &shown = m_doc.shownImage();
    const double toFull = m_doc.previewToFull();
    if (!shown.isNull()) {
        const double previewZoom = zoom * toFull;       // screen pixels per pixel of the preview
        const QPointF at(centre.x() - m_doc.loupeCentre().x() * shown.width() * previewZoom / dpr,
                         centre.y() - m_doc.loupeCentre().y() * shown.height() * previewZoom / dpr);
        drawZoomed(p, shown, at, previewZoom, dpr, m_loupeShrunk, m_loupeShrunkKey, m_loupeShrunkSize);
    }
    const QImage &part = m_doc.loupeImage();
    const QSize print = m_doc.loupePrintSize();
    if (printed && !part.isNull() && !print.isEmpty()) {
        // where the part lies on the print, wherever the loupe is now
        const QRect window = m_doc.loupeWindow();
        const QPointF at(centre.x() + (window.x() - m_doc.loupeCentre().x() * print.width()) * zoom / dpr,
                         centre.y() + (window.y() - m_doc.loupeCentre().y() * print.height()) * zoom / dpr);
        drawZoomed(p, part, at, zoom, dpr, m_loupePartShrunk, m_loupePartShrunkKey, m_loupePartShrunkSize);
    }
    // what the loupe waits for: the picture at full size, then, with a lens,
    // the picture through it, first as a draft (until then a part is printed
    // with the lens as the preview draws it, and as the export does at rest)
    const double lensMade = m_doc.loupeLensProgress();
    const QString waiting = !printed               ? QString()
                            : m_doc.loupeLoading() ? QStringLiteral("Reading the picture at full size…")
                            : lensMade < 0         ? QString()
                            : m_doc.loupeLensDrafting()
                                ? QStringLiteral("Lens at full size (draft)… %1%").arg(int(lensMade * 100))
                                : QStringLiteral("Lens at full size… %1%").arg(int(lensMade * 100));
    if (!waiting.isEmpty()) {
        p.setFont(theme::small());
        const QSizeF text = QFontMetricsF(p.font()).size(0, waiting) + QSizeF(14, 6);
        const QRectF pill(centre.x() - text.width() / 2, square.top() + 28, text.width(), text.height());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, waiting);
    }
    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 217), 1.5));
    p.drawEllipse(square.adjusted(0.75, 0.75, -0.75, -0.75));
    // its magnification: "8x" with Darkroom names, the zoom in % with Photographic ones
    p.setFont(theme::mono(10));
    const QString badge = loupe::label(scale, magnification, vocabulary);
    const QSizeF text = QFontMetricsF(p.font()).size(0, badge) + QSizeF(12, 4);
    const QRectF pill(centre.x() - text.width() / 2, square.bottom() - text.height() - 12, text.width(), text.height());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 128));
    p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    p.setPen(Qt::white);
    p.drawText(pill, Qt::AlignCenter, badge);
    p.restore();
}


// MARK: the brush

void Canvas::paintRangePicks(QPainter &p)
{
    if (m_doc.maskLinesHidden() || originalShowing() || m_doc.isCropping())
        return;
    const FocusMask *mask = nullptr;
    for (const FocusMask &m : m_doc.recipe().lens.masks)
        if (m.id == m_doc.selected() && m.rangeColour)
            mask = &m;
    if (!mask || mask->rangeColours.empty())
        return;
    p.save();
    p.setClipRect(pictureRect());
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = 0; i < mask->rangeColours.size(); ++i) {
        const FocusRangeColour &c = mask->rangeColours[i];
        const QPointF v = toView({c.x, c.y});
        const QColor fill = c.shown >= 0 ? QColor::fromRgb(QRgb(c.shown)) : QColor(128, 128, 128);
        p.setPen(QPen(QColor(0, 0, 0, 160), 3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(v, 7, 7);
        p.setPen(QPen(QColor(255, 255, 255), 1.5));
        p.setBrush(fill);
        p.drawEllipse(v, 7, 7);
        p.setPen(QColor(255, 255, 255));
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        p.drawText(QRectF(v.x() + 9, v.y() - 14, 20, 14), Qt::AlignLeft | Qt::AlignVCenter, QString::number(i + 1));
    }
    p.restore();
}

void Canvas::paintBlurPoint(QPainter &p)
{
    if (m_doc.maskLinesHidden() || originalShowing() || m_doc.isCropping())
        return;
    const FocusMask *mask = nullptr;
    for (const FocusMask &m : m_doc.recipe().lens.masks)
        if (m.id == m_doc.selected() && m.adaptive && m.fromPoint && m.amount != 0 && m_doc.recipe().lens.focusShapeOn)
            mask = &m;
    if (!mask)
        return;
    p.save();
    p.setClipRect(pictureRect());
    p.setRenderHint(QPainter::Antialiasing);
    // two points: a dashed line between them along which the blur runs, each ring numbered
    const bool two = mask->twoPoints;
    const QPointF first = toView({mask->pointX, mask->pointY});
    const QPointF second = toView({mask->point2X, mask->point2Y});
    if (two) {
        for (const auto &[colour, width] : {std::pair{QColor(0, 0, 0, 140), 2.5}, std::pair{QColor(255, 255, 255, 200), 1.0}}) {
            QPen pen(colour, width);
            pen.setDashPattern({4, 4});
            p.setPen(pen);
            const QPointF d = second - first;
            const double length = std::hypot(d.x(), d.y());
            if (length > 20)
                p.drawLine(first + d * (10 / length), second - d * (10 / length));
        }
    }
    QFont f = p.font();
    f.setPixelSize(10);
    p.setFont(f);
    int number = 1;
    for (const QPointF &v : two ? std::vector<QPointF>{first, second} : std::vector<QPointF>{first}) {
        for (const auto &[colour, width] : {std::pair{QColor(0, 0, 0, 160), 3.0}, std::pair{QColor(255, 255, 255), 1.5}}) {
            p.setPen(QPen(colour, width));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(v, 8, 8);
            p.drawLine(QPointF(v.x() - 13, v.y()), QPointF(v.x() - 4, v.y()));
            p.drawLine(QPointF(v.x() + 4, v.y()), QPointF(v.x() + 13, v.y()));
            p.drawLine(QPointF(v.x(), v.y() - 13), QPointF(v.x(), v.y() - 4));
            p.drawLine(QPointF(v.x(), v.y() + 4), QPointF(v.x(), v.y() + 13));
        }
        if (two) {
            const QRectF label(v.x() + 9, v.y() - 16, 20, 14);
            p.setPen(QColor(0, 0, 0, 200));
            p.drawText(label.translated(1, 1), Qt::AlignLeft | Qt::AlignVCenter, QString::number(number));
            p.setPen(Qt::white);
            p.drawText(label, Qt::AlignLeft | Qt::AlignVCenter, QString::number(number));
        }
        ++number;
    }
    p.restore();
}

bool Canvas::rangeShown(const FocusMask &m)
{
    return m.ranged() && !m.rangeArea.empty() && m.rangeFor == FocusField::rangeKey(m);
}

bool Canvas::brushShowing() const
{
    return m_doc.brushing() && !m_doc.isCropping() && !originalShowing() && !m_doc.displayImage().isNull()
           && !m_doc.maskLinesHidden();
}

double Canvas::brushRadiusInView() const
{
    const QPointF o = toView({0, 0}), x = toView({1, 0}), y = toView({0, 1});
    const double shortSide = std::min(std::hypot(x.x() - o.x(), x.y() - o.y()), std::hypot(y.x() - o.x(), y.y() - o.y()));
    return std::max(m_doc.brushSize() * shortSide, 1.0);
}

void Canvas::leaveEvent(QEvent *e)
{
    if (m_brushAt) {
        m_brushAt.reset();
        update();
    }
    QWidget::leaveEvent(e);
}

// While brushing: the mask's area so far, tinted as the focus masks' are
// (white deblurs, red blurs), the stroke being drawn in red (grey while
// it takes away), and the brush's circle at the pointer, a minus in it with
// Alt.
void Canvas::paintBrush(QPainter &p)
{
    // painting, or the selected brush mask tinted as any focus mask is
    const bool painting = brushShowing();
    if (!painting && (!m_doc.focusMaskTinted() || m_doc.maskLinesHidden()))
        return;
    const FocusMask *mask = nullptr;
    for (const FocusMask &m : m_doc.recipe().lens.masks)
        if (m.id == m_doc.selected() && (m.shape == 3 || m.shape == 4 || rangeShown(m)) && (m.enabled || painting))
            mask = &m;
    if (!mask)
        return;
    const QRect picture = pictureRect();
    p.save();
    p.setClipRect(picture);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    // the frame's corners on the canvas place its map
    const QPointF o = toView({0, 0}), x = toView({1, 0}), y = toView({0, 1});
    const int kind = mask->amount < 0 ? 1 : mask->amount > 0 ? 2 : 0;
    FocusMask shapeOnly = *mask;
    shapeOnly.amount = 0;
    if (m_brushTint.isNull() || !(m_brushTintMask == shapeOnly) || m_brushTintKind != kind
        || m_brushTintPrint != m_doc.displayImage().cacheKey()
        || m_brushTintColour != (m_doc.deblurTint() << 24 | (m_doc.deblurTintColour().rgb() & 0xffffff))) {
        const double wide = std::hypot(x.x() - o.x(), x.y() - o.y()), high = std::hypot(y.x() - o.x(), y.y() - o.y());
        const double scale = 512 / std::max({wide, high, 1.0});
        const int w = std::max(int(std::lround(wide * scale)), 1), h = std::max(int(std::lround(high * scale)), 1);
        // with its feather and Invert, as the lens takes it
        std::vector<float> area = FocusField::maskArea(*mask, w, h);
        QColor tint = kind == 1 ? QColor(255, 255, 255) : kind == 2 ? QColor(230, 40, 40) : QColor(200, 200, 200);
        if (kind == 1 && m_doc.deblurTint() != 0) {
            tint = m_doc.deblurTint() == 2 ? QColor(0, 0, 0) : m_doc.deblurTint() == 3 ? m_doc.deblurTintColour()
                                                                                       : QColor(255, 255, 255);
        } else if (kind == 1) {
            // deblurring over a mostly light area: black, as the outlines' tint
            const QTransform toMap = QTransform((x.x() - o.x()) / w, (x.y() - o.y()) / w, (y.x() - o.x()) / h,
                                                (y.y() - o.y()) / h, o.x(), o.y()).inverted();
            const bool light = lightUnder([&](QPointF v) {
                const QPointF m = toMap.map(v);
                const int i = int(m.x()), j = int(m.y());
                if (i < 0 || j < 0 || i >= w || j >= h)
                    return false;
                const float c = area[size_t(j) * w + i];
                return c > 0.5f;
            });
            if (light)
                tint = QColor(0, 0, 0);
        }
        QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
        for (int j = 0; j < h; ++j) {
            QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(j));
            for (int i = 0; i < w; ++i) {
                const float a = area[size_t(j) * w + i];
                const int alpha = int(std::lround(a * 110));
                line[i] = qRgba(tint.red() * alpha / 255, tint.green() * alpha / 255, tint.blue() * alpha / 255, alpha);
            }
        }
        m_brushTint = image;
        m_brushTintPrint = m_doc.displayImage().cacheKey();
        m_brushTintColour = m_doc.deblurTint() << 24 | (m_doc.deblurTintColour().rgb() & 0xffffff);
        m_brushTintMask = shapeOnly;
        m_brushTintKind = kind;
    }
    const QTransform place((x.x() - o.x()) / m_brushTint.width(), (x.y() - o.y()) / m_brushTint.width(),
                           (y.x() - o.x()) / m_brushTint.height(), (y.y() - o.y()) / m_brushTint.height(), o.x(), o.y());
    // Tint masks while editing off: the brush's area is not tinted either
    if (m_doc.focusMaskTintShown()) {
        p.save();
        p.setTransform(place, true);
        p.drawImage(0, 0, m_brushTint);
        p.restore();
    }
    const double radius = brushRadiusInView();
    if (!painting) {
        p.restore();
        return;
    }
    if (!m_brushLine.empty()) {
        QPainterPath line;
        for (size_t i = 0; i < m_brushLine.size(); ++i) {
            const QPointF v = toView({m_brushLine[i].x, m_brushLine[i].y});
            if (i == 0)
                line.moveTo(v);
            else
                line.lineTo(v);
        }
        if (m_brushLine.size() == 1)
            line.lineTo(line.currentPosition() + QPointF(0.01, 0));
        QPen pen(m_brushSubtract ? QColor(160, 160, 160, 140) : QColor(230, 40, 40, 140), 2 * radius, Qt::SolidLine,
                 Qt::RoundCap, Qt::RoundJoin);
        p.strokePath(line, pen);
    }
    if (m_brushAt) {
        const QPointF c = *m_brushAt;
        for (const auto &[colour, width] : {std::pair{QColor(0, 0, 0, 150), 3.0}, std::pair{QColor(255, 255, 255, 220), 1.2}}) {
            p.setPen(QPen(colour, width));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(c, radius, radius);
            p.drawLine(c - QPointF(4, 0), c + QPointF(4, 0));
            if (!m_brushSubtract)
                p.drawLine(c - QPointF(0, 4), c + QPointF(0, 4));
        }
    }
    p.restore();
}
