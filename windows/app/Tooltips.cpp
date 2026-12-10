#include "Tooltips.h"

#include "AppSettings.h"

#include <QApplication>
#include <QCursor>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QStringList>
#include <QTextDocument>
#include <QToolTip>
#include <QWidget>

#include <cmath>

namespace tips {

namespace {

// A plain tooltip as rich text. The text may carry a little markup: **bold**
// for the name of an option, an empty line between paragraphs, and lines
// that start with "- " for a short list. A list is drawn as a table, so an
// item that wraps stays clear of its bullet.
QString html(const QString &text)
{
    if (Qt::mightBeRichText(text)) return text;
    QString escaped = text.toHtmlEscaped();
    static const QRegularExpression bold(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    escaped.replace(bold, QStringLiteral("<b>\\1</b>"));
    QString out;
    bool list = false; // the line before was a list item
    bool first = true;
    const QStringList lines = escaped.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const bool item = line.startsWith(QLatin1String("- "));
        if (item && !list) out += QStringLiteral("<table cellspacing=\"0\" cellpadding=\"0\">");
        if (!item && list) out += QStringLiteral("</table>");
        if (item) {
            out += QStringLiteral("<tr><td>&bull;&nbsp;</td><td>") + line.mid(2) + QStringLiteral("</td></tr>");
        } else {
            // the table ends its own line; an empty line after it still
            // needs its break
            if (!first && !(list && !line.isEmpty())) out += QStringLiteral("<br>");
            out += line;
        }
        list = item;
        first = false;
    }
    if (list) out += QStringLiteral("</table>");
    return out;
}

class Filter : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::ToolTip) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (!widget) return false;
            const QString tooltip = widget->toolTip();
            if (tooltip.isEmpty()) return false;
            Parts parts = split(tooltip);
            if (parts.full.isEmpty()) {
                // one length only: Qt shows it as it always did, unless it
                // carries markup, which only this filter draws
                if (!marked(tooltip)) return false;
                parts = {QString(), tooltip};
            }
            auto *help = static_cast<QHelpEvent *>(event);
            m_widget = widget;
            m_position = help->globalPos();
            m_parts = parts;
            m_always = fullTooltips();
            m_full = m_always || (QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier);
            show();
            help->accept();
            return true;
        }
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress
            || event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() != Qt::Key_Alt || !shown()) return false;
            // Alt is the tooltip's while it shows: the menu bar would take
            // a lone Alt press and release as "open the menus", and the
            // focus moving to it hides the tooltip.
            if (key->isAutoRepeat()) return true;
            // with full tooltips set, the full text shows whatever Alt does
            const bool down = m_always || event->type() != QEvent::KeyRelease;
            if (m_full != down) {
                m_full = down;
                show();
            }
            return true;
        }
        return false;
    }

private:
    // Whether the tooltip this filter put up still shows, with the mouse on
    // its control.
    bool shown() const
    {
        return m_widget && QToolTip::isVisible() && QToolTip::text() == m_shown
            && m_widget->rect().contains(m_widget->mapFromGlobal(QCursor::pos()));
    }

    void show()
    {
        // no short text (wholeText): the full one, with nothing more to show
        const bool full = m_full || m_parts.brief.isEmpty();
        QString text = html(full ? m_parts.full : m_parts.brief);
        if (!full)
            text += QStringLiteral("<div style=\"color:#9a9a9a; margin-top:4px;\">Hold Alt for details</div>");
        // Qt wraps a rich-text tooltip by its own rule, which breaks even one
        // sentence over three short lines. A table of a set width decides the
        // line length instead: as wide as the text, up to about 70 characters.
        QTextDocument measure;
        measure.setDefaultFont(QToolTip::font());
        measure.setDocumentMargin(0);
        measure.setHtml(text);
        const int widest = QFontMetrics(QToolTip::font()).averageCharWidth() * 70;
        const int width = qMin(int(std::ceil(measure.idealWidth())), widest);
        text = QStringLiteral("<qt><table cellspacing=\"0\" cellpadding=\"0\" width=\"%1\"><tr><td>")
                   .arg(width)
               + text + QStringLiteral("</td></tr></table></qt>");
        m_shown = text;
        QToolTip::showText(m_position, text, m_widget);
    }

    QPointer<QWidget> m_widget;
    QPoint m_position;
    Parts m_parts;
    bool m_full = false;
    bool m_always = false;     // Settings: full tooltips
    QString m_shown;
};

} // namespace

void install(QApplication &app)
{
    app.installEventFilter(new Filter(&app));
}

} // namespace tips
