#pragma once

#include "Packs.h"
#include "PsfAtlas.h"
#include "Recipe.h"

#include <cctype>
#include <cstring>
#include <string>
#include <vector>

// What the comment in an exported picture or clip says (Settings, General;
// the Mac's Exporter.ExportComment): "Edited with Post-Analog Film Lab.", then the
// film profile, the paper or print film, the camera filter. All four unless
// set otherwise; with none, nothing is written there, and a camera's own
// description stays.
struct ExportComment {
    bool editedWith = true, film = true, paper = true, filter = true;
    bool lens = true;   // the lens of the lens simulation, when it is on
    bool operator==(const ExportComment &) const = default;
    static ExportComment none() { return {false, false, false, false, false}; }
};

// What made a file, for its metadata (Exporter.Provenance on the Mac): FLX
// Film Lab and its version as the software, and the comment `comment` asks
// for, in the names the pickers show: "Edited with Post-Analog Film Lab. Film
// profile: Kodak Tri-X 400; camera filter: Red, Wratten 25; paper: Ilford
// Multigrade RC Deluxe". A print on a motion picture print film names its
// print film; a film seen as it is, a slide on the light table or an instant
// print, names no paper. Without the credit it starts at the first part
// asked for, "Film profile: Kodak Tri-X 400; ...". The description is empty
// when `comment` asks for nothing. Plain ASCII.
struct Provenance {
    std::string software, description;
};

// The lens's name alone, for the comment: the optical profile's, "Soft
// Focus Portrait", or the Custom Lens preset's. Plain ASCII.
inline std::string lensDescription(const Recipe &recipe)
{
    const LensSimulation &l = recipe.lens;
    if (!l.profileId.empty()) {
        for (const PsfInfo &p : psf::catalog(QString::fromStdString(l.profileId)))
            if (p.id.toStdString() == l.profileId) return p.name.toLatin1().toStdString();
        return "imported lens profile";
    }
    return l.preset >= 0 && l.preset < 8 ? lensPresets[l.preset] : "Custom Lens";
}

// The lens for an exported file's name, after the film's: its name without
// the year, spaces or characters a file name cannot hold ("Sonnar 5 cm f/1.5
// (1932)" gives "Sonnar5cmf1.5"); empty while the lens is off.
inline std::string lensFileName(const Recipe &recipe)
{
    if (!recipe.lens.enabled || !recipe.lens.active()) return {};
    std::string name = lensDescription(recipe);
    if (const size_t open = name.rfind(" ("); open != std::string::npos && name.back() == ')')
        name.erase(open);
    std::string out;
    for (char c : name)
        if (!std::isspace(static_cast<unsigned char>(c)) && !std::strchr("/\\:*?\"<>|", c)) out += c;
    return out;
}

inline Provenance provenance(const Recipe &recipe, PackLibrary &packs, const std::string &version,
                             const ExportComment &comment = {})
{
    auto name = [&packs](const std::string &stock) {
        try {
            return packs.pack(stock).name;
        } catch (const std::exception &) {
            return stock;
        }
    };
    Provenance p;
    p.software = version.empty() ? "Post-Analog Film Lab" : "Post-Analog Film Lab " + version;
    std::vector<std::string> parts;
    // lens only: no film, filter or paper took part
    if (comment.film && !recipe.lensOnly)
        parts.push_back("Film profile: " + name(recipe.filmStock));
    bool direct = recipe.scanFilm.value_or(false);
    try {
        const ProfilePack &film = packs.pack(recipe.filmStock);
        direct = film.isViewedDirectly(recipe.scanFilm);
        if (const LensFilterRef *filter = film.lensFilter(recipe.lensFilter); filter && comment.filter && !recipe.lensOnly)
            parts.push_back("camera filter: " + filter->designation());
    } catch (const std::exception &) {
    }
    // a slide on the light table and an instant print, the print itself, are
    // seen as they are: no paper to name
    if (comment.paper && !direct && !recipe.lensOnly) {
        bool motionPicture = false;
        try {
            motionPicture = packs.pack(recipe.printStock).isMotionPicture();
        } catch (const std::exception &) {
        }
        parts.push_back((motionPicture ? "print film: " : "paper: ") + name(recipe.printStock));
    }
    if (comment.lens && recipe.lens.active())
        parts.push_back("lens: " + lensDescription(recipe));
    if (!parts.empty())
        parts.front()[0] = char(std::toupper(static_cast<unsigned char>(parts.front()[0])));
    if (comment.editedWith)
        p.description = "Edited with Post-Analog Film Lab.";
    for (size_t i = 0; i < parts.size(); ++i)
        p.description += (i ? "; " : p.description.empty() ? "" : " ") + parts[i];
    return p;
}
