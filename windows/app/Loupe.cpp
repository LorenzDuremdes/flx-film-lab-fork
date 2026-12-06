#include "Loupe.h"

#include "AppSettings.h"


#include <algorithm>
#include <cmath>

namespace loupe {

namespace {
// the magnifications loupes for negatives and slides are made in: Peak and
// Kaiser 2x, Rodenstock 3x, Peak, Kaiser and Rodenstock 4x, Peak 5x,
// Rodenstock 6x, Peak and Kaiser 8x, Schneider 10x, Peak's 8-16x zoom at 16x
const std::vector<double> kMagnifications = {2, 3, 4, 5, 6, 8, 10, 16};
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

double Scale::zoom(double magnification) const
{
    if (magnification <= 0)
        return 1;
    return magnification * fitted;
}

double Scale::magnificationOf(double z) const
{
    return valid() ? z / fitted : 0;
}

std::vector<double> steps(const Scale &scale, Vocabulary v)
{
    std::vector<double> out;
    if (!scale.valid())
        return kMagnifications;
    const bool pixel = v == Vocabulary::Photographic;
    for (double m : kMagnifications) {
        const double z = scale.zoom(m);
        if (z > kMostZoom)
            continue;
        if (pixel && z > 1 / 1.2 && z < 1.2)
            continue;               // the 100% step stands in for it
        out.push_back(m);
    }
    if (pixel && 1 > scale.fitted * 1.02)
        out.push_back(0);
    std::stable_sort(out.begin(), out.end(), [&](double a, double b) { return scale.zoom(a) < scale.zoom(b); });
    if (out.empty())                // a window that already shows more than 800%
        out.push_back(pixel ? 0 : kMagnifications.back());
    return out;
}

double effective(const Scale &scale, double current, Vocabulary v)
{
    const std::vector<double> s = steps(scale, v);
    if (std::find(s.begin(), s.end(), current) != s.end() || !scale.valid())
        return current;
    return *std::min_element(s.begin(), s.end(), [&](double a, double b) {
        return std::abs(std::log(scale.zoom(a) / scale.zoom(current)))
            < std::abs(std::log(scale.zoom(b) / scale.zoom(current)));
    });
}

double next(const Scale &scale, double current, bool up, Vocabulary v)
{
    const std::vector<double> s = steps(scale, v);
    const double from = effective(scale, current, v);
    auto at = std::find(s.begin(), s.end(), from);
    if (at == s.end())
        return from;
    if (from != current && scale.valid() && (scale.zoom(from) > scale.zoom(current)) == up)
        return from;                // the nearest step already lies that way
    if (up)
        return at + 1 == s.end() ? from : *(at + 1);
    return at == s.begin() ? from : *(at - 1);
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
