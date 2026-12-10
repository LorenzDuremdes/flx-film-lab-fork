#pragma once

#include "PsfAtlas.h"

#include <QString>
#include <QStringList>

#include <map>
#include <optional>
#include <set>
#include <vector>

struct LensSimulation;

// The lens list's rules, apart from any widget (the Lens panel's Optical
// profile menu and the lens browser, LensBrowser.h): each lens's format
// label, the short list, search, the browser's filters with their counts,
// sorting and its group headings. Reads PsfInfo only, so it never traces a
// lens; port-checks tests it.
namespace lenslib {

// The ten Lens format keys (lensFormats), small to large.
QStringList formatKeys();
// "35 mm", "6x6", "half/cine": the short label of a lensFormats key, the key
// itself for one it does not know.
QString formatLabel(const QString &key);
// The diagonal of a lensFormats key's frame, mm; 0 for one it does not know.
double formatDiagonal(const QString &key);
// A lens's format label in a row: its own format, or the range of the formats
// it was made for ("4x5-5x7"); empty for an imported profile without one.
QString rowLabel(const PsfInfo &lens);
// The lensFormats key the lens is used on: the Lens format chosen, else the
// film format's frame ("35 mm" film is 35mm, 120 is 6x9). Empty for the
// profile's own design format ("native").
QString effectiveFormat(const LensSimulation &lens, const std::string &filmFormat);
// The line that says what happens to the lens's format, at the head of its
// description: "Made for 6x6. Simulated on 6x6, with the lens at its own size."
// Empty for a lens with no format of its own.
QString formatLine(const PsfInfo &lens, const QString &usedOn, double designDiagonalUsed = 0);
// The lens's own format, the first it was made for; empty if none.
QString ownFormat(const PsfInfo &lens);

// What a lens counts as in the list's filters.
QString eraOf(const PsfInfo &lens);       // "before 1890", "1890-1929", ...; empty without a year
QString angleOf(const PsfInfo &lens);     // "ultra-wide" .. "telephoto", from the diagonal angle of view
QString speedOf(const PsfInfo &lens);     // "f/1.4 and faster" .. "slower than f/4.5"
QString sharpnessOf(const PsfInfo &lens); // the audit's class, or "not modelled"
double angleOfView(const PsfInfo &lens);  // diagonal, degrees; 0 when unknown
// The focal length on the lens's own format, mm: the design's, scaled from
// the diagonal it was entered on to its own format's.
double ownFocalLength(const PsfInfo &lens);
// Real lens data: a patent's or a book's prescription, or a measured lens.
bool isRealData(const PsfInfo &lens);
// "reconstruction", "model", "look" or empty: the row's label beside the
// format for what is not real lens data.
QString kindLabel(const PsfInfo &lens);
// Display names of design types and traits ("double-gauss" -> "Double Gauss").
QString designName(const QString &type);
QString traitName(const QString &trait);

// Every term (split at spaces) occurs in the lens's name, maker, designer,
// year, design type, camera, formats, traits or patent number; case ignored.
// An empty search matches every lens.
bool matches(const PsfInfo &lens, const QString &search);

// The browser's filters. Within a filter its options are alternatives (or);
// between filters every one must hold (and). An empty set: no filter.
enum class Facet { Format, Era, Angle, Speed, Design, Character, Sharpness };
constexpr int kFacetCount = 7;
QString facetName(Facet facet);
struct Filters {
    std::map<Facet, std::set<QString>> chosen;
    bool realOnly = false;
    QString search;
    bool empty() const;
};
// The values of `facet` a lens has: its formats, its traits, or one value.
// "current" in the Format filter stands for the Lens format in use.
QStringList valuesOf(const PsfInfo &lens, Facet facet);
// Every option of a filter in the order the browser lists them (fixed
// lists, then the design types and traits the lenses have).
QStringList optionsOf(Facet facet, const std::vector<PsfInfo> &lenses);
QString optionName(Facet facet, const QString &option);
bool passes(const PsfInfo &lens, const Filters &filters, const QString &currentFormat,
            std::optional<Facet> skip = std::nullopt);
// How many lenses would be left with `option` chosen in `facet`, the other
// filters as they are (the counts beside each option).
int countWith(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat, Facet facet,
              const QString &option);

enum class SortKey { Format, Year, Name, Angle, Speed, Sharpness };
constexpr int kSortCount = 6;
QString sortName(SortKey key);
// One row of the list: a heading (id empty) or a lens (index into the lenses).
struct Row {
    QString heading;
    int lens = -1;
    bool isHeading() const { return lens < 0; }
};
// The lenses that pass, sorted, under the headings the sort groups them by:
// by format with the current Lens format's group first, by era, by angle of
// view class, by speed, by sharpness, none by name. A heading counts its
// lenses: "35 mm (current Lens format) · 14".
std::vector<Row> arrange(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat,
                         SortKey key, bool ascending);
// How many lenses pass, of all.
int countPassing(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat);

// The browser's filters and sort as one line of text, to keep between
// launches; the search is not kept.
QString storeState(const Filters &filters, SortKey key, bool ascending);
void readState(const QString &text, Filters &filters, SortKey &key, bool &ascending);

// The Optical profile menu's short list (after Custom Lens): Favourites, in
// their order; Recent, the last chosen that are not favourites, at most 5;
// Base lenses of the current Lens format (those of every format with
// `allBase`, or when the current one has none), grouped by format. The lens
// in use is always listed: among Recent when it is in none of them.
struct ShortGroup {
    QString heading;
    std::vector<int> lenses; // indexes into the lenses
};
std::vector<ShortGroup> shortList(const std::vector<PsfInfo> &lenses, const QStringList &favourites,
                                  const QStringList &recent, const QString &currentFormat, bool allBase,
                                  const QString &currentId);

} // namespace lenslib
