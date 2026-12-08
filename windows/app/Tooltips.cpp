#include "Tooltips.h"

#include <QApplication>
#include <QCursor>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QTextDocument>
#include <QToolTip>
#include <QWidget>

#include <cmath>

namespace tips {

namespace {

QString html(const QString &text)
{
    if (Qt::mightBeRichText(text)) return text;
    QString escaped = text.toHtmlEscaped();
    escaped.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    return escaped;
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
            const Parts parts = split(tooltip);
            // one length only: Qt shows it as it always did
            if (parts.full.isEmpty()) return false;
            auto *help = static_cast<QHelpEvent *>(event);
            m_widget = widget;
            m_position = help->globalPos();
            m_parts = parts;
            m_full = QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier;
            show();
            help->accept();
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            // A key event is offered to the focus widget and then to each of
            // its parents, each time through this filter: act on it once.
            if (key->key() != Qt::Key_Alt || key->isAutoRepeat()) return false;
            if (key == m_lastKey && key->timestamp() == m_lastTimestamp) return false;
            m_lastKey = key;
            m_lastTimestamp = key->timestamp();
            if (!m_widget || !QToolTip::isVisible() || QToolTip::text() != m_shown) return false;
            if (!m_widget->rect().contains(m_widget->mapFromGlobal(QCursor::pos()))) return false;
            m_full = !m_full;
            show();
        }
        return false;
    }

private:
    void show()
    {
        QString text = html(m_full ? m_parts.full : m_parts.brief);
        if (!m_full)
            text += QStringLiteral("<div style=\"color:#9a9a9a; margin-top:4px;\">Press Alt for details</div>");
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
    QString m_shown;
    const QKeyEvent *m_lastKey = nullptr;
    quint64 m_lastTimestamp = 0;
};

} // namespace

void install(QApplication &app)
{
    app.installEventFilter(new Filter(&app));
}

} // namespace tips
