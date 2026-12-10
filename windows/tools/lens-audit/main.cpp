// flxlens-audit: checks how every lens's atlas renders, with the renderer's
// own code (PsfAtlas::sample and LensSpot, lens_bokeh.comp's spot sizing in
// C++), and compares the result with a committed reference.
//
//   flxlens-audit [--designs FILE] [--profiles DIR] [--baseline FILE]
//                 [--write-baseline] [--json FILE] [--dump DIR] [ID ...]
//
// --designs         the prescriptions, traced here (default tools/optics/designs.json)
// --profiles        the shipped atlases of the lenses not in designs.json
//                   (default windows/engine/data/lens-profiles)
// --baseline        the reference (default tools/optics/audit-baseline.json)
// --write-baseline  write the results as the new reference; a lens's notes and
//                   accepted flags stay, its numbers are replaced
// --json            write the results to this file
// --dump            write the slices tools/optics/render_rig.py draws
// --index           write the lens list's numbers (tools/optics/lens-index.json):
//                   MTF50 in focus at the centre and the corner, wide open and
//                   at f/8, the sharpness class and corner fall-off wide open
// Without IDs every lens is checked. Exit 1 when a lens has a flag the
// reference does not accept for it, or a number got worse than the
// reference allows; docs/lens-checks.md explains each check.

#include "LensSpot.h"
#include "LensTracer.h"
#include "PsfAtlas.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

namespace {

struct Lens {
    QString id;        // design or file name
    QByteArray bytes;  // the .flxpsf
    bool traced = false;
};

double tanDeg(double d) { return std::tan(d * 0.0174532925199433); }

// One lens's numbers; each also listed in docs/lens-checks.md.
struct Result {
    QJsonObject numbers;
    QStringList flags;   // "kind: text"
};

// Each check: its number, which way is worse, the margin a later change may
// move it by before the audit fails, the limit a lens is flagged at, and
// whether the flag is hard (always a fault: the lens stays out of the menu)
// or soft (a number that can be the lens's character: its contact sheet is
// looked at, and if it is character the lens goes into the menu with a note).
struct Check {
    const char *key;
    bool higherIsWorse;
    double margin;       // absolute
    double flagAt;       // flag when worse than this
    bool hard;
    const char *text;    // the flag, %1 the value
};
const Check kChecks[] = {
    {"liveRays", false, 0.02, 0.25, true, "a cell keeps only %1 of its rays in the export"},
    {"previewRays", false, 0.5, 6, true, "a cell keeps only %1 rays in the preview"},
    {"widerBlursLess", true, 0.02, 0.25, true, "a wider aperture blurs %1 less out of focus, below Maximum radius"},
    {"axisPupil", false, 0.005, 0.9, false, "only %1 of the widest aperture's axial bundle reaches the image"},
    {"widerBlursLessNearFocus", true, 0.02, 0.10, false, "a wider aperture blurs %1 less near the focus"},
    {"strayRay", true, 0.2, 4.5, false, "outermost ray %1 times the spread"},
    {"shrinksAwayFromFocus", true, 0.02, 0.10, false, "blur shrinks by %1 moving away from the focus"},
    {"fieldStep", true, 0.05, 1.6, false, "blur steps %1 times between neighbouring field positions"},
    {"axisRmsStoppedUm", true, 1.0, 30, false, "axis spot %1 um RMS stopped down (35 mm equivalent)"},
    {"cornerEVOpen", false, 0.05, -4, false, "corner %1 EV wide open"},
    {"vignettingRises", true, 0.005, 0.02, false, "illumination rises %1 toward the corner"},
    {"stoppingDarkens", true, 0.005, 0.02, false, "stopping down darkens the corner by %1"},
};

std::vector<double> numbers(const QJsonObject &o, const char *key, std::vector<double> fallback = {}) {
    if (!o.contains(key)) return fallback;
    std::vector<double> out;
    for (const auto &v : o.value(key).toArray()) out.push_back(v.toDouble());
    return out;
}

Result audit(const Lens &lens, const QString &dumpDir) {
    Result result;
    const QJsonObject o = QJsonDocument::fromJson(lens.bytes).object();
    const std::vector<double> apertures = numbers(o, "aperture"), focus = numbers(o, "focusM"),
                              soft = numbers(o, "softFocus", {1});
    const int taps = o.value("taps").toInt();
    const double obstruction = o.value("character").toObject().value("pupil").toObject().value("obstruction").toDouble(0);
    const double diagonalMm = 2 * o.value("focalLengthMm").toDouble() * tanDeg(o.value("fieldDegrees").toDouble());
    // the settings: every aperture node and the stops between them
    std::vector<double> settings;
    for (size_t i = 0; i < apertures.size(); ++i) {
        settings.push_back(apertures[i]);
        if (i + 1 < apertures.size()) settings.push_back(std::sqrt(apertures[i] * apertures[i + 1]));
    }
    const int fieldSteps = 21, lookSteps = 41;
    // Maximum radius 12 % of the long edge of a 3:2 frame, in frame diagonals
    const double cap = 0.12 * 36 / std::hypot(36.0, 24.0);
    // the lens on its own format, on 6x9 and on 8x10 (defocus x 1, 2.3, 7.3 its own)
    const double formats[] = {1, 2.3, 7.3};
    const int stride = taps >= 128 ? 4 : taps >= 64 ? 2 : 1;
    double axisPupil = 1, liveRays = 1, previewRays = taps, strayRay = 0, shrinks = 0, wider = 0, widerNear = 0, fieldStep = 1,
           rises = 0, darkens = 0;
    QJsonObject dumped, where;
    // where a check's worst value lies, for its flag
    auto at = [&](const char *key, double fno, double metres, double k, double field, double look) {
        where[key] = QStringLiteral("f/%1, %2 m, format x%3, field %4, look %5")
                         .arg(fno, 0, 'g', 3).arg(metres, 0, 'g', 3).arg(k).arg(field, 0, 'g', 2).arg(look, 0, 'g', 2);
    };
    for (double s : soft) {
        for (double metres : focus) {
            std::map<int, std::vector<double>> previous, previousCut; // format -> rms of the next wider setting, and where Maximum radius cut it
            double openCorner = 1;
            for (size_t si = 0; si < settings.size(); ++si) {
                const double fno = settings[si];
                const auto slice = psf::sliceOf(lens.bytes, fno, metres, s);
                const auto &node = slice->data;
                const int nf = int(node[0].x), nd = int(node[0].y), rays0 = int(node[0].z);
                const int angles = int(node[1].y), bounds = 1 + nf + nd + (angles > 1 ? angles : 0);
                const int cells = nf * nd * std::max(angles, 1);
                int zero = 0;
                for (int d = 0; d < nd; ++d) if (std::abs(node[size_t(1 + nf + d)].x) < std::abs(node[size_t(1 + nf + zero)].x)) zero = d;
                // rays per cell, export and preview; the stray ray: outermost over spread
                double largest = 0;
                for (int c = 0; c < cells; ++c) largest = std::max(largest, double(node[size_t(rays0 + 3 * taps * cells + c)].x));
                for (int c = 0; c < cells; ++c) {
                    int live = 0, seen = 0;
                    double reach = 0;
                    for (int i = 0; i < taps; ++i) {
                        const Vec4 &r = node[size_t(rays0 + c * 3 * taps + taps + i)];
                        if (r.z <= 0) continue;
                        ++live;
                        if (((i >> 1) % stride) == 0) ++seen;
                        reach = std::max(reach, std::hypot(double(r.x / r.z), double(r.y / r.z)));
                    }
                    liveRays = std::min(liveRays, double(live) / taps);
                    previewRays = std::min(previewRays, double(seen));
                    const double spread = node[size_t(rays0 + 3 * taps * cells + c)].x;
                    if (spread > 0.02 * largest && spread > 0) strayRay = std::max(strayRay, reach / spread);
                    if (fno == apertures.front() && c < nd && c == zero && angles <= 1)
                        axisPupil = std::min(axisPupil, double(live) / taps / std::max(1 - obstruction * obstruction, 0.05));
                }
                // illumination along the field (each cell's .y at the focus plane)
                std::vector<double> ri;
                for (int f = 0; f < nf; ++f) ri.push_back(node[size_t(bounds + f * nd + zero)].y);
                for (size_t f = 1; f < ri.size(); ++f) rises = std::max(rises, ri[f] - ri[f - 1]);
                if (si == 0) openCorner = ri.back();
                else darkens = std::max(darkens, openCorner - ri.back());
                if (si == settings.size() - 1 && metres == focus[focus.size() / 2] && s == soft.back()) {
                    const double spread = node[size_t(rays0 + 3 * taps * cells + zero)].x;
                    result.numbers["axisRmsStoppedUm"] = std::round(spread * o.value("supportMm").toDouble() * 1000 *
                                                                    std::hypot(36.0, 24.0) / diagonalMm * 10) / 10;
                }
                if (si == 0 && metres == focus.front() && s == soft.back())
                    result.numbers["cornerEVOpen"] = std::round(slice->cornerEV * 100) / 100;
                if (si == settings.size() - 1 && metres == focus.front() && s == soft.back())
                    result.numbers["cornerEVStopped"] = std::round(slice->cornerEV * 100) / 100;
                // the drawn spot over field and look, on three formats
                for (int k = 0; k < 3; ++k) {
                    lensspot::Scales scales;
                    scales.sharp = slice->supportPerDiagonal;
                    const double wanted = formats[k] * scales.sharp;
                    scales.defocus = std::min(cap, wanted);
                    scales.over = wanted / scales.defocus;
                    std::vector<double> rms(size_t(fieldSteps * lookSteps)), cut(rms.size());
                    for (int fi = 0; fi < fieldSteps; ++fi)
                        for (int li = 0; li < lookSteps; ++li) {
                            const double look = -1 + 2.0 * li / (lookSteps - 1);
                            const lensspot::Spot spot = lensspot::spot(*slice, fi / double(fieldSteps - 1), std::abs(look),
                                                             look < 0 ? -1 : 1, scales);
                            rms[size_t(fi * lookSteps + li)] = spot.rms;
                            cut[size_t(fi * lookSteps + li)] = spot.limited || spot.extent > 0.97 * cap;
                        }
                    const double floor = 2e-4; // a tenth of a pixel on a 6000 px frame
                    for (int fi = 0; fi < fieldSteps; ++fi)
                        for (int side : {-1, 1}) {
                            double most = 0;
                            for (int li = lookSteps / 2; li >= 0 && li < lookSteps; li += side) {
                                const double r = rms[size_t(fi * lookSteps + li)];
                                most = std::max(most, r);
                                if (most > floor && 1 - r / most > shrinks) {
                                    shrinks = 1 - r / most;
                                    at("shrinksAwayFromFocus", fno, metres, formats[k], fi / double(fieldSteps - 1), -1 + 2.0 * li / (lookSteps - 1));
                                }
                            }
                        }
                    for (int fi = 1; fi < fieldSteps; ++fi)
                        for (int li = 0; li < lookSteps; ++li) {
                            const double a = rms[size_t(fi * lookSteps + li)], b = rms[size_t((fi - 1) * lookSteps + li)];
                            if (std::min(a, b) > 5e-4 && std::max(a, b) / std::min(a, b) > fieldStep) {
                                fieldStep = std::max(a, b) / std::min(a, b);
                                at("fieldStep", fno, metres, formats[k], fi / double(fieldSteps - 1), -1 + 2.0 * li / (lookSteps - 1));
                            }
                        }
                    // A wider aperture must blur more. Near the focus (|look| below 0.5) the
                    // atlas focuses each aperture at its own best focus (focus shift) and a
                    // curved field crosses the focus there: a soft check. Further out a hard one,
                    // from 25 %: the focus shift of old lenses with much spherical aberration
                    // reaches there too (Dagor 19 %, Color-Heliar 14 %, Planar 12 %), the
                    // fault PR 38 repaired gave 48 % and more.
                    if (const auto it = previous.find(k); it != previous.end())
                        for (size_t i = 0; i < rms.size(); ++i) {
                            const double look = -1 + 2.0 * double(i % lookSteps) / (lookSteps - 1);
                            if (std::abs(look) < 0.2 || rms[i] <= floor || cut[i] || previousCut[k][i]) continue;
                            const double less = 1 - it->second[i] / rms[i];
                            double &worst = std::abs(look) >= 0.5 ? wider : widerNear;
                            if (less > worst) {
                                worst = less;
                                at(std::abs(look) >= 0.5 ? "widerBlursLess" : "widerBlursLessNearFocus", fno, metres, formats[k],
                                   double(i / lookSteps) / (fieldSteps - 1), look);
                            }
                        }
                    previous[k] = rms;
                    previousCut[k] = cut;
                }
            }
        }
    }
    // Slices for the render checks (tools/optics/render_rig.py): wide open and
    // two stops down at the farthest focus, with the spots LensSpot predicts
    // on the rig's frame for each case it draws.
    if (!dumpDir.isEmpty()) {
        const int width = 768, height = 512;
        const double diagonal = std::hypot(double(width), double(height)), rigCap = 0.12 * width;
        for (double fno : {apertures.front(), std::min(apertures.front() * 2, apertures.back())}) {
            const auto drawn = psf::sliceOf(lens.bytes, fno, focus.back(), soft.back());
            const QString name = QStringLiteral("%1-f%2").arg(lens.id).arg(fno);
            QFile out(QDir(dumpDir).filePath(name + ".f32"));
            if (out.open(QIODevice::WriteOnly))
                out.write(reinterpret_cast<const char *>(drawn->data.data()), qint64(drawn->data.size() * sizeof(Vec4)));
            QJsonArray cases;
            for (double k : {1.0, 7.3})
                for (double bokeh : {1.0, 0.5, 0.25}) {
                    lensspot::Scales scales;
                    scales.sharp = drawn->supportPerDiagonal * diagonal;
                    const double wanted = k * scales.sharp;
                    scales.defocus = std::min(rigCap, wanted);
                    scales.over = wanted / scales.defocus;
                    scales.bokeh = bokeh;
                    QJsonArray spots;
                    for (double field : {0.0, 0.45, 0.85}) {
                        const lensspot::Spot spot = lensspot::spot(*drawn, field, 1, -1, scales);
                        spots.append(QJsonObject{{"field", field}, {"rms", spot.rms}, {"extent", spot.extent}});
                    }
                    cases.append(QJsonObject{{"format", k}, {"bokeh", bokeh}, {"sharp", scales.sharp},
                                             {"unit", scales.defocus}, {"over", scales.over}, {"spots", spots}});
                }
            dumped[name] = QJsonObject{{"lens", lens.id}, {"name", o.value("name")}, {"aperture", fno},
                                       {"focusM", focus.back()}, {"taps", taps}, {"width", width}, {"height", height},
                                       {"cases", cases}};
        }
    }
    auto put = [&](const char *key, double value, int digits) {
        const double scale = std::pow(10.0, digits);
        result.numbers[key] = std::round(value * scale) / scale;
    };
    put("axisPupil", axisPupil, 3);
    put("liveRays", liveRays, 3);
    put("previewRays", previewRays, 0);
    put("strayRay", strayRay, 2);
    put("shrinksAwayFromFocus", shrinks, 3);
    put("widerBlursLess", wider, 3);
    put("widerBlursLessNearFocus", widerNear, 3);
    put("fieldStep", fieldStep, 2);
    put("vignettingRises", rises, 3);
    put("stoppingDarkens", darkens, 3);
    result.numbers["taps"] = taps;
    for (const Check &c : kChecks) {
        if (!result.numbers.contains(c.key)) continue;
        const double v = result.numbers.value(c.key).toDouble();
        if (c.higherIsWorse ? v > c.flagAt : v < c.flagAt)
            result.flags << QStringLiteral("%1: %2%3%4").arg(c.key, c.hard ? QStringLiteral("HARD ") : QString(), QString::fromLatin1(c.text).replace("%1", QString::number(v)),
                                                         where.contains(c.key) ? " (" + where.value(c.key).toString() + ")" : QString());
    }
    if (!dumpDir.isEmpty() && !dumped.isEmpty()) {
        QFile index(QDir(dumpDir).filePath(lens.id + ".json"));
        if (index.open(QIODevice::WriteOnly)) index.write(QJsonDocument(dumped).toJson());
    }
    return result;
}

// MTF50 of a slice's in-focus spot in line pairs per picture height on the
// lens's own format (taken as 3:2), as the Lens panel's sharpness line
// computes it (Inspector::lensNote) without diffraction: the geometric MTF of
// the green rays, averaged over eight directions. 0: the spot has no blur of
// its own (a model's sharp core).
double mtf50(const PsfSlice &slice, int fieldNode) {
    const int nf = int(slice.data[0].x), nd = int(slice.data[0].y), taps = int(slice.data[0].w);
    if (taps <= 0) return 0;
    int focus = 0;
    for (int d = 0; d < nd; ++d) if (std::abs(slice.data[1 + nf + d].x) < 1e-6) focus = d;
    const size_t cell = size_t(fieldNode) * nd + focus;
    const size_t base = size_t(slice.data[0].z) + (cell * 3 + 1) * size_t(taps);
    const double toMm = slice.supportPerDiagonal * slice.diagonalMm;
    std::vector<std::array<double, 3>> rays;
    double mass = 0;
    for (int i = 0; i < taps && base + i < slice.data.size(); ++i) {
        const Vec4 &v = slice.data[base + i];
        if (v.z <= 0) continue;
        rays.push_back({v.x / v.z * toMm, v.y / v.z * toMm, v.z});
        mass += v.z;
    }
    if (mass <= 0) return 0;
    auto mtf = [&](double nu) {
        double sum = 0;
        for (int k = 0; k < 8; ++k) {
            const double a = k * 3.14159265358979 / 8, cx = std::cos(a), cy = std::sin(a);
            double re = 0, im = 0;
            for (const auto &ray : rays) {
                const double phase = 2 * 3.14159265358979 * nu * (ray[0] * cx + ray[1] * cy);
                re += ray[2] * std::cos(phase);
                im += ray[2] * std::sin(phase);
            }
            sum += std::hypot(re, im) / mass;
        }
        return sum / 8;
    };
    double f = 0.5;
    while (f < 2000 && mtf(f) > 0.5) f *= 1.01;
    if (f >= 2000) return 0;
    const double shortSide = slice.diagonalMm * 2 / std::sqrt(13.0);
    return std::round(f * shortSide);
}

// The lens list's numbers for one lens (lens-index.json), at the farthest
// focus distance it was traced at.
QJsonObject indexEntry(const Lens &lens) {
    const QJsonObject o = QJsonDocument::fromJson(lens.bytes).object();
    const std::vector<double> apertures = numbers(o, "aperture"), focus = numbers(o, "focusM");
    const double open = apertures.front(), stopped = std::clamp(8.0, apertures.front(), apertures.back());
    const auto wide = psf::sliceOf(lens.bytes, open, focus.back());
    const auto shut = psf::sliceOf(lens.bytes, stopped, focus.back());
    const int corner = int(wide->data[0].x) - 1;
    QJsonObject e;
    e["mtf50CentreOpen"] = mtf50(*wide, 0);
    e["mtf50CornerOpen"] = mtf50(*wide, corner);
    e["stoppedF"] = stopped;
    e["mtf50CentreStopped"] = mtf50(*shut, 0);
    e["mtf50CornerStopped"] = mtf50(*shut, corner);
    e["cornerEVOpen"] = std::round(wide->cornerEV * 100) / 100;
    // the Lens panel's bands (README, Sharpness of the lens in focus)
    const double centre = e["mtf50CentreOpen"].toDouble();
    e["sharpness"] = centre <= 0 ? QString() : centre < 500 ? QStringLiteral("soft") : centre < 1000 ? QStringLiteral("moderately sharp")
                   : centre < 1500 ? QStringLiteral("sharp") : QStringLiteral("very sharp");
    return e;
}

QByteArray readAll(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error(("cannot read " + path).toStdString());
    return f.readAll();
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QString designsPath = "tools/optics/designs.json", profiles = "windows/engine/data/lens-profiles",
            baselinePath = "tools/optics/audit-baseline.json", jsonPath, dumpDir, indexPath;
    bool writeBaseline = false;
    QStringList only;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args[i];
        auto value = [&]() { if (i + 1 >= args.size()) { std::fprintf(stderr, "%s needs a value\n", qPrintable(a)); std::exit(2); } return args[++i]; };
        if (a == "--designs") designsPath = value();
        else if (a == "--profiles") profiles = value();
        else if (a == "--baseline") baselinePath = value();
        else if (a == "--write-baseline") writeBaseline = true;
        else if (a == "--json") jsonPath = value();
        else if (a == "--dump") dumpDir = value();
        else if (a == "--index") indexPath = value();
        else if (a.startsWith("--")) { std::fprintf(stderr, "unknown option %s\n", qPrintable(a)); return 2; }
        else only << a;
    }
    try {
        // the lenses: traced from designs.json, then the shipped atlases of the others
        std::vector<Lens> lenses;
        const QByteArray designs = readAll(designsPath);
        QStringList traced;
        int untraceable = 0;
        for (const auto &[id, design] : lenstrace::designs(std::string_view(designs.constData(), size_t(designs.size())))) {
            const QString key = QString::fromStdString(id);
            traced << key;
            if (!only.isEmpty() && !only.contains(key)) continue;
            std::string bytes;
            try { bytes = lenstrace::generate(design); }
            catch (const std::exception &e) {
                // a hard failure; the other lenses are still audited
                std::printf("%-28s FAILS\n    !! cannot trace: %s\n", qPrintable(key), e.what());
                ++untraceable;
                continue;
            }
            lenses.push_back({key, QByteArray::fromStdString(bytes), true});
        }
        for (const QString &file : QDir(profiles).entryList({"*.flxpsf"}, QDir::Files, QDir::Name)) {
            const QString key = file.chopped(7);
            if (traced.contains(key) || (!only.isEmpty() && !only.contains(key))) continue;
            lenses.push_back({key, readAll(QDir(profiles).filePath(file)), false});
        }
        if (!dumpDir.isEmpty()) QDir().mkpath(dumpDir);
        QJsonObject baseline;
        if (QFile::exists(baselinePath)) baseline = QJsonDocument::fromJson(readAll(baselinePath)).object();
        QJsonObject results, written = baseline, index;
        int failures = untraceable;
        for (const Lens &lens : lenses) {
            const Result r = audit(lens, dumpDir);
            if (!indexPath.isEmpty()) index[lens.id] = indexEntry(lens);
            QJsonObject entry = r.numbers;
            entry["flags"] = QJsonArray::fromStringList(r.flags);
            results[lens.id] = entry;
            const QJsonObject ref = baseline.value(lens.id).toObject();
            const QJsonObject refNumbers = ref.value("numbers").toObject();
            // accepted flags, each with the reason it is the lens's character or a known fault
            const QJsonObject accepted = ref.value("accepted").toObject();
            QStringList problems;
            for (const QString &flag : r.flags)
                if (accepted.value(flag.section(':', 0, 0)).toString().trimmed().isEmpty())
                    problems << "flag not accepted in the reference: " + flag;
            for (const Check &c : kChecks) {
                if (!refNumbers.contains(c.key) || !r.numbers.contains(c.key)) continue;
                const double was = refNumbers.value(c.key).toDouble(), now = r.numbers.value(c.key).toDouble();
                if ((c.higherIsWorse ? now - was : was - now) > c.margin)
                    problems << QStringLiteral("%1 worse: %2 (reference %3)").arg(c.key).arg(now).arg(was);
            }
            if (ref.isEmpty()) problems.prepend("not in the reference");
            std::printf("%-28s %s\n", qPrintable(lens.id), problems.isEmpty() ? "ok" : ref.isEmpty() && r.flags.isEmpty() ? "ok (new)" : "FAILS");
            for (const QString &f : r.flags) std::printf("    %s%s\n", accepted.contains(f.section(':', 0, 0)) ? "accepted  " : "flag      ", qPrintable(f));
            for (const QString &p : problems) std::printf("    !! %s\n", qPrintable(p));
            // a new lens without flags passes; it is written into the reference with --write-baseline
            if (!problems.isEmpty() && !(ref.isEmpty() && r.flags.isEmpty())) ++failures;
            QJsonObject out = ref;
            out["numbers"] = r.numbers;
            if (!out.contains("accepted")) out["accepted"] = QJsonObject();
            written[lens.id] = out;
        }
        if (!jsonPath.isEmpty()) {
            QSaveFile f(jsonPath);
            if (f.open(QIODevice::WriteOnly)) { f.write(QJsonDocument(results).toJson()); f.commit(); }
        }
        if (!indexPath.isEmpty()) {
            // the lenses not audited this time keep their entries
            QJsonObject all;
            if (QFile::exists(indexPath)) all = QJsonDocument::fromJson(readAll(indexPath)).object().value("lenses").toObject();
            for (auto it = index.begin(); it != index.end(); ++it) all[it.key()] = it.value();
            QSaveFile f(indexPath);
            const QJsonObject file{{"_comment", "Written by flxlens-audit --index: the lens list's sharpness numbers "
                                                "(MTF50 in lp/ph on the lens's own format, in focus, no diffraction)."},
                                   {"lenses", all}};
            if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(file).toJson()) < 0 || !f.commit())
                throw std::runtime_error("cannot write the index");
        }
        if (writeBaseline) {
            QSaveFile f(baselinePath);
            if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(written).toJson()) < 0 || !f.commit())
                throw std::runtime_error("cannot write the reference");
            std::printf("reference written: %s\n", qPrintable(baselinePath));
            return 0;
        }
        std::printf("%d lens(es), %d fail\n", int(lenses.size()) + untraceable, failures);
        return failures ? 1 : 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "flxlens-audit: %s\n", e.what());
        return 1;
    }
}
