#include "Tooltips.h"

#include <QApplication>
#include <QCursor>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QTextDocument>
#include <QToolTip>
#include <QWidget>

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
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress
            || event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() != Qt::Key_Alt || !shown()) return false;
            // Alt is the tooltip's while it shows: the menu bar would take
            // a lone Alt press and release as "open the menus", and the
            // focus moving to it hides the tooltip.
            if (key->isAutoRepeat()) return true;
            const bool down = event->type() != QEvent::KeyRelease;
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
        QString text = html(m_full ? m_parts.full : m_parts.brief);
        if (!m_full)
            text += QStringLiteral("<div style=\"color:#9a9a9a; margin-top:4px;\">Hold Alt for details</div>");
        // <qt> makes it rich text whatever it starts with, wrapped to a
        // readable width
        text = QStringLiteral("<qt>") + text + QStringLiteral("</qt>");
        m_shown = text;
        QToolTip::showText(m_position, text, m_widget);
    }

    QPointer<QWidget> m_widget;
    QPoint m_position;
    Parts m_parts;
    bool m_full = false;
    QString m_shown;
};

} // namespace

void install(QApplication &app)
{
    app.installEventFilter(new Filter(&app));
}

} // namespace tips
