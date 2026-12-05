#pragma once
#include "Setup.h"
#include <QStringList>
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
    bool hasCast() const { return cast[0] != 1 || cast[1] != 1 || cast[2] != 1; }
    bool empty() const { return distortion.empty() && lateralRed.empty() && veilingGlare <= 0 && !hasCast(); }
};
struct PsfSlice {
    std::vector<Vec4> data;
    int taps = 0;
    double supportPerDiagonal = 0;
    double diagonalMm = 0; // the image diagonal the profile was designed for
    double focalLengthMm = 0, apertureMax = 0; // the design's focal length; its largest sampled f-number
    // Corner illumination relative to the centre at this aperture and focus,
    // in stops (negative or zero). Each field cell's .y holds the curve.
    double cornerEV = 0;
    LensCharacter character;
};
struct PsfInfo {
    QString id, name, category, attribution, source, license, assumptions;
    QString description; // release year and what the lens is known for; may be empty
    double apertureMin = 0, apertureMax = 0, focusMin = 0, focusMax = 0, defaultPupilShading = 0;
    double diagonalMm = 0; // the image diagonal the profile was designed for
    bool softFocusRing = false; // traced at several soft-focus ring positions (softFocus axis)
    LensCharacter character;
};
namespace psf {
// Set at startup when --library supplies an isolated application directory.
void setUserDirectory(const QString &path);
bool isLegacy(const QString &id);
std::vector<PsfInfo> catalog(const QString &currentLegacy = {});
QString importFile(const QString &path); // returns immutable content ID, throws on invalid profiles
// softFocus: the soft-focus ring, 0 sharp to 1 softest; ignored by profiles without one.
std::shared_ptr<const PsfSlice> slice(const QString &id, double aperture, double focusM, double softFocus = 1);
}
