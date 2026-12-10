#pragma once

#include <QRegularExpression>
#include <QString>

class QApplication;

// Tooltips in two lengths: hovering shows a short one, and holding Alt
// while it shows switches to the full text; releasing Alt goes back.
//
// A tooltip string carries both, the short part first, separated by an
// invisible record separator (tips::text). A tooltip without one that is
// long and has more than one sentence shows its first sentence on hover and
// all of it with Alt, so texts nobody split read in full but start short.
// Short tooltips show as they are. Holding Alt when a tooltip appears shows
// the full text straight away, and so does every tooltip with Full tooltip
// text on in Settings (fullTooltips in AppSettings).
//
// The texts are QtCore only, so the command-line tools that share the
// sliders' names (Vocabulary) build without widgets; install() is the app's.
namespace tips {

// ASCII's record separator: never typed, never drawn
inline constexpr char16_t kSeparator = 0x1E;
// A tooltip without a short part longer than this shows its first sentence
// on hover (about two lines of a tooltip).
inline constexpr int kLong = 160;

// A tooltip with a short and a full text. The full text stands on its own:
// it is shown instead of the short one, not under it.
inline QString text(const QString &brief, const QString &full)
{
    if (full.isEmpty() || full == brief) return brief;
    return brief + QChar(kSeparator) + full;
}

// A tooltip that shows its full text on hover, without a short one: for a
// control whose short text already shows beside it.
inline QString wholeText(const QString &full)
{
    return full.isEmpty() ? full : QString(QChar(kSeparator)) + full;
}

// The tooltip's two parts: the short text and the full one (empty when the
// tooltip has only one length).
struct Parts {
    QString brief, full;
};

// The first sentence of a long text, or nothing where that would save
// little.
inline QString firstSentence(const QString &text)
{
    // a full stop followed by a space or line break and a capital, a digit
    // or a bracket: "f/2.8" stays inside its sentence
    // (or the ** that opens a bold option name)
    static const QRegularExpression end(QStringLiteral("[.!?](?=\\s+[A-Z0-9(*])"));
    for (auto it = end.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const int at = int(m.capturedEnd());
        if (at < 24) continue;
        if (text.size() - at < 40) return {};
        return text.left(at);
    }
    return {};
}

inline Parts split(const QString &tooltip)
{
    const int at = tooltip.indexOf(QChar(kSeparator));
    if (at >= 0) return {tooltip.left(at), tooltip.mid(at + 1)};
    // HTML (a tag) is left whole: its sentences are not plain text
    if (tooltip.size() > kLong && !tooltip.contains(QLatin1Char('<')))
        if (const QString first = firstSentence(tooltip); !first.isEmpty()) return {first, tooltip};
    return {tooltip, {}};
}

// The tooltip with a paragraph added to its full text only, such as how to
// reset a slider: the short text stays as it was.
inline QString withDetail(const QString &tooltip, const QString &detail)
{
    if (tooltip.isEmpty()) return detail;
    const Parts parts = split(tooltip);
    return text(parts.brief, (parts.full.isEmpty() ? parts.brief : parts.full) + QStringLiteral("\n\n") + detail);
}

// Whether a tooltip carries the markup the full text may use: **bold** for
// an option's name, or a line that starts with "- " for a list item. An
// empty line between paragraphs needs no mark.
inline bool marked(const QString &tooltip)
{
    return tooltip.contains(QLatin1String("**")) || tooltip.startsWith(QLatin1String("- "))
        || tooltip.contains(QLatin1String("\n- "));
}

// Shows every tooltip in the application this way.
void install(QApplication &app);

} // namespace tips
