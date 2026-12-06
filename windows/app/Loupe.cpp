#include "Loupe.h"

#include "AppSettings.h"

#include <QScreen>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace loupe {

namespace {
// the magnifications loupes are made in, and 30x and 50x past them
const std::vector<double> kMagnifications = {2, 3, 4, 5, 6, 8, 10, 12, 15, 22, 30, 50};
constexpr double kMostZoom = 8;     // 800%
}

std::vector<double> magnifications()
{
    std::vector<double> m = kMagnifications;
    m.push_back(0);
    return m;
}

double chosen()
{
    const double m = appSettings().value("loupeMagnification", 8.0).toDouble();
    const std::vector<double> all = magnifications();
    return std::find(all.begin(), all.end(), m) != all.end() ? m : 8.0;
}

void choose(double magnification)
{
    appSettings().setValue("loupeMagnification", magnification);
}

double screenPixelsPerMm(const QWidget *widget)
{
    const QScreen *screen = widget ? widget->screen() : nullptr;
    if (!screen)
        return 96 / 25.4;
    const double dpr = screen->devicePixelRatio();
    const QSizeF mm = screen->physicalSize();
    // a size under 5 cm is no screen's: a projector's or a missing EDID
    if (mm.width() > 50 && screen->geometry().width() > 0)
        return screen->geometry().width() * dpr / mm.width();
    return 96 * dpr / 25.4;
}

double Scale::zoom(double magnification) const
{
    if (magnification <= 0)
        return 1;
    return magnification * mmPerPixel * screenPixelsPerMm;
}

double Scale::magnificationOf(double z) const
{
    return valid() ? z / (mmPerPixel * screenPixelsPerMm) : 0;
}

std::vector<double> steps(const Scale &scale)
{
    std::vector<double> out;
    for (double m : magnifications())
        if (!scale.valid() || scale.zoom(m) <= kMostZoom)
            out.push_back(m);
    if (scale.valid())
        std::stable_sort(out.begin(), out.end(),
                         [&](double a, double b) { return scale.zoom(a) < scale.zoom(b); });
    return out;
}

double next(const Scale &scale, double current, bool up)
{
    const std::vector<double> s = steps(scale);
    if (s.empty())
        return current;
    auto at = std::find(s.begin(), s.end(), current);
    if (at == s.end()) {
        // not among them (past 800% on this picture): the nearest in zoom
        at = std::min_element(s.begin(), s.end(), [&](double a, double b) {
            return std::abs(std::log(scale.zoom(a) / scale.zoom(current)))
                < std::abs(std::log(scale.zoom(b) / scale.zoom(current)));
        });
        return *at;
    }
    if (up)
        return at + 1 == s.end() ? current : *(at + 1);
    return at == s.begin() ? current : *(at - 1);
}

QString percent(double zoom)
{
    const double p = zoom * 100;
    return p < 9.95 ? QStringLiteral("%1%").arg(p, 0, 'f', 1) : QStringLiteral("%1%").arg(std::lround(p));
}

QString times(double magnification)
{
    if (std::abs(magnification - std::round(magnification)) < 0.05 || magnification >= 20)
        return QStringLiteral("%1x").arg(std::lround(magnification));
    return QStringLiteral("%1x").arg(magnification, 0, 'f', 1);
}

QString label(const Scale &scale, double magnification, Vocabulary v)
{
    if (v == Vocabulary::Darkroom) {
        if (magnification > 0)
            return times(magnification);
        return scale.valid() ? times(scale.magnificationOf(1)) : QStringLiteral("1:1");
    }
    if (!scale.valid())
        return magnification > 0 ? times(magnification) : QStringLiteral("100%");
    return percent(scale.zoom(magnification));
}

QString otherLabel(const Scale &scale, double magnification, Vocabulary v)
{
    return label(scale, magnification, v == Vocabulary::Darkroom ? Vocabulary::Photographic : Vocabulary::Darkroom);
}

Vocabulary vocabulary()
{
    return appSettings().value("vocabulary").toString() == vocabularyName(Vocabulary::Darkroom)
        ? Vocabulary::Darkroom : Vocabulary::Photographic;
}

} // namespace loupe
