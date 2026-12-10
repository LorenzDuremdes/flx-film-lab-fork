#pragma once
#include "Setup.h"
#include <QStringList>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>

// Image-plane character from the trace, besides the blur: distortion and
// lateral colour per field node, veiling glare and colour cast. All optional;
// an empty curve or zero glare leaves that characteristic out.
struct LensCharacter {
    std::vector<float> field;      // field nodes, fractions of the half diagonal
    std::vector<float> distortion; // real / ideal image height - 1, per node
    std::vector<float> lateralRed, lateralBlue; // radial shift from green, fraction of the half diagonal
    double veilingGlare = 0;       // share of the light spread over the frame
    float cast[3] = {1, 1, 1};     // transmission of red, green, blue relative to green
    // The iris of the production lens, for diffraction: blade count (0 round),
    // how far the blades bow toward a circle (0 straight, 1 round), a central
    // obstruction as a fraction of the radius, and an apodization filter's
    // intensity exp(-a (r F/N)^2), r the pupil radius, F the f-number it is
    // defined at.
    bool hasPupil = false;
    int blades = 0;
    double bladeCurvature = 1, obstruction = 0, apodization = 0, apodizationF = 0;
    // Rounded blades bow out to a fixed arc, cut so the opening is about
    // round two stops below the widest aperture. Closed further, the opening
    // shrinks while the arc stays, so its sides straighten: the bulge over a
    // side's chord, relative to a circle's, falls about as the opening's
    // radius, 1/N. Stopped well down a rounded iris is a polygon again and
    // draws its stars. `widest` is the lens's widest f-number (0: unknown,
    // the curvature as given).
    double curvatureAt(double fNumber, double widest) const {
        if (!(widest > 0) || !(fNumber > 0)) return bladeCurvature;
        return bladeCurvature * std::min(1.0, 2 * widest / fNumber);
    }
    bool hasCast() const { return cast[0] != 1 || cast[1] != 1 || cast[2] != 1; }
    bool empty() const { return distortion.empty() && lateralRed.empty() && veilingGlare <= 0 && !hasCast(); }
};
struct PsfSlice {
    std::vector<Vec4> data;
    int taps = 0;
    double supportPerDiagonal = 0;
    double diagonalMm = 0; // the image diagonal the profile was designed for
    double focalLengthMm = 0, apertureMax = 0; // the design's focal length; its largest sampled f-number
    double apertureMin = 0; // its widest sampled f-number
    double focusMin = 0, focusMax = 0; // the nearest and farthest focus distance it was traced at, m
    // Corner illumination relative to the centre at this aperture and focus,
    // in stops (negative or zero). Each field cell's .y holds the curve.
    double cornerEV = 0;
    LensCharacter character;
    // What `data` holds (contentHash): the same for the same profile,
    // aperture, focus distance and soft focus whenever the slice was made.
    uint64_t content = 0;
};
struct PsfInfo {
    QString id, name, category, attribution, source, license, assumptions;
    QString description; // release year and what the lens is known for; may be empty
    double apertureMin = 0, apertureMax = 0, focusMin = 0, focusMax = 0, defaultPupilShading = 0;
    double diagonalMm = 0; // the image diagonal the profile was designed for
    double focalLengthMm = 0; // the design's focal length
    bool softFocusRing = false; // traced at several soft-focus ring positions (softFocus axis)
    // A traced patent example that passes its whole axial bundle only from
    // this f-number (designs.json axialLimit); 0 when it reaches its widest.
    double axialLimitF = 0;
    LensCharacter character;
    // The lens list's data (tools/optics/library.json and lens-index.json),
    // read without tracing; empty or 0 where a lens has none (an imported
    // profile).
    int year = 0;                 // the year the lens came out
    QString maker, designer, camera;
    QStringList madeFor;          // lensFormats keys, the lens's own format first
    QString madeForLabel;         // a historical plate size or cine format, when it differs
    QString designType;           // tessar, sonnar, double-gauss, ...
    int elements = 0, groups = 0;
    QStringList traits;           // soft-focus, swirl, soap-bubble, donut, glow, curved-field, neutral, ...
    QString patentNumber, patentExample;
    int patentPublished = 0;
    QString productMatch;         // stated, by-specification, design-family; model or look for the others
    bool base = false;            // in the short list, traced after install
    QString baseReason;
    // The f-numbers the lens itself had, widest and smallest (library.json
    // ownApertures); equal for one fixed stop, 0 where they are not recorded.
    // Profile aperture may run further, and its note says so there.
    double ownApertureWidest = 0, ownApertureSmallest = 0;
    // From flxlens-audit (lens-index.json): in focus on the lens's own
    // format, with diffraction (LensSharpness). MTF50 in line pairs per
    // picture height, averaged over the picture, at the centre and in the
    // corners; 0 where the model draws no blur of its own in focus.
    double mtf50PictureOpen = 0, mtf50PictureStopped = 0;
    double mtf50CentreOpen = 0, mtf50CornerOpen = 0, mtf50CentreStopped = 0, mtf50CornerStopped = 0;
    double stoppedF = 0;          // the aperture of the "Stopped" numbers
    double cornerEVOpen = 0;      // corner illumination wide open, EV
    QString sharpness;            // soft, moderately sharp, sharp, very sharp; empty: not modelled
};
namespace psf {
// Set at startup when --library supplies an isolated application directory.
void setUserDirectory(const QString &path);
bool isLegacy(const QString &id);
std::vector<PsfInfo> catalog(const QString &currentLegacy = {});
QString importFile(const QString &path); // returns immutable content ID, throws on invalid profiles
// Built-in lenses traced from their prescriptions are traced on first use
// and kept in the lens cache. isReady: the profile can be read without
// tracing (always true for shipped and imported atlases).
bool isReady(const QString &id);
// Traces the base lenses (designs.json "base": true) not in the cache yet,
// one after another, on a worker thread; returns how many it traces (0:
// nothing to do, progress is never called). progress runs on that thread:
// before each lens with its name, and once more with done == total at the
// end. Every other traced lens is traced when it is first chosen.
int prepareBuiltins(std::function<void(int done, int total, const QString &name)> progress);
// The built-in lenses not traced yet (the Lens Browser's grey lenses).
int untracedCount();
// Traces every built-in lens not in the cache yet, as prepareBuiltins does
// (Settings, Lenses, Trace all lenses); returns how many it traces. Setting
// *stop ends it once the lens being traced is done: progress then gets
// done < total with an empty name. The cache's limit does not remove the
// lenses this run traced.
int prepareAll(std::shared_ptr<std::atomic<bool>> stop,
               std::function<void(int done, int total, const QString &name)> progress);
// softFocus: the soft-focus ring, 0 sharp to 1 softest; ignored by profiles without one.
// A built-in lens not traced yet is traced first, which takes a second or two.
std::shared_ptr<const PsfSlice> slice(const QString &id, double aperture, double focusM, double softFocus = 1);
// Why a lens could not be traced or read (empty: it could, or it was not
// tried yet). slice() then returns nothing; the Lens panel shows this.
QString traceError(const QString &id);
// The lens cache (Settings, General, Lenses): the built-in lenses traced on
// this computer, about 3.5 MB each.
struct CacheUsage { qint64 bytes = 0; int lenses = 0; };
CacheUsage cacheUsage();
// Removes every traced lens; each is traced again when it is next used (the
// base lenses at the next start). -1 while a trace runs, nothing removed.
int clearCache();
// Keep the cache under `bytes` (0: no limit). After each trace the lenses
// used longest ago are removed first; the base lenses and the lens just
// traced stay.
void setCacheLimit(qint64 bytes);
// A slice of the profile in `bytes` (a .flxpsf), as slice() samples it, for
// tools that check atlases outside the app's lens directories
// (flxlens-audit). Throws on an invalid profile.
std::shared_ptr<const PsfSlice> sliceOf(const QByteArray &bytes, double aperture, double focusM, double softFocus = 1);
}
