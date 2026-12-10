#pragma once

#include <optional>

#include "Packs.h"

#include <QAbstractButton>
#include <QColor>
#include <QLabel>
#include <QPushButton>
#include <QVariant>
#include <QWidget>

#include <string>
#include <vector>

#include <QComboBox>

#include <functional>
#include <utility>

class QScrollArea;

class QVBoxLayout;
class QButtonGroup;

// The inspector's controls (Controls.swift).

// A thin slider over a range of doubles, as the Mac's mini sliders. A click
// on the track takes the value there; a double-click asks for the default
// back; the scroll wheel scrolls the inspector, never the slider.
class ValueSlider : public QWidget
{
    Q_OBJECT
public:
    explicit ValueSlider(QWidget *parent = nullptr);
    void setRange(double low, double high);
    void setValue(double value);    // no signal
    double value() const { return m_value; }
    void setTint(const QColor &tint);
    // Equal distances along the track for equal ratios of the value, as for
    // f-numbers, where every stop is as wide as the next. The arrow keys then
    // move by a third of a stop: a factor of 2^(1/6) in f-number.
    void setLogarithmic(bool logarithmic);
    // The value grows as the track position raised to `exponent`: above 1
    // the low end gets more of the track, for fine control of small values.
    // The arrow keys then move a hundredth of the track (Shift: a tenth).
    void setExponent(double exponent);
    // The groove fills from this value to the thumb, not from the left end:
    // for a slider whose middle is its neutral value.
    void setOrigin(double origin);
    // Its size: the panels' text size when it was made (Theme), or `scale`
    // where it is not in a panel.
    void setScale(double scale);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void moved(double value);       // by the user
    void resetRequested();
    // Dragged with Alt held, or no longer (a mask view while dragging)
    void altDragChanged(bool on);
    // The mouse button held on it, or let go
    void pressedChanged(bool on);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *e) override;
    // the arrow keys move a focused slider before any window shortcut on them
    bool event(QEvent *e) override;

private:
    double valueAt(double x) const;
    double fraction(double value) const;    // where `value` lies along the track, 0 to 1
    void setAltDrag(bool on);
    bool m_altDrag = false;
    void moveTo(double value);
    double m_low = 0, m_high = 1, m_value = 0;
    bool m_logarithmic = false;
    double m_exponent = 1;
    std::optional<double> m_origin;
    double m_scale;
    QColor m_tint;
    bool m_dragging = false;
};

// A labelled slider with a readout of its value and a dot while it is off
// its default (ParamSlider).
class ParamSlider : public QWidget
{
    Q_OBJECT
public:
    ParamSlider(const QString &title, double low, double high, double defaultValue = 0, int decimals = 2,
                const QString &unit = {}, QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void setRange(double low, double high);
    void setDefault(double value);
    void setLogarithmic(bool logarithmic);  // ValueSlider::setLogarithmic
    void setExponent(double exponent);      // ValueSlider::setExponent
    void setOrigin(double origin);          // ValueSlider::setOrigin
    void setValue(double value);    // no signal
    double value() const { return m_slider->value(); }
    void setHelp(const QString &help);
    // A setting of the slider above it: indented, its title in the secondary
    // colour.
    void setSubItem(bool sub);

signals:
    void valueChanged(double value);
    // Its slider dragged with Alt held, or no longer (ValueSlider::altDragChanged)
    void altDragChanged(bool on);
    // The mouse button held on its slider, or let go (ValueSlider::pressedChanged)
    void pressedChanged(bool on);

private:
    void refresh();
    QLabel *m_title, *m_dot, *m_readout;
    ValueSlider *m_slider;
    double m_default;
    int m_decimals;
    QString m_unit;
};

// A switch, as SwiftUI's mini toggle.
class Switch : public QAbstractButton
{
    Q_OBJECT
public:
    explicit Switch(QWidget *parent = nullptr);
    QSize sizeHint() const override;
    // drawn as a padlock, closed when on, instead of a switch
    void setLockIcon(bool lock);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    double m_scale;     // the panels' text size when it was made (Theme)
    bool m_lock = false;
};

class ToggleRow : public QWidget
{
    Q_OBJECT
public:
    explicit ToggleRow(const QString &title, QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void setChecked(bool on);       // no signal
    bool isChecked() const;
    void setHelp(const QString &help);
    void setLockIcon(bool lock) { m_switch->setLockIcon(lock); }

signals:
    void toggled(bool on);

private:
    QLabel *m_title;
    Switch *m_switch;
};

// A collapsible inspector section: its title in capitals, an optional
// subtitle, the controls, and a hairline under them (Section).
class Section : public QWidget
{
    Q_OBJECT
public:
    Section(const QString &title, const QString &subtitle = {}, bool expanded = true, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_bodyLayout; }
    void setTitle(const QString &title);
    QString title() const;
    void setSubtitle(const QString &subtitle);
    // a tooltip on the subtitle, for what a one-line subtitle leaves out
    void setSubtitleHelp(const QString &help);
    void setExpanded(bool expanded);
    bool isExpanded() const { return m_expanded; }
    // How many of the section's settings differ from how a new picture
    // opens, shown in the accent beside the title; 0 shows nothing.
    void setChangeCount(int count);

signals:
    // Opened with a click on its header (not by the app).
    void openedByHeader();
    // The count of changed settings clicked: those settings back to how a
    // new picture opens. The section stays open or closed as it was.
    void resetRequested();

private:
    class Header;
    Header *m_header;
    QLabel *m_subtitle;
    QWidget *m_body;
    QVBoxLayout *m_bodyLayout;
    bool m_expanded;
};

// Single-panel mode (Settings, General): a section of `panel` opened
// by its header closes the panel's other sections, its header staying where
// it was clicked. A section's own disclosures (Colour crossover, More) open
// and close inside it and close nothing.
void keepOneSectionOpen(QScrollArea *panel);
// The setting turned on: the first open section of `panel` stays open.
void closeAllButOneSection(QScrollArea *panel);

// Three small sliders side by side, tinted, each named under it: the
// per-layer trims (ChannelTrimRow) and the regional colour (CMYRow).
class TrimRow : public QWidget
{
    Q_OBJECT
public:
    TrimRow(const QString &title, const QStringList &names, const QList<QColor> &tints, double low, double high,
            QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void setValues(double a, double b, double c);   // no signal
    void setHelp(const QString &help);

signals:
    void valueChanged(int index, double value);

private:
    void refresh();
    QLabel *m_title;
    ValueSlider *m_sliders[3];
};

// A labelled pop-up of choices, each with its value.
// A menu's button: the chosen item's name without the indent it has in the
// open menu under its group's name, and with "…" where the button is too
// narrow for it, never cut through a letter.
// A menu's button: the choice on a light capsule, a chevron up over one
// down at its end, as the Mac's pop-up buttons.
class MenuButton : public QComboBox
{
public:
    explicit MenuButton(QWidget *parent = nullptr);
    // the width the chosen name has on the button
    int textRoom() const;
    // The choices as a menu, as the Mac's pop-up buttons show them: groups
    // under their names, the one chosen ticked and over the button.
    void showPopup() override;
    // While the menu is open: the item under the pointer, -1 for none (a
    // group's name, or the pointer outside the menu); then, once it closes,
    // before a choice is reported, closed.
    std::function<void(int index)> hovered;
    std::function<void()> closed;
    // Just before the menu opens: to list its choices afresh.
    std::function<void()> aboutToShow;

protected:
    void paintEvent(QPaintEvent *) override;
    // the wheel scrolls the panel, never the choice
    void wheelEvent(QWheelEvent *e) override;
};

class Choice : public QWidget
{
    Q_OBJECT
public:
    explicit Choice(const QString &title, QWidget *parent = nullptr);
    void setTitle(const QString &title);
    void clear();
    // Text after a tab shows in the menu's right column (as a shortcut does),
    // not on the button.
    void addItem(const QString &text, const QVariant &value);
    // a group's name, which is not a choice; an empty one is a line only
    void addHeader(const QString &text);
    void setCurrent(const QVariant &value);         // no signal
    QVariant current() const;
    void setHelp(const QString &help);
    MenuButton *combo() const { return m_combo; }
    // How far the longest name runs past the room the button has for it, in
    // pixels, and which name: 0 or less when every one fits.
    std::pair<int, QString> overflow() const;

signals:
    void chosen(const QVariant &value);
    // The value of the item under the pointer while the menu is open, an
    // invalid one for none; hoverEnded when the menu closes, before chosen.
    void hovered(const QVariant &value);
    void hoverEnded();

private:
    QLabel *m_title;
    MenuButton *m_combo;
    bool m_quiet = false;
};

// A film or paper picker, its stocks grouped by kind (StockPicker).
class StockPicker : public Choice
{
    Q_OBJECT
public:
    StockPicker(const QString &title, const std::vector<StockGroup> &groups, QWidget *parent = nullptr);
    // These groups' stocks in place of the ones listed, if they differ (the
    // films Settings leaves in the Film menu), with no signal: set the
    // current one after.
    void setGroups(const std::vector<StockGroup> &groups);
    std::vector<std::string> listed() const { return m_listed; }

private:
    std::vector<std::string> m_listed;
};

// Side by side choices, one of them on (a segmented Picker).
class Segmented : public QWidget
{
    Q_OBJECT
public:
    explicit Segmented(const QStringList &choices, QWidget *parent = nullptr);
    void setCurrent(int index);     // no signal
    int current() const;
    void setHelp(const QString &help);

signals:
    void chosen(int index);

private:
    QButtonGroup *m_group;
};

// A flat button in the link colour, for resets and suggestions.
class LinkButton : public QPushButton
{
    Q_OBJECT
public:
    explicit LinkButton(const QString &text, QWidget *parent = nullptr);
};

// Small text in the tertiary colour, wrapped.
QLabel *note(const QString &text, QWidget *parent = nullptr);
// A hairline between groups of controls.
QWidget *hairline(QWidget *parent = nullptr);

// A control's name on the left, the control on the right.
QWidget *labelled(const QString &title, QWidget *control);

// A disclosure: a small title that shows or hides what is under it.
class Disclosure : public QWidget
{
public:
    explicit Disclosure(const QString &title, QWidget *parent = nullptr);
    QVBoxLayout *body() const { return m_bodyLayout; }

private:
    LinkButton *m_button;
    QString m_title;
    QWidget *m_body;
    QVBoxLayout *m_bodyLayout;
};
