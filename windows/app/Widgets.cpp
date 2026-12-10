#include "Widgets.h"
#include "Icons.h"

#include "Theme.h"
#include "AppSettings.h"
#include "Tooltips.h"

#include <QButtonGroup>
#include <QEvent>
#include <QComboBox>
#include <QWheelEvent>
#include <QMenu>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QStandardItemModel>
#include <QStylePainter>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <numbers>
#include <cmath>

// MARK: - ValueSlider

ValueSlider::ValueSlider(QWidget *parent)
    : QWidget(parent), m_scale(theme::panelScale())
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
}

void ValueSlider::setRange(double low, double high)
{
    m_low = low;
    m_high = high > low ? high : low + 1;
    m_value = std::clamp(m_value, m_low, m_high);
    update();
}

void ValueSlider::setValue(double value)
{
    m_value = std::clamp(value, m_low, m_high);
    update();
}

void ValueSlider::setLogarithmic(bool logarithmic)
{
    m_logarithmic = logarithmic;
    update();
}

void ValueSlider::setExponent(double exponent)
{
    m_exponent = std::max(exponent, 0.1);
    update();
}

void ValueSlider::setTint(const QColor &tint)
{
    m_tint = tint;
    update();
}

void ValueSlider::setScale(double scale)
{
    m_scale = scale;
    updateGeometry();
    update();
}

QSize ValueSlider::sizeHint() const
{
    return {int(std::lround(120 * m_scale)), int(std::lround(16 * m_scale))};
}

QSize ValueSlider::minimumSizeHint() const
{
    return {int(std::lround(40 * m_scale)), int(std::lround(16 * m_scale))};
}

namespace {
constexpr double kThumb = 12;   // the thumb's diameter, at the standard size
}

void ValueSlider::setOrigin(double origin)
{
    m_origin = origin;
    update();
}

double ValueSlider::valueAt(double x) const
{
    const double thumb = kThumb * m_scale;
    const double span = std::max(1.0, width() - thumb);
    const double t = std::clamp((x - thumb / 2) / span, 0.0, 1.0);
    if (m_logarithmic && m_low > 0)
        return m_low * std::pow(m_high / m_low, t);
    return m_low + std::pow(t, m_exponent) * (m_high - m_low);
}

double ValueSlider::fraction(double value) const
{
    if (m_logarithmic && m_low > 0)
        return std::log(value / m_low) / std::log(m_high / m_low);
    return std::pow(std::clamp((value - m_low) / (m_high - m_low), 0.0, 1.0), 1 / m_exponent);
}

void ValueSlider::moveTo(double value)
{
    value = std::clamp(value, m_low, m_high);
    if (value == m_value)
        return;
    m_value = value;
    update();
    emit moved(m_value);
}

void ValueSlider::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double thumb = kThumb * m_scale, groove = 3 * m_scale;
    const double span = std::max(1.0, width() - thumb);
    const double t = fraction(m_value);
    const double cy = height() / 2.0;
    const double x = thumb / 2 + t * span;
    const QColor fill = !isEnabled() ? theme::tertiary() : m_tint.isValid() ? m_tint : theme::accent();
    // the groove, and its filled part up to the value
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 38));
    p.drawRoundedRect(QRectF(thumb / 2, cy - groove / 2, span, groove), groove / 2, groove / 2);
    p.setBrush(fill);
    const double from = m_origin ? thumb / 2 + fraction(*m_origin) * span : thumb / 2;
    p.drawRoundedRect(QRectF(std::min(from, x), cy - groove / 2, std::abs(x - from), groove), groove / 2, groove / 2);
    // the thumb
    p.setBrush(isEnabled() ? QColor(222, 222, 222) : QColor(120, 120, 120));
    p.setPen(QPen(QColor(0, 0, 0, 90), 0.5));
    p.drawEllipse(QPointF(x, cy), thumb / 2 - 0.5, thumb / 2 - 0.5);
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::accent(), 1.5));
        p.drawEllipse(QPointF(x, cy), thumb / 2 + 1, thumb / 2 + 1);
    }
}

void ValueSlider::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(e);
    m_dragging = true;
    emit pressedChanged(true);
    setAltDrag(e->modifiers() & Qt::AltModifier);
    moveTo(valueAt(e->position().x()));
}

void ValueSlider::mouseMoveEvent(QMouseEvent *e)
{
    if (m_dragging) {
        setAltDrag(e->modifiers() & Qt::AltModifier);
        moveTo(valueAt(e->position().x()));
    }
}

void ValueSlider::mouseReleaseEvent(QMouseEvent *)
{
    if (m_dragging)
        emit pressedChanged(false);
    m_dragging = false;
    setAltDrag(false);
}

void ValueSlider::setAltDrag(bool on)
{
    if (on == m_altDrag)
        return;
    m_altDrag = on;
    emit altDragChanged(on);
}

void ValueSlider::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        emit resetRequested();
}

void ValueSlider::keyPressEvent(QKeyEvent *e)
{
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    const double step = (m_high - m_low) / (shift ? 10 : 100);
    // logarithmic: a third of a stop, or a full stop with Shift
    const double factor = std::pow(2.0, shift ? 0.5 : 1.0 / 6);
    const bool ratio = m_logarithmic && m_low > 0;
    if (!ratio && m_exponent != 1) {
        // a hundredth (Shift: a tenth) of the track
        const double move = shift ? 0.1 : 0.01, t = fraction(m_value);
        auto at = [&](double u) { return m_low + std::pow(std::clamp(u, 0.0, 1.0), m_exponent) * (m_high - m_low); };
        switch (e->key()) {
        case Qt::Key_Left:
        case Qt::Key_Down: moveTo(at(t - move)); return;
        case Qt::Key_Right:
        case Qt::Key_Up: moveTo(at(t + move)); return;
        default: break;
        }
    }
    switch (e->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down: moveTo(ratio ? m_value / factor : m_value - step); break;
    case Qt::Key_Right:
    case Qt::Key_Up: moveTo(ratio ? m_value * factor : m_value + step); break;
    case Qt::Key_Home: moveTo(m_low); break;
    case Qt::Key_End: moveTo(m_high); break;
    default: QWidget::keyPressEvent(e);
    }
}

void ValueSlider::wheelEvent(QWheelEvent *e)
{
    e->ignore();
}

bool ValueSlider::event(QEvent *e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        switch (static_cast<QKeyEvent *>(e)->key()) {
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Home:
        case Qt::Key_End:
            e->accept();
            return true;
        default: break;
        }
    }
    return QWidget::event(e);
}

// MARK: - ParamSlider

void ParamSlider::setSubItem(bool sub)
{
    layout()->setContentsMargins(sub ? theme::px(14) : 0, 1, 0, 1);
    QFont font = theme::panelLabel();
    if (sub) font.setBold(false);
    m_title->setFont(font);
    m_title->setStyleSheet(sub ? QStringLiteral("color: %1;").arg(theme::secondary().name()) : QString());
}

ParamSlider::ParamSlider(const QString &title, double low, double high, double defaultValue, int decimals,
                         const QString &unit, QWidget *parent)
    : QWidget(parent), m_default(defaultValue), m_decimals(decimals), m_unit(unit)
{
    m_title = new QLabel(title);
    m_title->setFont(theme::panelLabel());
    m_dot = new QLabel;
    m_dot->setFixedSize(theme::px(4), theme::px(4));
    m_dot->setStyleSheet(QStringLiteral("background: %1; border-radius: %2px;")
                             .arg(theme::accent().name())
                             .arg(theme::px(4) / 2.0));
    m_readout = new QLabel;
    m_readout->setFont(theme::panelMono(11));
    m_slider = new ValueSlider;
    m_slider->setRange(low, high);
    m_slider->setValue(defaultValue);

    auto *top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(theme::px(4));
    top->addWidget(m_title);
    top->addWidget(m_dot, 0, Qt::AlignVCenter);
    top->addStretch(1);
    top->addWidget(m_readout);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 1, 0, 1);
    layout->setSpacing(theme::px(1));
    layout->addLayout(top);
    layout->addWidget(m_slider);

    connect(m_slider, &ValueSlider::moved, this, [this](double v) {
        refresh();
        emit valueChanged(v);
    });
    connect(m_slider, &ValueSlider::altDragChanged, this, &ParamSlider::altDragChanged);
    connect(m_slider, &ValueSlider::pressedChanged, this, &ParamSlider::pressedChanged);
    connect(m_slider, &ValueSlider::resetRequested, this, [this] {
        m_slider->setValue(m_default);
        refresh();
        emit valueChanged(m_default);
    });
    setHelp({});
    refresh();
}

void ParamSlider::setTitle(const QString &title)
{
    m_title->setText(title);
}

void ParamSlider::setLogarithmic(bool logarithmic)
{
    m_slider->setLogarithmic(logarithmic);
}

void ParamSlider::setExponent(double exponent)
{
    m_slider->setExponent(exponent);
}

void ParamSlider::setOrigin(double origin)
{
    m_slider->setOrigin(origin);
}

void ParamSlider::setRange(double low, double high)
{
    m_slider->setRange(low, high);
    refresh();
}

void ParamSlider::setDefault(double value)
{
    m_default = value;
    refresh();
}

void ParamSlider::setValue(double value)
{
    m_slider->setValue(value);
    refresh();
}

void ParamSlider::setHelp(const QString &help)
{
    // how to reset it in the full text only (Alt), not in the short one
    setToolTip(tips::withDetail(help, QStringLiteral("Double-click the slider to reset.")));
}

void ParamSlider::refresh()
{
    const double v = m_slider->value();
    const bool modified = std::abs(v - m_default) > 1e-9;
    QPalette p = m_title->palette();
    p.setColor(QPalette::WindowText, modified ? theme::primary() : theme::secondary());
    m_title->setPalette(p);
    m_dot->setVisible(modified);
    // + 0 makes a flipped scale's -0 a 0
    const QString sign = v > 0 && m_default == 0 ? QStringLiteral("+") : QString();
    const QString text = sign + QString::number(v + 0.0, 'f', m_decimals) + m_unit;
    if (text != m_readout->text()) {
        m_readout->setText(text);
        // laid out again now: a slider made after the window was on screen
        // kept its first readout's width otherwise
        if (layout()) {
            layout()->invalidate();
            layout()->activate();
        }
    }
    QPalette r = m_readout->palette();
    r.setColor(QPalette::WindowText, theme::secondary());
    m_readout->setPalette(r);
}

// MARK: - Switch, ToggleRow

Switch::Switch(QWidget *parent)
    : QAbstractButton(parent), m_scale(theme::panelScale())
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setFixedSize(sizeHint());
}

QSize Switch::sizeHint() const
{
    if (m_lock)
        return {int(std::lround(28 * m_scale)), int(std::lround(16 * m_scale))}; // a switch's place
    return {int(std::lround(28 * m_scale)), int(std::lround(16 * m_scale))};
}

void Switch::setLockIcon(bool lock)
{
    m_lock = lock;
    updateGeometry();
    update();
}

void Switch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_lock) {
        // a padlock: closed and in the accent colour when on, its shackle
        // lifted and swung open when off
        const bool on = isChecked();
        const QColor colour = !isEnabled() ? QColor(90, 90, 90) : on ? theme::accent() : QColor(150, 150, 150);
        const double h = height(), w = h * 0.62, x0 = width() - w - h * 0.2; // at the switches' right edge
        const QRectF body(x0, h * 0.46, w, h * 0.48);
        const double stroke = std::max(1.5, h * 0.1), lift = on ? 0 : h * 0.07;
        const double sw = w * 0.66, sx = x0 + (w - sw) / 2;
        QPainterPath shackle;
        const double arcTop = h * 0.12 - lift, legY = arcTop + sw / 2; // all inside the widget
        shackle.moveTo(sx, body.top());
        shackle.lineTo(sx, legY);
        shackle.arcTo(QRectF(sx, arcTop, sw, sw), 180, -180);
        shackle.lineTo(sx + sw, on ? body.top() : legY);
        p.setPen(QPen(colour, stroke, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(shackle);
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawRoundedRect(body, h * 0.08, h * 0.08);
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(theme::accent().lighter(140), 1));
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        }
        return;
    }
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool on = isChecked();
    p.setPen(Qt::NoPen);
    p.setBrush(!isEnabled() ? QColor(60, 60, 60) : on ? theme::accent() : QColor(80, 80, 80));
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    const double inset = r.height() * 1.5 / 15, d = r.height() - 2 * inset;
    const double x = on ? r.right() - inset - d : r.left() + inset;
    p.setBrush(isEnabled() ? QColor(245, 245, 245) : QColor(140, 140, 140));
    p.drawEllipse(QRectF(x, r.top() + inset, d, d));
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::accent().lighter(140), 1));
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    }
}

ToggleRow::ToggleRow(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    m_title = new QLabel(title);
    m_title->setFont(theme::panelLabel());
    m_switch = new Switch;
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 1, 0, 1);
    layout->addWidget(m_title);
    layout->addStretch(1);
    layout->addWidget(m_switch);
    connect(m_switch, &QAbstractButton::clicked, this, [this](bool on) { emit toggled(on); });
}

void ToggleRow::setTitle(const QString &title)
{
    m_title->setText(title);
}

void ToggleRow::setChecked(bool on)
{
    m_switch->setChecked(on);
}

bool ToggleRow::isChecked() const
{
    return m_switch->isChecked();
}

void ToggleRow::setHelp(const QString &help)
{
    setToolTip(help);
}

// MARK: - Section

class Section::Header : public QAbstractButton
{
public:
    explicit Header(const QString &title, QWidget *parent)
        : QAbstractButton(parent)
    {
        setText(title);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setFixedHeight(theme::px(24));
        setMouseTracking(true);
    }
    bool expanded = true;
    int count = 0;
    // where the count was drawn (empty without one), whether the pointer is
    // on it, and whether a press began on it
    QRectF pill;
    bool onPill = false, pressedPill = false;
    std::function<void()> reset;
    // the panels' text size when it was made (Theme)
    const double scale = theme::panelScale();
    const QFont font = theme::panelHeader();

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double s = scale;
        // the chevron, turned down when open
        p.save();
        p.translate(4 * s, height() / 2.0 + 2 * s);
        p.scale(s, s);
        if (expanded)
            p.rotate(90);
        QPainterPath chevron;
        chevron.moveTo(-1.5, -3);
        chevron.lineTo(1.5, 0);
        chevron.lineTo(-1.5, 3);
        p.setPen(QPen(theme::tertiary(), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(chevron);
        p.restore();
        p.setFont(font);
        p.setPen(theme::secondary());
        const QRectF titleArea = QRectF(14 * s, 0, width() - 14 * s, height()).adjusted(0, 4 * s, 0, 0);
        QRectF drawn;
        p.drawText(titleArea, Qt::AlignLeft | Qt::AlignVCenter, text().toUpper(), &drawn);
        pill = {};
        if (count <= 0)
            return;
        // the number of changed settings: a pill in the accent after the title
        QFont small = font;
        if (font.pointSizeF() > 0)
            small.setPointSizeF(font.pointSizeF() * 0.85);
        else
            small.setPixelSize(std::max(1, int(std::lround(font.pixelSize() * 0.85))));
        const QString number = QString::number(count);
        const QFontMetricsF metrics(small);
        const double h = std::round(metrics.height() + 1 * s);
        const double w = std::max(h, std::round(metrics.horizontalAdvance(number) + 9 * s));
        pill = QRectF(drawn.right() + 6 * s, drawn.center().y() - h / 2, w, h);
        p.setPen(Qt::NoPen);
        p.setBrush(onPill ? theme::accent().lighter(118) : theme::accent());
        p.drawRoundedRect(pill, h / 2, h / 2);
        if (!onPill) {
            p.setFont(small);
            p.setPen(Qt::white);
            p.drawText(pill, Qt::AlignCenter, number);
            return;
        }
        // under the pointer the number turns into a reset arrow: an open
        // circle drawn anticlockwise from the lower left, its head at the top
        const QPointF c = pill.center();
        const double r = h * 0.26;
        const QRectF circle(c.x() - r, c.y() - r, 2 * r, 2 * r);
        constexpr double start = 210, sweep = 270;
        QPainterPath arc;
        arc.arcMoveTo(circle, start);
        arc.arcTo(circle, start, sweep);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, std::max(1.0, 1.3 * s), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(arc);
        // the head where the arc ends, along its travel (screen y points down)
        const double end = (start + sweep) * std::numbers::pi / 180;
        const QPointF tip(c.x() + r * std::cos(end), c.y() - r * std::sin(end));
        const QPointF along(-std::sin(end), -std::cos(end)), across(-along.y(), along.x());
        const double a = r * 0.62;
        QPainterPath head;
        head.moveTo(tip - along * a + across * (a * 0.8));
        head.lineTo(tip);
        head.lineTo(tip - along * a - across * (a * 0.8));
        p.drawPath(head);
    }

    // a click on the count resets the section; anywhere else opens or closes it
    bool hitButton(const QPoint &pos) const override
    {
        return QAbstractButton::hitButton(pos) && !pill.contains(pos);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        pressedPill = e->button() == Qt::LeftButton && pill.contains(e->position());
        if (pressedPill) {
            e->accept();
            return;
        }
        QAbstractButton::mousePressEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (pressedPill) {
            pressedPill = false;
            e->accept();
            if (e->button() == Qt::LeftButton && pill.contains(e->position()) && reset)
                reset();
            return;
        }
        QAbstractButton::mouseReleaseEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        setOnPill(pill.contains(e->position()));
        QAbstractButton::mouseMoveEvent(e);
    }
    void leaveEvent(QEvent *e) override
    {
        setOnPill(false);
        QAbstractButton::leaveEvent(e);
    }

private:
    void setOnPill(bool on)
    {
        if (on == onPill)
            return;
        onPill = on;
        update();
    }
};

Section::Section(const QString &title, const QString &subtitle, bool expanded, QWidget *parent)
    : QWidget(parent), m_expanded(expanded)
{
    m_header = new Header(title, this);
    m_header->expanded = expanded;
    m_header->reset = [this] { emit resetRequested(); };
    m_subtitle = note(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty() && expanded);
    m_body = new QWidget;
    m_bodyLayout = new QVBoxLayout(m_body);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(theme::px(5));
    m_body->setVisible(expanded);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, theme::px(4), 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addSpacing(theme::px(2));
    layout->addWidget(m_subtitle);
    layout->addSpacing(theme::px(4));
    layout->addWidget(m_body);
    layout->addSpacing(theme::px(8));
    layout->addWidget(hairline());
    connect(m_header, &QAbstractButton::clicked, this, [this] {
        setExpanded(!m_expanded);
        if (m_expanded)
            emit openedByHeader();
    });
}

// MARK: - Single-panel mode

namespace {

QList<Section *> panelSections(QScrollArea *panel)
{
    // the panel's own sections, not a section inside one
    QList<Section *> own;
    for (Section *s : panel->widget()->findChildren<Section *>())
        if (!s->parentWidget() || !qobject_cast<Section *>(s->parentWidget()->parentWidget()))
            own << s;
    return own;
}

} // namespace

void keepOneSectionOpen(QScrollArea *panel)
{
    for (Section *section : panelSections(panel)) {
        QObject::connect(section, &Section::openedByHeader, panel, [panel, section] {
            if (!onePanelAtATime())
                return;
            // the opened header stays where it was clicked while those above it close
            const int before = section->mapTo(panel->widget(), QPoint()).y() - panel->verticalScrollBar()->value();
            for (Section *other : panelSections(panel))
                if (other != section && other->isExpanded())
                    other->setExpanded(false);
            QTimer::singleShot(0, panel, [panel, section = QPointer<Section>(section), before] {
                if (!section)
                    return;
                const int top = section->mapTo(panel->widget(), QPoint()).y();
                panel->verticalScrollBar()->setValue(std::max(0, top - std::max(0, before)));
            });
        });
    }
}

void closeAllButOneSection(QScrollArea *panel)
{
    bool kept = false;
    for (Section *section : panelSections(panel)) {
        if (section->isExpanded() && !kept)
            kept = true;
        else if (section->isExpanded())
            section->setExpanded(false);
    }
}

void Section::setChangeCount(int count)
{
    if (count == m_header->count)
        return;
    m_header->count = count;
    if (count <= 0)
        m_header->onPill = false;
    const QString settings = count == 1 ? QStringLiteral("1 setting") : QStringLiteral("%1 settings").arg(count);
    m_header->setToolTip(count > 0 ? tips::text(
        QStringLiteral("%1 changed from how a new picture opens. Click the number to reset them.").arg(settings),
        QStringLiteral("%1 changed from how a new picture opens on this film. Click the number to set them back: "
                       "only this section changes, the other sections keep their settings. Undo (Ctrl+Z) brings "
                       "them back.").arg(settings))
                                   : QString());
    m_header->update();
}

void Section::setTitle(const QString &title)
{
    m_header->setText(title);
}

QString Section::title() const
{
    return m_header->text();
}

void Section::setSubtitleHelp(const QString &help)
{
    m_subtitle->setToolTip(help);
}

void Section::setSubtitle(const QString &subtitle)
{
    m_subtitle->setText(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty() && m_expanded);
}

void Section::setExpanded(bool expanded)
{
    m_expanded = expanded;
    m_header->expanded = expanded;
    m_header->update();
    m_body->setVisible(expanded);
    m_subtitle->setVisible(!m_subtitle->text().isEmpty() && expanded);
}

// MARK: - TrimRow

TrimRow::TrimRow(const QString &title, const QStringList &names, const QList<QColor> &tints, double low, double high,
                 QWidget *parent)
    : QWidget(parent)
{
    m_title = new QLabel(title);
    m_title->setFont(theme::panelLabel());
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(theme::px(6));
    for (int i = 0; i < 3; ++i) {
        auto *column = new QVBoxLayout;
        column->setSpacing(theme::px(1));
        m_sliders[i] = new ValueSlider;
        m_sliders[i]->setRange(low, high);
        m_sliders[i]->setTint(tints.value(i));
        auto *name = new QLabel(names.value(i));
        name->setFont(theme::panelMono(9));
        name->setAlignment(Qt::AlignHCenter);
        QPalette p = name->palette();
        p.setColor(QPalette::WindowText, theme::tertiary());
        name->setPalette(p);
        column->addWidget(m_sliders[i]);
        column->addWidget(name);
        row->addLayout(column);
        connect(m_sliders[i], &ValueSlider::moved, this, [this, i](double v) {
            refresh();
            emit valueChanged(i, v);
        });
        connect(m_sliders[i], &ValueSlider::resetRequested, this, [this, i] {
            m_sliders[i]->setValue(0);
            refresh();
            emit valueChanged(i, 0);
        });
    }
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 1, 0, 1);
    layout->setSpacing(theme::px(3));
    layout->addWidget(m_title);
    layout->addLayout(row);
    refresh();
}

void TrimRow::setTitle(const QString &title)
{
    m_title->setText(title);
}

void TrimRow::setValues(double a, double b, double c)
{
    m_sliders[0]->setValue(a);
    m_sliders[1]->setValue(b);
    m_sliders[2]->setValue(c);
    refresh();
}

void TrimRow::setHelp(const QString &help)
{
    setToolTip(help);
}

void TrimRow::refresh()
{
    const bool zero = m_sliders[0]->value() == 0 && m_sliders[1]->value() == 0 && m_sliders[2]->value() == 0;
    QPalette p = m_title->palette();
    p.setColor(QPalette::WindowText, zero ? theme::secondary() : theme::primary());
    m_title->setPalette(p);
}

// MARK: - MenuButton, Choice, StockPicker

namespace {
// Calls `left` when the watched widget loses the pointer.
class LeaveWatcher : public QObject
{
public:
    LeaveWatcher(std::function<void()> left, QObject *parent) : QObject(parent), m_left(std::move(left)) {}
    bool eventFilter(QObject *watched, QEvent *e) override
    {
        if (e->type() == QEvent::Leave)
            m_left();
        return QObject::eventFilter(watched, e);
    }

private:
    std::function<void()> m_left;
};
} // namespace

MenuButton::MenuButton(QWidget *parent)
    : QComboBox(parent)
{
    setAttribute(Qt::WA_Hover);
}

void MenuButton::showPopup()
{
    if (aboutToShow)
        aboutToShow();
    QMenu menu(this);
    menu.setFont(font());
    QAction *current = nullptr;
    for (int i = 0; i < count(); ++i) {
        const QModelIndex index = model()->index(i, modelColumn(), rootModelIndex());
        if (!(model()->flags(index) & Qt::ItemIsEnabled)) {
            // a group's name
            if (i > 0)
                menu.addSeparator();
            if (!itemText(i).isEmpty())
                menu.addAction(itemText(i))->setEnabled(false);
            continue;
        }
        QAction *a = menu.addAction(itemText(i));
        a->setData(i);
        if (i == currentIndex()) {
            a->setCheckable(true);
            a->setChecked(true);
            current = a;
        }
    }
    menu.setMinimumWidth(width());
    if (hovered) {
        connect(&menu, &QMenu::hovered, this, [this](QAction *a) {
            hovered(a->isEnabled() && a->data().isValid() ? a->data().toInt() : -1);
        });
        // the pointer leaving the menu shows the current choice again
        auto *leave = new LeaveWatcher([this] { hovered(-1); }, &menu);
        menu.installEventFilter(leave);
    }
    QAction *chosen = current ? menu.exec(mapToGlobal(QPoint(0, 0)), current)
                              : menu.exec(mapToGlobal(QPoint(0, height())));
    // the choice first, then the end of the hover preview: a hovered item
    // that is clicked goes straight from its preview to the edit, without
    // showing the picture as it was in between
    if (chosen && chosen->data().isValid()) {
        const int i = chosen->data().toInt();
        if (i != currentIndex())
            setCurrentIndex(i);
        emit activated(i);
    }
    if (closed)
        closed();
    update();
}

void MenuButton::wheelEvent(QWheelEvent *e)
{
    e->ignore();
}

int MenuButton::textRoom() const
{
    // the name's side and the chevrons'
    return std::max(0, width() - theme::px(10) - theme::px(26));
}

void MenuButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool hot = isEnabled() && underMouse();
    p.setPen(QPen(QColor(0x40, 0x40, 0x40), 1));
    p.setBrush(hot ? QColor(0x3e, 0x3e, 0x3e) : QColor(0x35, 0x35, 0x35));
    const qreal radius = theme::px(6);
    p.drawRoundedRect(r, radius, radius);
    p.setPen(isEnabled() ? palette().color(QPalette::Text) : theme::tertiary());
    p.setFont(font());
    p.drawText(QRectF(theme::px(10), 0, textRoom(), height()), Qt::AlignVCenter | Qt::AlignLeft,
               fontMetrics().elidedText(currentText().section(QLatin1Char('\t'), 0, 0).trimmed(), Qt::ElideRight, textRoom()));
    const qreal s = theme::px(12);
    icons::paint(p, QRectF(width() - theme::px(9) - s, (height() - s) / 2, s, s), icons::Icon::UpDown,
                 isEnabled() ? theme::secondary() : theme::tertiary());
}

Choice::Choice(const QString &title, QWidget *parent)
    : QWidget(parent)
{
    m_title = new QLabel(title);
    m_title->setFont(theme::panelLabel());
    QPalette p = m_title->palette();
    p.setColor(QPalette::WindowText, theme::secondary());
    m_title->setPalette(p);
    m_combo = new MenuButton;
    m_combo->setModel(new QStandardItemModel(m_combo));
    m_combo->setFont(theme::panelLabel());
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_combo->setMinimumContentsLength(8);
    m_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_combo->setMaxVisibleItems(30);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 1, 0, 1);
    layout->setSpacing(theme::px(8));
    layout->addWidget(m_title);
    layout->addWidget(m_combo, 1);
    m_title->setVisible(!title.isEmpty());
    connect(m_combo, &QComboBox::activated, this, [this](int index) {
        if (!m_quiet)
            emit chosen(m_combo->itemData(index));
    });
    m_combo->hovered = [this](int index) { emit hovered(index >= 0 ? m_combo->itemData(index) : QVariant()); };
    m_combo->closed = [this] { emit hoverEnded(); };
}

void Choice::setTitle(const QString &title)
{
    m_title->setText(title);
    m_title->setVisible(!title.isEmpty());
}

void Choice::clear()
{
    m_quiet = true;
    m_combo->clear();
    m_quiet = false;
}

void Choice::addItem(const QString &text, const QVariant &value)
{
    m_combo->addItem(text, value);
}

void Choice::addHeader(const QString &text)
{
    auto *model = static_cast<QStandardItemModel *>(m_combo->model());
    auto *item = new QStandardItem(text);
    item->setFlags(Qt::NoItemFlags);
    QFont f = theme::panelSmall();
    f.setWeight(QFont::DemiBold);
    item->setFont(f);
    item->setForeground(theme::tertiary());
    model->appendRow(item);
}

void Choice::setCurrent(const QVariant &value)
{
    m_quiet = true;
    const int index = m_combo->findData(value);
    m_combo->setCurrentIndex(index);
    m_quiet = false;
}

QVariant Choice::current() const
{
    return m_combo->currentData();
}

std::pair<int, QString> Choice::overflow() const
{
    const QFontMetrics metrics(m_combo->font());
    const int room = m_combo->textRoom();
    std::pair<int, QString> worst{-room, QString()};
    for (int i = 0; i < m_combo->count(); ++i) {
        // a group's name is never on the button
        const auto *model = static_cast<const QStandardItemModel *>(m_combo->model());
        if (!(model->item(i)->flags() & Qt::ItemIsEnabled))
            continue;
        // what follows a tab is the menu's right column, never on the button
        const QString name = m_combo->itemText(i).section(QLatin1Char('\t'), 0, 0).trimmed();
        const int over = metrics.horizontalAdvance(name) - room;
        if (over > worst.first)
            worst = {over, name};
    }
    return worst;
}

void Choice::setHelp(const QString &help)
{
    setToolTip(help);
}

StockPicker::StockPicker(const QString &title, const std::vector<StockGroup> &groups, QWidget *parent)
    : Choice(title, parent)
{
    setGroups(groups);
}

void StockPicker::setGroups(const std::vector<StockGroup> &groups)
{
    std::vector<std::string> stocks;
    for (const StockGroup &group : groups)
        for (const PackIndexEntry &e : group.entries)
            stocks.push_back(e.stock);
    if (stocks == m_listed && combo()->count() > 0)
        return;
    m_listed = stocks;
    clear();
    for (const StockGroup &group : groups) {
        addHeader(QString::fromStdString(group.title));
        for (const PackIndexEntry &e : group.entries)
            addItem(QStringLiteral("   ") + QString::fromStdString(e.name), QString::fromStdString(e.stock));
    }
}

// MARK: - Segmented

Segmented::Segmented(const QStringList &choices, QWidget *parent)
    : QWidget(parent)
{
    // one rounded well, the one chosen a pill in the accent inside it, as the
    // Mac's segmented controls: no border between neighbours to show at a
    // corner
    setObjectName(QStringLiteral("segmented"));
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(QStringLiteral(
        "#segmented { background: #303030; border: 1px solid #3c3c3c; border-radius: %1px; }"
        "#segmented QPushButton { background: transparent; color: #d0d0d0; border: none; border-radius: %2px;"
        " padding: %3px %4px; min-height: %5px; }"
        "#segmented QPushButton:checked { background: %6; color: white; }"
        "#segmented QPushButton:hover:!checked { background: #3a3a3a; }")
                      .arg(theme::px(6))
                      .arg(theme::px(4))
                      .arg(theme::px(2))
                      .arg(theme::px(6))
                      .arg(theme::px(15))
                      .arg(theme::accent().name()));
    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::px(2), theme::px(2), theme::px(2), theme::px(2));
    layout->setSpacing(theme::px(2));
    for (int i = 0; i < choices.size(); ++i) {
        auto *b = new QPushButton(choices[i]);
        b->setCheckable(true);
        b->setFont(theme::panelLabel());
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::TabFocus);
        m_group->addButton(b, i);
        layout->addWidget(b, 1);
    }
    connect(m_group, &QButtonGroup::idClicked, this, [this](int id) { emit chosen(id); });
}

void Segmented::setCurrent(int index)
{
    if (QAbstractButton *b = m_group->button(index))
        b->setChecked(true);
}

int Segmented::current() const
{
    return m_group->checkedId();
}

void Segmented::setHelp(const QString &help)
{
    setToolTip(help);
}

// MARK: - LinkButton, note, hairline

LinkButton::LinkButton(const QString &text, QWidget *parent)
    : QPushButton(text, parent)
{
    setFlat(true);
    setCursor(Qt::PointingHandCursor);
    setFont(theme::panelSmall());
    setStyleSheet(QStringLiteral("QPushButton { color: %1; border: none; padding: 2px 0; text-align: left; }"
                                 "QPushButton:hover { text-decoration: underline; }"
                                 "QPushButton:disabled { color: %2; }")
                      .arg(theme::accent().lighter(130).name(), theme::tertiary().name()));
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
}

QLabel *note(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setFont(theme::panelSmall());
    QPalette p = label->palette();
    p.setColor(QPalette::WindowText, theme::tertiary());
    label->setPalette(p);
    return label;
}

QWidget *hairline(QWidget *parent)
{
    auto *line = new QWidget(parent);
    line->setFixedHeight(1);
    line->setAutoFillBackground(true);
    QPalette p = line->palette();
    p.setColor(QPalette::Window, theme::divider());
    line->setPalette(p);
    return line;
}

QWidget *labelled(const QString &title, QWidget *control)
{
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 1, 0, 1);
    layout->setSpacing(theme::px(8));
    auto *label = new QLabel(title);
    label->setFont(theme::panelLabel());
    QPalette p = label->palette();
    p.setColor(QPalette::WindowText, theme::secondary());
    label->setPalette(p);
    layout->addWidget(label);
    layout->addWidget(control, 1);
    return row;
}

Disclosure::Disclosure(const QString &title, QWidget *parent)
    : QWidget(parent), m_title(title)
{
    m_button = new LinkButton(QStringLiteral("▸  ") + title);
    m_button->setStyleSheet(QStringLiteral("QPushButton { color: %1; border: none; padding: 2px 0; text-align: left;"
                                           " font-weight: 600; }")
                                .arg(theme::tertiary().name()));
    m_body = new QWidget;
    m_bodyLayout = new QVBoxLayout(m_body);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(theme::px(5));
    m_body->setVisible(false);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, theme::px(3), 0, 0);
    layout->setSpacing(theme::px(3));
    layout->addWidget(m_button);
    layout->addWidget(m_body);
    connect(m_button, &QPushButton::clicked, this, [this] {
        const bool open = !m_body->isVisible();
        m_body->setVisible(open);
        m_button->setText((open ? QStringLiteral("▾  ") : QStringLiteral("▸  ")) + m_title);
    });
}
