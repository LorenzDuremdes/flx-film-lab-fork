#pragma once
#include "Setup.h"
#include <QStringList>
#include <memory>

struct PsfSlice {
    std::vector<Vec4> data;
    int taps = 0;
    double supportPerDiagonal = 0;
    double diagonalMm = 0; // the image diagonal the profile was designed for
    // Corner illumination relative to the centre at this aperture and focus,
    // in stops (negative or zero). Each field cell's .y holds the curve.
    double cornerEV = 0;
};
struct PsfInfo {
    QString id, name, category, attribution, source, license, assumptions;
    double apertureMin = 0, apertureMax = 0, focusMin = 0, focusMax = 0, defaultPupilShading = 0;
};
namespace psf {
// Set at startup when --library supplies an isolated application directory.
void setUserDirectory(const QString &path);
bool isLegacy(const QString &id);
std::vector<PsfInfo> catalog(const QString &currentLegacy = {});
QString importFile(const QString &path); // returns immutable content ID, throws on invalid profiles
std::shared_ptr<const PsfSlice> slice(const QString &id, double aperture, double focusM);
}
