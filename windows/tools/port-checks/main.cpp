// flxport-checks: what the port decides without a picture, checked against
// what the Mac app's own checks expect (tests/app, tests/checks,
// tests/motionapp): the paper the film picker leaves the print on in either
// of Settings' rules (Recipe.pickingFilm), for Stills and Motion alike, and
// the recipe a picture starts afresh with (NewPictures); the film menu's groups
// and order, and the films Settings leaves in it; the colour films' camera
// filters; instant prints' processing and frame; what an export's comment
// says, as Settings asks (Provenance); oval gradients; the undo
// steps' names; the library and its sidecars, read and written as the Mac app
// reads and writes them (fixtures/, sidecars the Mac app wrote); a print shrunk
// to Export's long edge, to the Mac checks' own numbers; and the decoder's
// detail steps beside a bright light, which printed as specks.
//
//   flxport-checks [--packs DIR]
//
// The packs default to the Mac app's (PackLibrary::defaultDirectory). Exits 1
// if a check fails.

#include "../../app/EditHistory.h"
#include "../../app/EditNames.h"
#include "Duplicates.h"
#include "AppSettings.h"
#include "ExportRecovery.h"
#include "ImageLibrary.h"
#include "DepthMap.h"
#include "DepthPipeline.h"
#include "Diffraction.h"
#include "FocusMap.h"
#include "LensGuides.h"
#include "LensLibrary.h"
#include "LensSharpness.h"
#include "Filters.h"
#include "HEVCLevels.h"
#include "Motion.h"
#include "Packs.h"
#include "Provenance.h"
#include "NoiseProfiles.h"
#include "RawDetail.h"
#include "PsfAtlas.h"
#include "Presets.h"
#include "Recipe.h"
#include "Resampler.h"
#include "SetupBuilder.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string &message)
{
    std::printf("   %s %s\n", ok ? "ok  " : "FAIL", message.c_str());
    if (!ok)
        ++failures;
}

} // namespace

std::string joined(const std::vector<std::string> &names)
{
    std::string out;
    for (const std::string &n : names)
        out += (out.empty() ? "" : ",") + n;
    return out;
}

// The film menu: its groups in the Mac's order, and within a maker's line the
// slower film first (bake_packs.film_order, tests/app).
void groupChecks(PackLibrary &packs)
{
    std::printf("the film menu's groups and order\n");
    const std::vector<StockGroup> groups = stockGroups(packs.filmEntries(), true);
    std::vector<std::string> titles;
    for (const StockGroup &g : groups)
        titles.push_back(g.title);
    check(joined(titles) == "Colour negative,Motion picture,Colour slide,Black and white,Instant print,Glass plates",
          "the groups, instant prints last but for the historic sections: " + joined(titles));
    const std::vector<StockGroup> paperGroups = stockGroups(packs.paperEntries(), false);
    check(!paperGroups.empty() && paperGroups.back().title == "Historic papers",
          "the paper menu's historic section last: " + (paperGroups.empty() ? std::string() : paperGroups.back().title));
    auto stocks = [&](const std::string &title) {
        std::vector<std::string> out;
        for (const StockGroup &g : groups)
            if (g.title == title)
                for (const PackIndexEntry &e : g.entries)
                    out.push_back(e.stock);
        return out;
    };
    check(joined(stocks("Instant print")) == "polaroid_polacolor_559,polaroid_polapan_pro_100,polaroid_553",
          "Polacolor, then Polaroid's two black-and-white prints: " + joined(stocks("Instant print")));
    auto before = [&](const std::string &title, const std::string &a, const std::string &b) {
        const std::vector<std::string> s = stocks(title);
        const auto ia = std::find(s.begin(), s.end(), a), ib = std::find(s.begin(), s.end(), b);
        return ia != s.end() && ib != s.end() && ia < ib;
    };
    check(before("Colour slide", "fujifilm_velvia_50", "fujifilm_velvia_100")
              && before("Colour slide", "kodak_kodachrome_25", "kodak_kodachrome_64")
              && before("Colour slide", "kodak_kodachrome_64", "kodak_kodachrome_200")
              && before("Colour slide", "kodak_elite_chrome_extra_color_100", "kodak_elite_chrome_200")
              && before("Motion picture", "kodak_vision3_50d", "kodak_vision3_200t")
              && before("Motion picture", "kodak_exr_50d", "kodak_exr_200t")
              && before("Motion picture", "fujifilm_eterna_vivid_160t", "fujifilm_eterna_500t"),
          "each line of films together, slowest first");
    const std::vector<StockGroup> papers = stockGroups(packs.paperEntries(), false);
    bool noInstant = true;
    for (const StockGroup &g : papers)
        noInstant = noInstant && g.title != "Instant print";
    check(noInstant, "the paper picker has no instant prints");
    const auto &all = packs.paperEntries();
    check(paperSuits(all, "kodak_portra_endura", "kodak_ektacolor_edge") && paperSuits(all, "kodak_2383", "kodak_2393")
              && paperSuits(all, "artura_iris_glossy_1920", "velox_special_velvet_1920"),
          "a paper of the reference's kind suits the film: the reference paper link is not offered");
    check(!paperSuits(all, "kodak_portra_endura", "ilford_multigrade_rc_deluxe")
              && !paperSuits(all, "ilford_multigrade_rc_deluxe", "velox_special_velvet_1920")
              && !paperSuits(all, "artura_iris_glossy_1920", "ilford_multigrade_rc_deluxe")
              && !paperSuits(all, "kodak_portra_endura", "kodak_2383"),
          "another kind, or a historic paper for today's film and the reverse, does not");
}

// The films Settings' Films tab leaves in the Film menu (tests/app's
// filmMenu): the hidden ones kept by name, a hidden film in use listed, the
// rest in the menu's order and groups.
void filmMenuChecks(PackLibrary &packs)
{
    std::printf("the film menu leaves out the films Settings hides\n");
    const std::vector<PackIndexEntry> &all = packs.filmEntries();
    auto stocksOf = [](const std::vector<PackIndexEntry> &entries) {
        std::vector<std::string> out;
        for (const PackIndexEntry &e : entries)
            out.push_back(e.stock);
        return out;
    };
    check(filmmenu::shown(all, "", "kodak_portra_400").size() == all.size(),
          "nothing hidden: all " + std::to_string(all.size()) + " films listed");
    const std::string hidden = filmmenu::stored({"kodak_vision3_500t", "agfa_apx_25", "fujifilm_neopan_1600"});
    check(hidden == "agfa_apx_25,fujifilm_neopan_1600,kodak_vision3_500t" && filmmenu::hidden(hidden).size() == 3
              && filmmenu::hidden(",agfa_apx_25,,").size() == 1,
          "the setting keeps the hidden films' names: " + hidden);
    const std::vector<std::string> shown = stocksOf(filmmenu::shown(all, hidden, "kodak_portra_400"));
    const auto lists = [](const std::vector<std::string> &s, const std::string &stock) {
        return std::find(s.begin(), s.end(), stock) != s.end();
    };
    check(shown.size() == all.size() - 3 && !lists(shown, "agfa_apx_25") && !lists(shown, "kodak_vision3_500t"),
          "three hidden: " + std::to_string(shown.size()) + " of " + std::to_string(all.size()) + " listed");
    std::vector<std::string> rest;
    for (const PackIndexEntry &e : all)
        if (!filmmenu::hidden(hidden).count(e.stock))
            rest.push_back(e.stock);
    check(shown == rest, "the rest keep the menu's order");
    const std::vector<std::string> inUse = stocksOf(filmmenu::shown(all, hidden, "agfa_apx_25"));
    check(lists(inUse, "agfa_apx_25") && inUse.size() == all.size() - 2, "a hidden film in use stays listed");
    std::vector<std::string> motion;
    for (const StockGroup &g : stockGroups(filmmenu::shown(all, hidden, "kodak_portra_400"), true))
        if (g.title == "Motion picture")
            motion = stocksOf(g.entries);
    check(!lists(motion, "kodak_vision3_500t") && lists(motion, "kodak_vision3_250d"),
          "the menu's groups list what is left: " + std::to_string(motion.size()) + " motion picture films");
    for (const std::string stock : {"agfa_apx_100", "agfa_apx_400", "fujifilm_neopan_100_acros_ii"}) {
        bool monochrome = false;
        for (const PackIndexEntry &e : all)
            monochrome = monochrome || (e.stock == stock && e.isMonochrome());
        check(monochrome, stock + " is a black-and-white film in the menu");
    }
}

// Every colour film's camera filters (tests/checks): Kodak's 81C, Tiffen's
// 812, Kodak's 82A and 82C cooling filters and its 85 and 85B, in that order,
// the 82A opening up as the 81C does and the 82C more.
void colourFilterChecks(PackLibrary &packs)
{
    std::printf("colour films take warming, cooling and conversion filters\n");
    int films = 0, right = 0;
    std::string wrong;
    for (const PackIndexEntry &e : packs.filmEntries()) {
        // a screen plate (the Autochrome) takes no camera filter: its own is in its sensitivity
        if (e.isMonochrome() || packs.pack(e.stock).isScreenPlate())
            continue;
        ++films;
        std::vector<std::string> ids;
        double cooler = 0, coolest = 0;
        for (const LensFilterRef &f : packs.pack(e.stock).lensFilters) {
            ids.push_back(f.id);
            if (f.id == "82a")
                cooler = std::log2(f.factor);
            if (f.id == "82c")
                coolest = std::log2(f.factor);
        }
        const bool ok = joined(ids) == "81c,812,82a,82c,85,85b" && cooler > 0.3 && cooler < 0.7 && coolest > 0.6
                     && coolest < 1.0;
        right += ok ? 1 : 0;
        if (!ok)
            wrong += " " + e.stock + " (" + joined(ids) + ")";
    }
    check(films > 40 && right == films,
          std::to_string(right) + " of " + std::to_string(films)
              + " colour films take 81C, 812, 82A, 82C, 85 and 85B, the 82A opening up a third to two thirds of a "
                "stop and the 82C more" + wrong);
}

// Polaroid's peel-apart prints (tests/checks' instant prints): the three
// temperatures their sheets plot, nothing between; their own 4x5 frame; never
// printed on paper, and so named in an export's comment without one.
// The Autochrome, an additive screen plate (tools/bake/autochrome.py): seen
// on the light table whatever is asked, never backed, and its screen handed
// to print_and_scan at its real size on the plate.
void screenPlateChecks(PackLibrary &packs)
{
    std::printf("screen plates\n");
    const ProfilePack &plate = packs.pack("autochrome_lumiere");
    check(plate.isScreenPlate() && plate.isGlassPlate() && plate.isPositive() && plate.lensFilters.empty()
              && !packs.pack("nbs_1922_panchromatic_plate").isScreenPlate(),
          "the Autochrome is a glass screen plate with no camera filters; the 1922 plates are not screen plates");
    check(plate.screen && std::abs(plate.screen->area[0] + plate.screen->area[1] + plate.screen->area[2]
                                   + plate.screen->carbon - 1) < 1e-4f,
          "the granules' shares and the charcoal cover the plate");
    check(plate.isViewedDirectly(false), "seen as it is even set to print");

    SetupBuilder builder(packs);
    Recipe r;
    r.filmStock = "autochrome_lumiere";
    r.printStock = "ilford_multigrade_rc_deluxe";
    r.scanFilm = false;
    r.plateBacked = true;
    const BuiltSetup built = builder.build(r, 0, 3000, 2400);
    const RenderSetup &s = built.setup;
    const auto [frameLong, frameShort] = r.plateFrameMM();
    check(s.print.flags.w == 1 && s.print.flags2.y == 1, "read off the light table, through the additive screen");
    check(std::abs(s.print.screen.x - pixelSizeUm(3000, 2400, frameLong, frameShort)) < 1e-4f
              && std::abs(s.print.screen.y - 1000 / std::sqrt(plate.screen->grainsPerMM2)) < 1e-4f,
          "the granules' spacing in um and the frame's pixel on the plate: " + std::to_string(s.print.screen.y));
    const std::vector<float> &t = s.spectral.floats;
    check(std::abs(t[size_t(kOffPrintChannelDensity) + 3 * 50] - plate.screen->transmittance[3 * 50]) < 1e-6f,
          "the print slots hold the granules' transmittances");
    check(!s.halation.glassBacked, "exposed through its glass, so never backed");

    // Intensification multiplies the silver after development: the exposure
    // stays as it was, and the factor reaches print_and_scan.
    Recipe plain = r;
    plain.plateIntensification = 1;
    Recipe strong = r;
    strong.plateIntensification = 5;
    const RenderSetup a = builder.build(plain, 0, 3000, 2400).setup, b = builder.build(strong, 0, 3000, 2400).setup;
    check(std::abs(s.print.screenArea.w - 1.3f) < 1e-6f && a.print.screenArea.w == 1.0f && b.print.screenArea.w == 2.0f
              && a.film.scale.x == s.film.scale.x && b.film.scale.x == s.film.scale.x,
          "intensification 1.3 by default, clamped to 1 to 2, and the exposure unchanged by it");

    // The plate is calibrated: at the default intensification a correctly
    // exposed mid-grey (log E 0) passes 18 % of the clear plate's light.
    {
        const std::vector<float> &x = plate.logExposure;
        size_t j = 0;
        while (j + 2 < x.size() && x[j + 1] <= 0)
            ++j;
        const float d0 = plate.densityCurves[j * 3], d1 = plate.densityCurves[(j + 1) * 3];
        const float net = d0 + (d1 - d0) * (0 - x[j]) / (x[j + 1] - x[j]) - plate.densityMin[0];
        const float passed = std::pow(10.0f, -float(Recipe().plateIntensification) * net);
        check(std::abs(passed - 0.184f) < 0.01f,
              "a correctly exposed mid-grey passes 18 % of the clear plate at the default intensification: "
                  + std::to_string(passed));
    }

    // Ageing changes the granules as they are seen, from the fresh dyes to
    // the measured old ones, a geometric mean on the way.
    check(plate.screen->agedTransmittance.size() == plate.screen->transmittance.size(), "the screen has aged spectra");
    Recipe half = r, old = r;
    half.plateAgeing = 50;
    old.plateAgeing = 100;
    const std::vector<float> &th = builder.build(half, 0, 3000, 2400).setup.spectral.floats;
    const std::vector<float> &to = builder.build(old, 0, 3000, 2400).setup.spectral.floats;
    const size_t at = size_t(kOffPrintChannelDensity) + 3 * 20 + 2;  // blue-violet at 480 nm
    const float fresh = plate.screen->transmittance[3 * 20 + 2], aged = plate.screen->agedTransmittance[3 * 20 + 2];
    check(std::abs(to[at] - aged) < 1e-5f && std::abs(th[at] - std::sqrt(fresh * aged)) < 1e-5f && fresh != aged,
          "Ageing 100 % shows the old granules, 50 % halfway in density");
    check(builder.build(old, 0, 3000, 2400).setup.film.scale.x == s.film.scale.x, "ageing leaves the exposure as it was");
}

void instantChecks(PackLibrary &packs)
{
    std::printf("instant prints\n");
    const ProfilePack &pola = packs.pack("polaroid_553");
    const ProfilePack &portra = packs.pack("kodak_portra_400");
    check(pola.isInstantPrint() && pola.processing && !portra.isInstantPrint() && !portra.processing,
          "553 is an instant print with processing curves, Portra 400 neither");
    check(pola.processing && pola.processing->temperaturesC.size() == 3
              && pola.processingFahrenheit(std::nullopt) == 70 && pola.processingFahrenheit(12.78) == 55
              && pola.processingFahrenheit(35.0) == 95 && pola.processingFahrenheit(30.0) == 95,
          "55, 70 and 95 F, the nearest picked: 30 C is 95 F");
    const ProfilePack normal = pola.processed(std::nullopt), cold = pola.processed(12.78),
                      warm = pola.processed(30.0), hot = pola.processed(35.0);
    check(normal.densityCurves == pola.densityCurves && cold.densityCurves != pola.densityCurves
              && warm.densityCurves == hot.densityCurves && cold.densityMin == pola.densityMin,
          "each temperature its sheet's own curves, D-min the normal print's");
    const auto [l, s] = pola.frame(36, 24);
    const auto [pl, ps] = portra.frame(36, 24);
    check(std::abs(l - 117.5) < 1e-4 && std::abs(s - 88.9) < 1e-4 && pl == 36 && ps == 24,
          "553 lays the picture on its own 117.5 x 88.9 mm frame, Portra on the format's");
    check(pola.isViewedDirectly(false) && !portra.isViewedDirectly(std::nullopt)
              && !packs.pack("fujifilm_velvia_50").isViewedDirectly(false)
              && packs.pack("fujifilm_velvia_50").isViewedDirectly(std::nullopt),
          "an instant print is seen as it is even set to print; a slide only by default");

    SetupBuilder builder(packs);
    Recipe r;
    r.filmStock = "polaroid_553";
    r.printStock = "ilford_multigrade_rc_deluxe";
    r.scanFilm = false;
    const BuiltSetup at70 = builder.build(r, 0, 3000, 2400);
    r.processingTemperature = 12.78;
    const BuiltSetup at55 = builder.build(r, 0, 3000, 2400);
    check(at70.setup.print.flags.w == 1 && at55.setup.print.flags.w == 1, "never printed on paper");
    check(std::abs(at70.setup.pixelSizeUm - pixelSizeUm(3000, 2400, 117.5, 88.9)) < 1e-6f,
          "the pixel pitch is the 4x5 frame's: " + std::to_string(at70.setup.pixelSizeUm) + " um");
    check(at70.setup.curves.floats != at55.setup.curves.floats, "cold processing gives the setup its own curves");
    {
        // Halation spreads a clipped lamp's real light, about 1 / (pi c) of
        // each clipped pixel, read from the camera lens's halo; none without
        // the picture measured.
        Recipe lamps = r;
        lamps.halationEnabled = true;
        const BuiltSetup unmeasured = builder.build(lamps, 0, 3000, 2400);
        lamps.lens.scene = LensSceneLight{0, -6, {0.02, 0.02, 0.02}, 1.5};
        const BuiltSetup measured = builder.build(lamps, 0, 3000, 2400);
        lamps.lens.photoFNumber = 8;
        lamps.lens.photoWidestAperture = 1.8;
        const BuiltSetup stopped = builder.build(lamps, 0, 3000, 2400);
        const float g = measured.setup.halation.lampGain;
        check(unmeasured.setup.halation.lampGain == 0 && std::abs(g - 1 / (3.14159265f * float(lensHaloC))) < 0.1f &&
                  std::abs(measured.setup.halation.lampPeak - std::exp2(1.5f)) < 1e-4f &&
                  stopped.setup.halation.lampGain > 5 && stopped.setup.halation.lampGain < 200,
              "halation draws a clipped lamp's light from the camera lens's halo: x" + std::to_string(g) + ", f/8 x" +
                  std::to_string(stopped.setup.halation.lampGain));
        // and fades it on clipped areas larger than a lamp: K = R1^2 / (2 sigma^2)
        check(unmeasured.setup.halation.lampAreaK == 0 && std::abs(measured.setup.halation.lampAreaK - 0.0556f) < 1e-3f,
              "halation's Lamp light fades on large clipped areas: K " +
                  std::to_string(measured.setup.halation.lampAreaK));
        // the stars' weight: 1 on a lamp, nothing inside a large clipped area
        LampThumbnail t;
        t.width = 250;
        t.height = 167;
        t.light.assign(size_t(t.width) * t.height, 0.01f);
        t.light[size_t(30) * t.width + 30] = 1;
        for (int y = 80; y < 150; ++y)
            for (int x = 130; x < 220; ++x)
                t.light[size_t(y) * t.width + x] = 1;
        const std::vector<float> w = lampAreaWeights(t, 0.5);
        const float lamp = w[size_t(30) * t.width + 30], wall = w[size_t(115) * t.width + 175];
        check(lamp > 0.99f && wall < 0.01f,
              "the stars' share of a lamp's extra light: lamp " + std::to_string(lamp) + ", inside a wall " +
                  std::to_string(wall));
    }
    {
        // Diffraction stars follow the picture: at 100% a lamp's spikes are
        // lifted far beyond the physical iris, from the highlights only. They
        // are off until switched on.
        Recipe night = r;
        night.lens.enabled = true;
        night.lens.wholeImage = true; // stars come with Entire image
        night.lens.profileId = "builtin:1978-minolta-varisoft-85";
        night.lens.apertureF = 11;
        night.lens.focusMetres = 2;
        night.lens.scene = LensSceneLight{0, -6, {0.02, 0.02, 0.02}};
        const BuiltSetup off = builder.build(night, 0, 3000, 2400);
        night.lens.stars = true;
        const BuiltSetup adaptive = builder.build(night, 0, 3000, 2400);
        night.lens.starGain = 200;
        const BuiltSetup longer = builder.build(night, 0, 3000, 2400);
        night.lens.starGain = 100;
        const auto &a = adaptive.setup.lensDiffraction, &o = off.setup.lensDiffraction;
        check(!LensSimulation{}.stars && o.counts.y == 0 && o.star.x == 0 &&
                  adaptive.setup.lensDiffractionActive && a.counts.y > 0 && a.spikes[0].w > 100 &&
                  a.star.x == 1 && longer.setup.lensDiffraction.spikes[0].w > a.spikes[0].w * 2,
              "diffraction stars are off until switched on, then add highlight light beyond the physical iris: x" +
                  std::to_string(a.spikes[0].w + 1));
        {
            // Edits saved before the switch keep the stars their slider drew.
            QJsonObject old = recipeToJson(night);
            QJsonObject lens = old.value("lensSimulation").toObject();
            lens.remove("stars");
            old.insert("lensSimulation", lens);
            check(recipeFromJson(old).lens.stars && !recipeFromJson(recipeToJson(Recipe{})).lens.stars,
                  "older edits keep their diffraction stars; new ones start without");
        }
        {
            // With the exposure in the metadata, 100% carries a typical
            // lamp's real light: f/2.8, 1/80 s, ISO 800 clips at about 94
            // cd/m^2, so the lamp lay about 530x above it.
            Recipe exposed = night;
            exposed.lens.starGain = 100;
            exposed.lens.advancedHighlights = true;
            exposed.lens.boost = 0;
            exposed.lens.photoFNumber = 2.8;
            exposed.lens.photoShutter = 1.0 / 80;
            exposed.lens.photoIso = 800;
            const double clip = lensClipLuminance(2.8, 1.0 / 80, 800);
            const BuiltSetup physicalScale = builder.build(exposed, 0, 3000, 2400);
            const float x = physicalScale.setup.lensDiffraction.spikes[0].w + 1;
            check(std::abs(clip - 94.08) < 0.1 && std::abs(x - lensLampLuminance / clip) < 1 &&
                      physicalScale.setup.lensDiffraction.star.x == 2,
                  "diffraction stars from the exposure: per lamp, at most a typical lamp's light: x" + std::to_string(x));
        }
        night.lens.wholeImage = false;
        const BuiltSetup bokehOnly = builder.build(night, 0, 3000, 2400);
        check(bokehOnly.setup.lensDiffractionActive && bokehOnly.setup.lensDiffraction.star.x == 0 &&
                  bokehOnly.setup.lensCharacterActive && bokehOnly.setup.lens.shading.x > 0 &&
                  bokehOnly.setup.lens.mask.z < 1.5 && bokehOnly.setup.lens.aperture.x > 0,
              "Outside the focus area keeps the lens's characteristics around the sharp area, without the "
              "stars' extra light");
        // Maximum radius limits the blur drawn; it is not a scale that hides
        // the aperture and the focus distance of a long lens.
        // On its own design format the Varisoft's largest blur is 7% of the
        // diagonal, below the maximum of 12% of the long edge.
        Recipe native = night;
        native.lens.format = "native";
        check(builder.build(native, 0, 3000, 2400).setup.lens.character.w == 1,
              "a blur below Maximum radius is the lens's own");
        Recipe tele = night;
        tele.lens.photoFocal35 = 2000;
        const BuiltSetup capped = builder.build(tele, 0, 3000, 2400);
        tele.lens.focusMetres = 400;
        const BuiltSetup far = builder.build(tele, 0, 3000, 2400);
        check(std::abs(capped.setup.lens.aperture.x - 3000 * LensSimulation::simpleRadiusCap / 100) < 0.01 &&
                  capped.setup.lens.character.w > 1 && far.setup.lens.character.w < capped.setup.lens.character.w / 10,
              "a long lens's blur stops at Maximum radius and still follows its focus distance: x" +
                  std::to_string(capped.setup.lens.character.w) + " and x" + std::to_string(far.setup.lens.character.w));
    }
    {
        // The print contrast a Highlight boost that follows the print reads.
        Recipe portraEndura;
        const double reference = builder.printContrast(portraEndura, std::log2(0.18));
        std::printf("print contrast, Portra 400 on Endura at grade 115: %.3f print stops per scene stop\n", reference);
        check(reference > 0.5 && reference < 4, "Portra 400 on Endura has a plausible print contrast");
        check(std::abs(builder.printContrastRatio(portraEndura, std::log2(0.18)) - 1) < 1e-6,
              "Portra 400 on Endura at the reference grade is the reference");
        Recipe harder = portraEndura;
        harder.grade = 60;
        Recipe softer = portraEndura;
        softer.grade = 160;
        const double hard = builder.printContrastRatio(harder, std::log2(0.18));
        const double soft = builder.printContrastRatio(softer, std::log2(0.18));
        std::printf("print contrast against the reference: grade 60 %.3f, grade 160 %.3f\n", hard, soft);
        check(hard > 1 && soft < 1, "a harder grade prints more contrast, a softer one less");
    }

    Recipe stillsLook;
    stillsLook.filmStock = "polaroid_polacolor_559";
    stillsLook.scanFilm = false;
    stillsLook.processingTemperature = 35.0;
    check(provenance(stillsLook, packs, "1.5.0").description
              == "Edited with Post-Analog Film Lab. Film profile: Polaroid Polacolor 559",
          "an instant print, the print itself, names no paper: " + provenance(stillsLook, packs, "1.5.0").description);
    Recipe read = recipeFromJson(recipeToJson(r));
    check(read.processingTemperature && std::abs(*read.processingTemperature - 12.78) < 1e-9
              && !recipeToJson(Recipe()).contains("processingTemperature"),
          "the temperature is saved where it is set, and left out where not");
}

// What an exported picture's comment and a clip's description say (tests/app's
// export checks): "Edited with Post-Analog Film Lab." and the film profile, its
// camera filter and the paper; a slide seen as one and an instant print name
// no paper, a motion picture film its print film; Settings' switches each
// alone, and with none on, nothing.
void commentChecks(PackLibrary &packs)
{
    std::printf("the comment in exported files\n");
    const auto said = [&](const Recipe &r, const ExportComment &c = {}) { return provenance(r, packs, "", c).description; };
    Recipe portra;
    portra.filmStock = "kodak_portra_400";
    portra.printStock = "kodak_portra_endura";
    check(said(portra) == "Edited with Post-Analog Film Lab. Film profile: Kodak Portra 400; paper: " + packs.pack("kodak_portra_endura").name
              && provenance(portra, packs, "").software == "Post-Analog Film Lab"
              && provenance(portra, packs, "2.1.0").software == "Post-Analog Film Lab 2.1.0",
          "the film and its paper, Post-Analog Film Lab and its version as the software: " + said(portra));
    {
        Recipe lensed = portra;
        lensed.lens.enabled = true;
        lensed.lens.profileId = "builtin:05-soft-focus";
        lensed.lens.apertureF = 8;
        lensed.lens.format = "8x10";
        const std::string withLens = said(lensed);
        check(withLens.size() > 27 && withLens.substr(withLens.size() - 27) == "; lens: Soft Focus Portrait",
              "the lens is named in the comment, by its name alone: " + withLens);
        ExportComment noLens;
        noLens.lens = false;
        check(said(lensed, noLens).find("lens:") == std::string::npos, "and left out when switched off");
    }
    Recipe slide;
    slide.filmStock = "fujifilm_provia_100f";
    slide.printStock = "kodak_portra_endura";
    check(said(slide) == "Edited with Post-Analog Film Lab. Film profile: Fujifilm Provia 100F",
          "a slide viewed as one names no paper: " + said(slide));
    slide.lensFilter = "81c";
    const LensFilterRef *warming = packs.pack("fujifilm_provia_100f").lensFilter("81c");
    check(warming && said(slide) == "Edited with Post-Analog Film Lab. Film profile: Fujifilm Provia 100F; camera filter: "
                                        + warming->designation(),
          "and goes from the film straight to its camera filter: " + said(slide));
    slide.scanFilm = false;
    check(said(slide).ends_with("; paper: " + packs.pack("kodak_portra_endura").name),
          "printed on paper, a slide names it: " + said(slide));
    Recipe cine;
    cine.filmStock = "kodak_vision3_250d";
    cine.printStock = "kodak_2383";
    check(said(cine) == "Edited with Post-Analog Film Lab. Film profile: " + packs.pack("kodak_vision3_250d").name
                            + "; print film: " + packs.pack("kodak_2383").name,
          "a motion picture film names its print film: " + said(cine));
    Recipe red;
    red.filmStock = "kodak_tri_x_400";
    red.printStock = "ilford_multigrade_rc_deluxe";
    red.lensFilter = "red";
    const LensFilterRef *filter = packs.pack("kodak_tri_x_400").lensFilter("red");
    const std::string paper = packs.pack("ilford_multigrade_rc_deluxe").name;
    check(filter && said(red) == "Edited with Post-Analog Film Lab. Film profile: Kodak Tri-X 400; camera filter: "
                                     + filter->designation() + "; paper: " + paper,
          "the film, its filter and the paper: " + said(red));
    check(said(red, {true, true, false, false}) == "Edited with Post-Analog Film Lab. Film profile: Kodak Tri-X 400"
              && said(red, {true, false, true, false}) == "Edited with Post-Analog Film Lab. Paper: " + paper
              && filter && said(red, {true, false, false, true}) == "Edited with Post-Analog Film Lab. Camera filter: " + filter->designation()
              && said(red, ExportComment::none()).empty() && provenance(red, packs, "", ExportComment::none()).software == "Post-Analog Film Lab",
          "each switch alone, and nothing with none on (Post-Analog Film Lab still the software)");
    check(filter && said(red, {false, true, true, true}) == "Film profile: Kodak Tri-X 400; camera filter: " + filter->designation()
                                                               + "; paper: " + paper
              && said(red, {false, false, true, false}) == "Paper: " + paper
              && said(red, {true, false, false, false}) == "Edited with Post-Analog Film Lab.",
          "without the credit it starts at the film, and the credit alone stands alone: " + said(red, {false, true, true, true}));
}

// Ovals in Graduated Exposure (tests/checks' ovals, tests/app's): the Mac's
// JSON, with gradients saved before ovals loading as linear ones; the weight
// inside, at the feather and outside; three vec4 a gradient in the setup.
void ovalChecks(PackLibrary &packs)
{
    std::printf("oval gradients\n");
    const QByteArray mac = R"({"filmStock": "kodak_portra_400", "printStock": "kodak_portra_endura",
        "exposureGradients": [
          {"id": "A", "name": "Oval 1", "points": [[0.5, 0.5], [0.75, 0.5], [0.5, 0.75]], "exposureEV": 1,
           "enabled": true, "shape": "oval", "feather": 0.3, "inverted": true},
          {"id": "B", "name": "Gradient 2", "points": [[0.5, 0.3], [0.5, 0.55]], "exposureEV": -1, "enabled": true}]})";
    const Recipe r = recipeFromJson(QJsonDocument::fromJson(mac).object());
    check(r.gradients.size() == 2 && r.gradients[0].isOval() && r.gradients[0].points == 3
              && r.gradients[0].featherAmount() == 0.3 && r.gradients[0].isInverted()
              && !r.gradients[1].isOval() && !r.gradients[1].shape && !r.gradients[1].feather,
          "the Mac's oval loads, and a gradient saved before ovals is a linear one");
    const QJsonArray written = recipeToJson(r).value("exposureGradients").toArray();
    check(recipeFromJson(recipeToJson(r)).gradients == r.gradients
              && written[0].toObject().value("shape").toString() == "oval"
              && !written[1].toObject().contains("shape") && !written[1].toObject().contains("feather"),
          "written back the same, the optionals only where set");

    ExposureGradient g = r.gradients[0];
    g.inverted.reset();
    // a 1000 x 1000 frame: centre (500, 500), axes 250 px
    check(std::abs(g.exposureAt(500, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 0.7 * 250, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 250, 500, 1000, 1000)) < 1e-9
              && std::abs(g.exposureAt(500 + 0.85 * 250, 500, 1000, 1000) - 0.5) < 1e-9,
          "full inside the oval shrunk by its feather, half midway, none at the oval");
    g.inverted = true;
    check(std::abs(g.exposureAt(500, 500, 1000, 1000)) < 1e-9 && std::abs(g.exposureAt(50, 50, 1000, 1000) - 1) < 1e-9,
          "inverted: none inside, all outside");
    g.feather = 0;
    g.inverted.reset();
    check(std::abs(g.exposureAt(500 + 0.999 * 250, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 1.001 * 250, 500, 1000, 1000)) < 1e-9,
          "feather 0 is a hard edge");
    ExposureGradient flat = g;
    flat.cx = flat.bx;
    flat.cy = flat.by;
    check(!ovalWeight(1, 1, 250, 0, 250, 0, 0.5, false) && flat.exposureAt(500, 500, 1000, 1000) == 0,
          "an oval with no area does nothing");

    SetupBuilder builder(packs);
    const BuiltSetup built = builder.build(r, 0, 1000, 800);
    const std::vector<Vec4> &u = built.setup.gradients;
    check(u.size() == 2 * kGradientVec4s && built.setup.film.counts.z == 2 && u[0].x == 500 && u[0].y == 400
              && u[0].z == 750 && u[1].x == 500 && u[1].y == 600 && u[2].x == 1 && u[2].y == 1
              && std::abs(u[2].z - 0.3f) < 1e-7f && u[2].w == 1 && u[5].y == 0 && u[5].z == 0.5f,
          "three vec4 a gradient in pixels: a, b; c; ev, kind, feather, side");
}

// The undo steps' names (EditNames), as tests/app checks the Mac's.
void nameChecks()
{
    std::printf("undo step names\n");
    Recipe a, b;
    ExposureGradient oval;
    oval.id = "O";
    oval.shape = GradientShape::Oval;
    oval.points = 3;
    b.gradients.push_back(oval);
    check(joined(recipeChangeNames(a, b, Vocabulary::Photographic, false)) == "Add Oval", "adding an oval");
    Recipe c = b;
    c.gradients[0].feather = 0.2;
    check(joined(recipeChangeNames(b, c, Vocabulary::Photographic, false)) == "Oval", "changing one");
    ExposureGradient linear;
    linear.id = "L";
    Recipe d = c;
    d.gradients.push_back(linear);
    check(joined(recipeChangeNames(c, d, Vocabulary::Photographic, false)) == "Add Gradient", "adding a gradient");
    Recipe e = d;
    e.processingTemperature = 35.0;
    check(joined(recipeChangeNames(d, e, Vocabulary::Photographic, false)) == "Processing Temperature",
          "the processing temperature");
    Recipe f = e;
    f.lens.masks.push_back(FocusMask{});
    Recipe g = f;
    g.lens.masks[0].amount = 40;
    check(joined(recipeChangeNames(e, f, Vocabulary::Photographic, false)) == "Add Focus Mask" &&
          joined(recipeChangeNames(f, g, Vocabulary::Photographic, false)) == "Focus Mask" &&
          joined(recipeChangeNames(g, e, Vocabulary::Photographic, false)) == "Delete Focus Mask",
          "adding, changing and deleting a focus mask");
}

// A clip export's compression, as tests/motion checks the Mac's: ProRes's
// flavours at Apple's targets, HEVC's levels from HEVC's own limits, the label
// a file gets, the titles, and looks saved before and by the Mac reading as
// they should. And the grain's settings, kept in the look.
void compressionChecks()
{
    std::printf("export compression\n");
    const ExportSettings fresh;
    check(fresh.flavour() == ProResFlavour::HQ && fresh.level() == HEVCLevel::Standard,
          "ProRes HQ and HEVC Standard until chosen");
    MotionLook old = MotionLook::initial();
    const QJsonObject oldJson = motionLookToJson(old);
    check(!oldJson.value("export").toObject().contains("proRes") && !oldJson.value("export").toObject().contains("hevcLevel")
              && !oldJson.contains("grain"),
          "nothing chosen, nothing written: a look reads as it did");
    std::vector<double> prores;
    for (ProResFlavour f : proResFlavours())
        prores.push_back(proResMegabits(f, 3840, 2160, 29.97));
    check(std::abs(prores[3] - 880) < 5 && std::is_sorted(prores.begin(), prores.end()),
          "ProRes at 4K 29.97 fps: Proxy " + std::to_string(int(prores[0])) + ", LT " + std::to_string(int(prores[1]))
              + ", 422 " + std::to_string(int(prores[2])) + ", HQ " + std::to_string(int(prores[3]))
              + " Mbit/s, Apple's targets");
    ExportSettings hevc;
    hevc.codec = ExportCodec::HEVC10;
    struct Ladder {
        int w, h;
        double fps;
        std::vector<double> rates;
        const char *name;
    };
    const Ladder ladders[] = {
        {3840, 2160, 25, {50, 100, 160, 240}, "4K 25 fps, level 5"},
        {4096, 2160, 30, {50, 100, 160, 240}, "DCI 4K 30 fps, level 5"},
        {3840, 2160, 59.94, {80, 160, 240, 480}, "4K 59.94 fps, level 5.1"},
        {3840, 2160, 120, {120, 240, 480, 800}, "4K 120 fps, level 5.2"},
        {1920, 1080, 29.97, {15, 30, 50, 100}, "HD 29.97 fps, level 4"},
        {1080, 1920, 60, {25, 50, 100, 160}, "upright HD 60 fps, level 4.1"},
        {7680, 4320, 30, {120, 240, 480, 800}, "8K 30 fps, level 6"},
        {7680, 4320, 60, {240, 480, 800, 800}, "8K 60 fps, level 6.1, and no more than 800"},
    };
    for (const Ladder &l : ladders) {
        std::vector<double> got;
        std::string shown;
        for (HEVCLevel level : {HEVCLevel::Smaller, HEVCLevel::Standard, HEVCLevel::High, HEVCLevel::Maximum}) {
            got.push_back(hevc.megabits(level, l.w, l.h, l.fps));
            shown += (shown.empty() ? "" : ", ") + std::to_string(int(got.back()));
        }
        check(got == l.rates, std::string("HEVC's levels at ") + l.name + ": " + shown + " Mbit/s");
    }
    struct Labelled {
        int w, h;
        double fps, megabits;
        const char *label;
    };
    const Labelled labels[] = {
        {3840, 2160, 29.97, 100, "High tier, level 5"}, {3840, 2160, 29.97, 104, "High tier, level 5.1"},
        {3840, 2160, 29.97, 20, "Main tier, level 5"},  {3840, 2160, 59.94, 160, "High tier, level 5.1"},
        {3840, 2160, 29.97, 300, "High tier, level 6.1"}, {1920, 1080, 25, 30, "High tier, level 4"},
    };
    for (const Labelled &l : labels) {
        const std::string got = hevclevels::label(l.w, l.h, l.fps, l.megabits).description();
        check(got == l.label, std::to_string(l.w) + "x" + std::to_string(l.h) + " at " + std::to_string(l.fps).substr(0, 5)
                                  + " fps and " + std::to_string(int(l.megabits)) + " Mbit/s is labelled " + got);
    }
    ExportSettings custom = hevc;
    custom.hevcLevel = HEVCLevel::Custom;
    custom.hevcCustomMegabits = 120;
    check(custom.megabits(1920, 1080, 24) == 120 && custom.compressionTitle() == "120 Mbit/s"
              && custom.title() == "HEVC 10-bit, 120 Mbit/s",
          "a rate of its own, whatever the clip: " + custom.title());
    custom.hevcCustomMegabits = 5000;
    check(custom.megabits(1920, 1080, 24) == 800, "and no more than 800 Mbit/s");
    ExportSettings lt;
    lt.proRes = ProResFlavour::LT;
    check(lt.title() == "ProRes 422 LT" && lt.compressionTitle() == "LT" && ExportSettings::rate(8.54) == "8.5 Mbit/s"
              && ExportSettings::rate(207.4) == "207 Mbit/s",
          "the titles: " + lt.title() + ", " + ExportSettings::rate(8.54) + ", " + ExportSettings::rate(207.4));

    // a look as the Mac writes it, with the new settings and grain
    const QByteArray mac = R"({"recipe":{},"effects":{},"input":{"levels":"From the file","matrix":"From the file"},
        "export":{"codec":"HEVC 10-bit","display":"Apple displays","proRes":"LT","hevcLevel":"Custom","hevcCustomMegabits":120},
        "grain":{"enabled":true,"gauge":"16 mm","amount":1.5,"size":2},"version":2})";
    const MotionLook read = motionLookFromJson(QJsonDocument::fromJson(mac).object());
    check(read.exportSettings.codec == ExportCodec::HEVC10 && read.exportSettings.flavour() == ProResFlavour::LT
              && read.exportSettings.level() == HEVCLevel::Custom && read.exportSettings.customMegabits() == 120
              && read.grain && read.grain->enabled && read.grain->gauge == FilmGauge::Sixteen
              && read.grain->amount == 1.5 && read.grain->size == 2,
          "a look the Mac wrote, with its compression and grain");
    const MotionLook again = motionLookFromJson(motionLookToJson(read));
    check(again == read, "and written back as it was read");
    check(!motionLookFromJson(oldJson).grain.has_value(), "an old look has no grain");

    std::printf("grain on clips\n");
    MotionGrain grain;
    check(!grain.isVisible() && grain.gauge == FilmGauge::ThirtyFive && grain.amount == 1 && grain.size == 1,
          "off, 35 mm, Amount and Size 1 until chosen");
    grain.enabled = true;
    grain.amount = 0;
    check(!grain.isVisible(), "no grain at Amount 0");
    check(filmGaugeName(FilmGauge::Sixteen) == "16 mm" && filmGaugeFrameMM(FilmGauge::Seventy).first == 52.48
              && filmGaugeFrameMM(FilmGauge::Sixteen).second == 7.41,
          "the gauges: Super 16, Super 35 and 65 mm 5-perf");
    check(FrameGrain::frameNumber(1.001, 29.97) == 30 && FrameGrain::frameNumber(0, 24) == 0
              && FrameGrain::frameNumber(std::nan(""), 24) == 0,
          "frames numbered by their time");
    PrintGrainTable table;
    table.stockSeed = 0x12345678u;
    const FrameGrain f30{&table, grain, 7, 30}, f31{&table, grain, 7, 31}, other{&table, grain, 8, 30};
    check(f30.seed() != f31.seed() && f30.seed() != other.seed()
              && f30.seed() == (0x12345678u ^ (7u * 0x9E3779B9u) ^ (30u * 0x85EBCA6Bu)),
          "each frame and each clip its own grains, seeded as the Mac seeds them");
    check(FrameGrain::clipSeedFor("/a/b/C0001.MOV") == fnv1a("C0001.MOV"), "a clip's seed is its file's name, hashed");
    MotionLook a = MotionLook::initial(), b = a;
    b.grain = MotionGrain{};
    b.grain->enabled = true;
    check(motionChangeName(a, b, false) == "Grain", "switching grain on is the undo step Grain");
}

// The Edit menu's undo and redo (app/EditHistory.h), as tests/app checks the
// Mac's: one step per gesture, a double-click reset joined to its clicks, two
// key presses two steps, named steps, and a crop's rewind.
void undoChecks()
{
    std::printf("undo and redo\n");
    struct State {
        int exposure = 0, grain = 0, crop = 0;
        bool operator==(const State &) const = default;
    } s;
    bool down = false;
    QObject context;
    EditHistory<State> h(&context, [&] { return s; }, [&](const State &v) { s = v; },
                         [](const State &a, const State &b) {
                             return a.exposure != b.exposure ? std::string("Exposure")
                                 : (a.grain != b.grain ? std::string("Grain") : std::string("Crop"));
                         },
                         [] {});
    h.mouseIsDown = [&] { return down; };
    h.joinSeconds = 0.3;
    const auto spin = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
    };
    const auto change = [&](int State::*field, int v) {
        h.note([&] { return s; });
        s.*field = v;
    };
    const auto names = [&] {
        std::string all;
        for (const auto &step : h.stacks().undo)
            all += (all.empty() ? "" : ",") + step.name;
        return all;
    };

    down = true;
    for (int v : {1, 2, 3}) {
        change(&State::exposure, v);
        spin(20);
    }
    check(!h.undoName(), "while the slider is held, the step stays open");
    down = false;
    spin(150);
    check(names() == "Exposure", "a slider dragged from press to release is one step: " + names());
    h.undo();
    check(s.exposure == 0 && h.redoName() == "Exposure", "undo puts it back where it was before the drag");
    h.redo();
    check(s.exposure == 3 && !h.redoName(), "redo does it again");

    change(&State::grain, 1);
    spin(30);
    change(&State::grain, 2);
    spin(30);
    check(names() == "Exposure,Grain,Grain", "two quick clicks or keys are two steps: " + names());

    spin(400);
    down = true;                                    // a double-click: the slider takes both clicks as moves
    change(&State::exposure, 7);
    spin(20);
    down = false;
    spin(120);
    down = true;
    change(&State::exposure, 8);
    spin(20);
    down = false;
    change(&State::exposure, 0);                    // the reset, as the button comes up
    spin(150);
    check(names() == "Exposure,Grain,Grain,Exposure" && h.stacks().undo.back().before.exposure == 3,
          "a double-click reset is one step with its clicks: " + names());

    h.named("Reset Grain", [&] { change(&State::grain, 0); });
    check(h.undoName() == "Reset Grain", "a reset is a step of its own, by its name");
    h.named("Reset Grain", [&] { change(&State::grain, 0); });
    check(h.undoName() == "Reset Grain" && h.stacks().undo.size() == 5, "and one that changes nothing is none");

    const auto mark = h.mark();
    change(&State::crop, 1);
    h.finish();
    change(&State::crop, 2);
    h.finish();
    const bool rewound = h.rewind(mark, [](const State &a, const State &b) {
        State c = a;
        c.crop = b.crop;
        return c == b;
    });
    check(rewound && h.stacks().undo.size() == 5, "a cancelled crop's steps come off the history");
    change(&State::crop, 3);
    h.finish();
    change(&State::grain, 9);
    h.finish();
    const auto before = h.mark();
    change(&State::crop, 4);
    h.finish();
    change(&State::grain, 10);
    h.finish();
    check(!h.rewind(before, [](const State &a, const State &b) { return a.grain == b.grain; })
              && h.stacks().undo.size() == 9,
          "with another change made meanwhile, nothing is rewound");

    auto other = h.swap({});
    check(!h.undoName() && other.undo.size() == 9, "another picture comes with its own history");
    h.swap(std::move(other));
    check(h.stacks().undo.size() == 9, "and going back finds this one's");
}

// The library and its sidecars (ImageLibrary.swift): what the Mac app wrote
// reads here with everything in it, what is written here reads back after a
// relaunch, of a library record and a sidecar the newer counts, and a folder
// moved is found again by its files' names and sizes.
// Duplicates (Duplicates.h, the Mac's Duplicates.swift): an item's path with
// its number, its record "A.NEF#2" and its sidecar A.NEF.2.flx; found from
// the sidecars the Mac writes, a deleted one ("removed") too; a number never
// taken twice; written as the Mac writes them.
void duplicateChecks()
{
    using Flag = ImageLibrary::Flag;
    std::printf("duplicates\n");
    const QString a = QStringLiteral("C:/Photos/Roll #1/A.NEF"), a2 = duplicates::of(a, 2);
    check(a2 == QStringLiteral("C:/Photos/Roll #1/A.NEF#2") && duplicates::number(a2) == 2 && duplicates::file(a2) == a
              && duplicates::name(a2) == QStringLiteral("A.NEF 2") && duplicates::recordName(a2) == QStringLiteral("A.NEF#2")
              && duplicates::exportStem(a2) == QStringLiteral("A-2") && duplicates::of(a2, 3) == a + QStringLiteral("#3")
              && ImageLibrary::sidecarPath(a2) == QStringLiteral("C:/Photos/Roll #1/A.NEF.2.flx")
              && ImageLibrary::sidecarPath(a) == QStringLiteral("C:/Photos/Roll #1/A.NEF.flx"),
          "a duplicate is its file's path and number: named A.NEF 2, kept as A.NEF#2 and in A.NEF.2.flx, exported as A-2");
    check(!duplicates::isDuplicate(a) && duplicates::number(QStringLiteral("C:/Photos/Roll #2")) == 0
              && duplicates::number(QStringLiteral("C:/Photos/Roll #2/A.NEF")) == 0
              && duplicates::number(QStringLiteral("C:/x/A.NEF#1")) == 0 && duplicates::number(QStringLiteral("C:/x/A.NEF#2x")) == 0
              && duplicates::number(QStringLiteral("C:/x/Roll #2.NEF")) == 0 && duplicates::file(QStringLiteral("Roll #2.NEF")) == QStringLiteral("Roll #2.NEF"),
          "a '#' in a folder's or a file's own name, or not followed by a number of 2 or more, is no duplicate");

    const QString fixtures = QStringLiteral(FLX_SOURCE_DIR "/tools/port-checks/fixtures");
    QTemporaryDir scratch;
    const QString folder = scratch.filePath(QStringLiteral("Roll"));
    QDir().mkpath(folder);
    const QString file = QDir(folder).filePath(QStringLiteral("A.NEF"));
    QFile raw(file);
    raw.open(QIODevice::WriteOnly);
    raw.write(QByteArray(100, 'x'));
    raw.close();
    // the Mac's own sidecar as duplicate 2's, and a deleted duplicate 3 as the Mac writes it
    QFile::copy(fixtures + QStringLiteral("/mac-picture.NEF.flx"), QDir(folder).filePath(QStringLiteral("A.NEF.2.flx")));
    QFile mac(fixtures + QStringLiteral("/mac-picture.NEF.flx"));
    mac.open(QIODevice::ReadOnly);
    QJsonObject deleted = QJsonDocument::fromJson(mac.readAll()).object();
    deleted.insert(QStringLiteral("removed"), true);
    deleted.remove(QStringLiteral("edits"));
    deleted.remove(QStringLiteral("flag"));
    QFile three(QDir(folder).filePath(QStringLiteral("A.NEF.3.flx")));
    three.open(QIODevice::WriteOnly);
    three.write(QJsonDocument(deleted).toJson());
    three.close();
    const QString canonicalFile = QFileInfo(file).canonicalFilePath();
    ImageLibrary library(scratch.filePath(QStringLiteral("library")));
    const auto records = library.load(folder, {{canonicalFile, 100}});
    const QString found2 = duplicates::of(canonicalFile, 2), found3 = duplicates::of(canonicalFile, 3);
    const bool two = records.count(found2) && records.at(found2).flag == Flag::Pick && records.at(found2).edits
        && records.at(found2).edits->recipe.filmStock == "kodak_ektar_100" && !records.at(found2).removed;
    const bool deletedThree = records.count(found3) && records.at(found3).removed;
    check(two && deletedThree && library.nextDuplicateNumber(canonicalFile) == 4,
          "the Mac's duplicates found from their sidecars, the deleted one kept as deleted, the next number 4");

    appSettings().setValue(ImageLibrary::sidecarsKey, true);
    library.saveDelayMs = 0;
    library.update(duplicates::of(canonicalFile, 4), [](ImageLibrary::Record &r) { r.flag = Flag::Reject; });
    library.update(found2, [](ImageLibrary::Record &r) {
        r.removed = true;
        r.edits.reset();
        r.flag.reset();
    });
    library.finishWriting();
    appSettings().setValue(ImageLibrary::sidecarsKey, false);
    const auto four = ImageLibrary::readSidecar(QDir(folder).filePath(QStringLiteral("A.NEF.4.flx")));
    QFile written(QDir(folder).filePath(QStringLiteral("A.NEF.2.flx")));
    written.open(QIODevice::ReadOnly);
    const QJsonObject removed = QJsonDocument::fromJson(written.readAll()).object();
    check(four && four->flag == Flag::Reject && removed.value(QStringLiteral("removed")).toBool()
              && !removed.contains(QStringLiteral("edits")) && !QFileInfo::exists(QDir(folder).filePath(QStringLiteral("A.NEF#4.flx"))),
          "written beside the file as the Mac writes them: A.NEF.4.flx, and \"removed\": true for one deleted");
}

void libraryChecks()
{
    using Flag = ImageLibrary::Flag;
    std::printf("the library and its sidecars\n");
    const QString fixtures = QStringLiteral(FLX_SOURCE_DIR "/tools/port-checks/fixtures");
    const auto picture = ImageLibrary::readSidecar(fixtures + "/mac-picture.NEF.flx");
    const bool pictureOK = picture && picture->flag == Flag::Pick && picture->edits
        && picture->edits->recipe.filmStock == "kodak_ektar_100" && picture->edits->recipe.printStock == "kodak_portra_endura"
        && picture->edits->recipe.exposureEV == 1.25 && !picture->edits->recipe.autoExposure
        && picture->edits->recipe.brightness == 0.1 && picture->edits->whiteBalance == WhiteBalance::Custom
        && picture->edits->customTemperature == 4300 && picture->edits->customTint == 7
        && picture->edits->recipe.gradients.size() == 1 && picture->edits->recipe.gradients[0].name == "Sky"
        && picture->edits->recipe.gradients[0].exposureEV == -0.7 && picture->edits->recipe.geometry.quarterTurns == 1
        && picture->edits->recipe.geometry.straighten == 1.5 && !picture->look;
    check(pictureOK, "a picture's sidecar the Mac app wrote: its flag, film, paper, exposure, white balance, gradient and turn");
    const auto clip = ImageLibrary::readSidecar(fixtures + "/mac-clip.MOV.flx");
    const bool clipOK = clip && clip->flag == Flag::Reject && clip->look && !clip->edits
        && clip->look->recipe.filmStock == "kodak_vision3_250d" && clip->look->recipe.printStock == "kodak_2383"
        && clip->look->recipe.brightness == -0.2 && clip->look->input.format == LogFormat::VLog
        && clip->look->effects.bloom.enabled;
    check(clipOK, "a clip's sidecar the Mac app wrote: its flag, film, print film, brightness, V-Log and bloom");

    // what is written here, in the Mac's form
    ImageLibrary::Record record{QDateTime::currentDateTimeUtc(), Flag::Pick, picture ? picture->edits : std::nullopt,
                                clip ? clip->look : std::nullopt, ImageLibrary::software()};
    const QJsonObject o = ImageLibrary::recordToJson(record);
    const QStringList keys = o.keys(), editKeys = o.value("edits").toObject().keys();
    check(QRegularExpression(QStringLiteral("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\dZ$"))
                  .match(o.value("modified").toString()).hasMatch(),
          "the time to the second in UTC, as Swift's ISO 8601 reads it: " + o.value("modified").toString().toStdString());
    check(keys == QStringList({"app", "edits", "flag", "look", "modified"})
              && editKeys == QStringList({"customTemperature", "customTint", "recipe", "whiteBalance"})
              && o.value("flag").toString() == "pick",
          "the record's keys and the settings' keys the Mac's: " + keys.join(',').toStdString());
    const auto back = ImageLibrary::recordFromJson(o);
    check(back && back->edits == record.edits && back->look == record.look && back->flag == record.flag,
          "written and read back, the same record");

    QTemporaryDir scratch;
    const QString folder = scratch.filePath("Roll 1"), libraryAt = scratch.filePath("library");
    QDir().mkpath(folder);
    auto file = [&](const QString &dir, const QString &name, int size) {
        QFile f(QDir(dir).filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            throw std::runtime_error("cannot write " + name.toStdString());
        f.write(QByteArray(size, 'x'));
        return QFileInfo(f).absoluteFilePath();
    };
    const QString a = file(folder, "A.NEF", 100), b = file(folder, "B.NEF", 200), c = file(folder, "C.MOV", 300);
    const std::vector<std::pair<QString, qint64>> files{{a, 100}, {b, 200}, {c, 300}};
    appSettings().setValue(ImageLibrary::sidecarsKey, false);
    {
        ImageLibrary library(libraryAt);
        library.load(folder, files);
        library.update(a, [&](ImageLibrary::Record &r) { r.edits = record.edits; r.flag = Flag::Pick; });
        library.update(c, [&](ImageLibrary::Record &r) { r.look = record.look; });
        library.update(b, [&](ImageLibrary::Record &r) { r.flag = Flag::Reject; });
        library.save(true);
        check(!QFileInfo::exists(ImageLibrary::sidecarPath(a)), "with the preference off, nothing beside the pictures");
    }
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(folder, files);
        check(records.size() == 3 && records[a].edits == record.edits && records[a].flag == Flag::Pick
                  && records[b].flag == Flag::Reject && !records[b].edits && records[c].look == record.look,
              "kept between launches: A's settings and pick, B's reject, C's look");

        // of a library record and a sidecar, the newer counts
        auto sidecar = [&](const QString &path, Flag flag, int seconds) {
            ImageLibrary::Record r = records[path];
            r.flag = flag;
            r.modified = r.modified.addSecs(seconds);
            QFile f(ImageLibrary::sidecarPath(path));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("cannot write a sidecar");
            f.write(QJsonDocument(ImageLibrary::recordToJson(r)).toJson());
        };
        sidecar(a, Flag::Reject, 60);
        sidecar(b, Flag::Pick, -60);
    }
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(folder, files);
        check(records[a].flag == Flag::Reject && records[b].flag == Flag::Reject,
              "a newer sidecar counts over the library, an older one not");
        library.setSavesSidecars(true);
        library.finishWriting();
        const auto beside = ImageLibrary::readSidecar(ImageLibrary::sidecarPath(c));
        check(beside && beside->look == record.look, "turned on, the preference writes every record beside its file");
        library.update(c, [&](ImageLibrary::Record &r) { r.flag = Flag::Pick; });
        library.finishWriting();
        check(ImageLibrary::readSidecar(ImageLibrary::sidecarPath(c))->flag == Flag::Pick, "and each change at once");
        // FLX_KEEP_SIDECARS=DIR: the port's sidecars kept, for the Mac app's decoder to read
        if (const QString keep = qEnvironmentVariable("FLX_KEEP_SIDECARS"); !keep.isEmpty()) {
            QDir().mkpath(keep);
            for (const QString &path : {a, c})
                QFile::copy(ImageLibrary::sidecarPath(path), QDir(keep).filePath(QFileInfo(path).fileName() + ".flx"));
        }
        appSettings().setValue(ImageLibrary::sidecarsKey, false);
        library.save(true);
    }

    // a folder moved or renamed is found again by its files' names and sizes
    const QString moved = scratch.filePath("Roll 1, moved");
    QDir().mkpath(moved);
    for (const auto &[path, size] : files)
        file(moved, QFileInfo(path).fileName(), int(size));
    const QString other = scratch.filePath("Another roll");
    QDir().mkpath(other);
    const QString d = file(other, "A.NEF", 999), e = file(other, "E.NEF", 100);
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(moved, {{QDir(moved).filePath("A.NEF"), 100}, {QDir(moved).filePath("B.NEF"), 200},
                                            {QDir(moved).filePath("C.MOV"), 300}});
        check(records.size() == 3 && records[QDir(moved).filePath("A.NEF")].edits == record.edits,
              "a folder moved finds its records again");
        auto none = library.load(other, {{d, 999}, {e, 100}});
        check(none.empty(), "a folder whose files are not those takes nothing of theirs");
        library.save(true);
    }
}

// Export's size (the Mac's tests/checks, "a print exported with a long edge"):
// the size rule, and Lanczos-3 in linear light held to the light under its
// main lobe, on the Mac checks' synthetic edge and to their numbers.
void exportRecoveryChecks()
{
    int attempts = 0, resets = 0;
    auto reset = [&] { ++resets; };
    const bool recovered = withExportRecovery(false, [&](bool &tiled) {
        ++attempts;
        if (!tiled)
            throw GpuError("uniform buffer allocation failed");
        return resets == 1;
    }, reset);
    check(recovered && attempts == 2 && resets == 1, "failed whole-frame export retries once in tiles");

    // A tile failure (forced or selected by the budget) must propagate. The
    // renderer must be clean for the next preview in both cases.
    for (bool forced : {false, true}) {
        attempts = resets = 0;
        bool failed = false;
        try {
            withExportRecovery(forced, [&](bool &tiled) {
                ++attempts;
                tiled = true;
                throw GpuError("texture allocation failed");
            }, reset);
        } catch (const GpuError &) {
            failed = true;
        }
        check(failed && attempts == 1 && resets == 1, "failed tile does not repeat the export");
    }

    attempts = resets = 0;
    bool fileError = false;
    try {
        withExportRecovery(false, [&](bool &) {
            ++attempts;
            throw std::runtime_error("cannot write output");
        }, reset);
    } catch (const std::runtime_error &) {
        fileError = true;
    }
    check(fileError && attempts == 1 && resets == 0, "output-file errors are not GPU retries");
}

void resamplerChecks()
{
    std::printf("a print exported with a long edge: made smaller in linear light, never enlarged, without ringing\n");
    struct Case {
        int w, h, longEdge, wantW, wantH;
    };
    const Case cases[] = {{8256, 5504, 2048, 2048, 1365}, {4032, 6048, 2048, 1365, 2048}, {5000, 5000, 1000, 1000, 1000},
                          {6000, 4000, 6000, 6000, 4000}, {6000, 4000, 8000, 6000, 4000}, {6000, 4000, 0, 6000, 4000},
                          {3, 1000, 100, 1, 100}};
    std::string wrong;
    for (const Case &c : cases) {
        const auto [w, h] = resampler::exportSize(c.w, c.h, c.longEdge);
        if (w != c.wantW || h != c.wantH)
            wrong += " " + std::to_string(c.w) + "x" + std::to_string(c.h) + " at " + std::to_string(c.longEdge)
                     + " gave " + std::to_string(w) + "x" + std::to_string(h);
    }
    check(wrong.empty(), "the long edge as set, the short edge in proportion, never enlarged" + wrong);

    const std::vector<float> grey = resampler::shrink(std::vector<float>(50 * 30 * 4, 0.18f), 50, 30, 20, 12);
    check(grey.size() == 20 * 12 * 4
              && std::all_of(grey.begin(), grey.end(), [](float v) { return std::abs(v - 0.18f) < 1e-6f; }),
          "an even grey stays that grey");

    // a dark half and a light one, each with noise from the Mac checks' hash
    const auto noise = [](int x, int y, int c) {
        // in unsigned arithmetic, which wraps as the Mac's &* does
        uint32_t h = (uint32_t(x) * 73856093u) ^ (uint32_t(y) * 19349663u) ^ (uint32_t(c) * 83492791u);
        h ^= h >> 13;
        h *= 0x5bd1e995u;
        h ^= h >> 15;
        return float(h & 0xFFFF) / 65535.0f;
    };
    const int w = 37, h = 23;
    std::vector<float> edge(size_t(w) * h * 4, 1.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                edge[(size_t(y) * w + x) * 4 + c] = (x < 18 ? 0.02f : 0.85f) + 0.1f * noise(x, y, c);
    const auto [sw, sh] = resampler::exportSize(w, h, 16);
    const std::vector<float> shrunk = resampler::shrink(edge, w, h, sw, sh);
    double sum = 0;
    float lowest = 1e9f, highest = -1e9f, darkest = 1e9f, lightest = -1e9f;
    double sumIn = 0;
    for (size_t i = 0; i < shrunk.size(); ++i)
        if (i % 4 != 3) {
            sum += shrunk[i];
            lowest = std::min(lowest, shrunk[i]);
            highest = std::max(highest, shrunk[i]);
        }
    for (size_t i = 0; i < edge.size(); ++i)
        if (i % 4 != 3) {
            sumIn += edge[i];
            darkest = std::min(darkest, edge[i]);
            lightest = std::max(lightest, edge[i]);
        }
    struct Pixel {
        int x, y;
        float rgb[3];
    };
    const Pixel reference[] = {{0, 0, {0.065790f, 0.074713f, 0.064486f}}, {7, 4, {0.254365f, 0.255605f, 0.272681f}},
                               {8, 5, {0.945933f, 0.944476f, 0.942113f}}, {15, 9, {0.881864f, 0.890139f, 0.900597f}}};
    float worst = 0;
    for (const Pixel &p : reference)
        for (int c = 0; c < 3; ++c)
            worst = std::max(worst, std::abs(shrunk[(size_t(p.y) * sw + p.x) * 4 + c] - p.rgb[c]));
    char line[200];
    std::snprintf(line, sizeof line, "Lanczos-3 in linear light, as the Mac's checks make it: %dx%d, sum %.6f (238.163512), "
                  "worst pixel off by %.1e", sw, sh, sum, worst);
    check(sw == 16 && sh == 10 && std::abs(sum - 238.163512) < 1e-3 && worst < 1e-5f, line);
    std::snprintf(line, sizeof line, "no ringing past the light that was there: %.4f to %.4f in %.4f to %.4f",
                  lowest, highest, darkest, lightest);
    check(lowest >= darkest && highest <= lightest, line);
    const double meanIn = sumIn / (w * h * 3), meanOut = sum / (sw * sh * 3);
    std::snprintf(line, sizeof line, "the light kept: mean %.5f from %.5f", meanOut, meanIn);
    check(std::abs(meanOut - meanIn) < 1e-3, line);
}

// The decoder's detail steps beside a bright light (RawDetail): a channel the
// demosaic took far below black is repaired from the neighbours and one within
// the noise left; the colour noise reduction never takes a channel below black.
// Both printed as magenta specks round lamps at night (DSC_0805).
void decoderDetailChecks()
{
    std::printf("the decoder's detail steps beside a bright light\n");
    Noise noise;
    noise.a = 1e-6;
    noise.b = 1e-6;                     // sigma at 0.5: 0.0012
    const int w = 16, h = 16;
    std::vector<float3> grey(size_t(w) * h, float3{0.5f, 0.5f, 0.5f});
    auto at = [&](std::vector<float3> &v, int x, int y) -> float3 & { return v[size_t(y) * w + x]; };
    std::vector<float3> rgb = grey;
    at(rgb, 5, 5) = {0.6f, 0.5f, -0.4f};          // the demosaic's lobe beside a light
    at(rgb, 10, 10) = {0.55f, 0.5f, -0.001f};     // the noise's
    at(rgb, 12, 3) = {-0.1f, -0.1f, -0.1f};       // without light
    repairOvershoot(rgb, w, h, noise);
    const auto is = [](float3 a, float3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    check(is(at(rgb, 5, 5), {0.5f, 0.5f, 0.5f}), "a channel far below black amid lit neighbours takes their median");
    check(is(at(rgb, 10, 10), {0.55f, 0.5f, -0.001f}), "one within four times the noise of black is left as it is");
    check(is(at(rgb, 12, 3), {0.5f, 0.5f, 0.5f}), "a pixel without light amid lit ones, as before");

    // a dark frame and an orange lamp of a pixel in it, twelve times white,
    // with the demosaic's lobes above and below it: blue below black. The
    // filter carried the lamp's colour onto them, the worst to -8.1.
    const int n = 48;
    std::vector<float3> night(size_t(n) * n, float3{0.01f, 0.012f, 0.01f});
    night[size_t(24) * n + 24] = {12.0f, 6.0f, 0.002f};
    for (int x = 23; x <= 25; ++x) {
        night[size_t(23) * n + x] = {0.3f, 0.12f, -0.6f};
        night[size_t(25) * n + x] = {0.3f, 0.12f, -0.6f};
    }
    std::vector<float3> before = night;
    PictureNoise quiet;
    quiet.full.a = quiet.half.a = 1e-5;
    quiet.full.b = quiet.half.b = 1e-6;
    reduceColourNoise(night, n, n, quiet);
    // below the pixel's own lowest, as a share of the three noise deviations
    // it may go
    float worst = 0;
    for (size_t i = 0; i < night.size(); ++i) {
        const float3 &p = before[i];
        const float lowest = std::min({0.0f, p.x, p.y, p.z});
        const float slack = 3 * std::sqrt(quiet.full.variance(0.2627f * p.x + 0.6780f * p.y + 0.0593f * p.z));
        worst = std::min({worst, (night[i].x - lowest) / slack, (night[i].y - lowest) / slack,
                          (night[i].z - lowest) / slack});
    }
    char line[160];
    std::snprintf(line, sizeof line,
                  "the colour noise reduction takes no channel below black beside a lamp, beyond the noise "
                  "(worst %.2f of it)", -worst);
    check(worst > -1.0001f, line);

    // A dark wall at ISO 3200, its noise as large as its light: evened out, it
    // keeps its colour. In the plain cube root its blue went towards zero
    // (DSC_3708: blue over green 0.33 to 0.18, the wall green).
    {
        const int m = 160;
        PictureNoise high;
        high.half.a = 2.3e-4;           // DSC_3708's half size
        high.full.a = 6.6e-5;
        const float3 truth{0.0040f, 0.0026f, 0.0009f};
        std::vector<float3> wall(size_t(m) * m);
        uint32_t state = 12345;
        auto gauss = [&] {
            // Box-Muller, from a small LCG
            auto next = [&] { state = state * 1664525u + 1013904223u; return (double(state >> 8) + 0.5) / 16777216.0; };
            return float(std::sqrt(-2 * std::log(next())) * std::cos(6.283185307179586 * next()));
        };
        for (float3 &p : wall)
            for (int c = 0; c < 3; ++c)
                p[c] = truth[c] + float(std::sqrt(4e-4 * std::max(truth[c], 0.003f))) * gauss();
        auto blueOverGreen = [&](const std::vector<float3> &v) {
            double g = 0, b = 0;
            for (const float3 &p : v) {
                g += p.y;
                b += p.z;
            }
            return b / g;
        };
        const double before = blueOverGreen(wall);
        reduceColourNoise(wall, m, m, high);
        const double after = blueOverGreen(wall);
        std::snprintf(line, sizeof line, "a noisy dark wall keeps its colour: blue over green %.3f, %.3f before (%.3f true)",
                      after, before, double(truth.z / truth.y));
        check(std::abs(after / before - 1) < 0.01, line);
    }

    // darktable's noise profiles, as the build puts them beside the programs:
    // found as darktable finds them, between ISOs linear
    {
        const std::string db = (QCoreApplication::applicationDirPath() + "/noiseprofiles.json").toStdString();
        const NoiseProfileMatch at100 = darktableNoiseProfile(db, "Nikon", "Z f", 100);
        const NoiseProfileMatch at125 = darktableNoiseProfile(db, "Nikon", "Z f", 125);
        const NoiseProfileMatch at112 = darktableNoiseProfile(db, "Nikon", "Z f", 112.5);
        std::snprintf(line, sizeof line, "darktable's profile for a Nikon Z f at ISO 100: a %.3e b %.3e (%s)", at100.a,
                      at100.b, at100.camera.c_str());
        check(at100.found && std::abs(at100.a / 5.042e-7 - 1) < 0.01, line);
        check(at112.found && std::abs(at112.a - (at100.a + at125.a) / 2) < 1e-3 * at112.a,
              "between two ISOs, a profile's a is linear in the ISO");
        // the Z f's profiles run from ISO 50 to 204800
        const NoiseProfileMatch low = darktableNoiseProfile(db, "Nikon", "Z f", 6),
                                high = darktableNoiseProfile(db, "Nikon", "Z f", 3e6);
        check(low.found && high.found && low.a == darktableNoiseProfile(db, "Nikon", "Z f", 50).a &&
                  high.a == darktableNoiseProfile(db, "Nikon", "Z f", 204800).a,
              "beyond the ISOs measured, a profile is the lowest's or the highest's");
        check(darktableNoiseProfile(db, "NIKON CORPORATION", "z-f", 100).found,
              "a camera is found whatever the case, spaces and punctuation of its names");
        check(!darktableNoiseProfile(db, "Nikon", "Z 99", 100).found && !darktableNoiseProfile(db, "", "", 100).found,
              "a camera darktable hasn't measured has no profile");
        check(darktableNoiseProfile(db, "Fujifilm", "X-T5", 125).found && darktableNoiseProfile(db, "Canon", "EOS R6 Mark II", 800).found &&
                  darktableNoiseProfile(db, "Sony", "ILCE-7M4", 3200).found,
              "recent cameras of other makes have profiles");
        // the ceiling: a measure over three times the model is brought down,
        // its own shape kept; one under it is left
        Noise model, textured, smooth;
        model.a = 1e-5;
        model.b = 1e-8;
        textured.a = 2e-4;
        textured.b = 0;
        smooth.a = 2e-5;
        smooth.b = 2e-8;
        const Noise held = cappedNoise(textured, model), kept = cappedNoise(smooth, model);
        std::snprintf(line, sizeof line, "a measure ten times a model is held to three times it, at a middle grey (%.2f)",
                      held.variance(0.1f) / model.variance(0.1f));
        check(std::abs(held.variance(0.1f) / model.variance(0.1f) - kSensorNoiseCap) < 1e-3 && held.b == 0, line);
        check(kept.a == smooth.a && kept.b == smooth.b, "a measure within three times a model is left as it is");
    }

    // A texture of one colour, its light varying from pixel to pixel as
    // leaves' do, with a little noise: the area's colour in linear light stays.
    // In the cube roots it did not (DSC_0086, a forest at ISO 64: blue -5.8%).
    {
        const int m = 160;
        PictureNoise low;
        low.full.a = 2e-6;
        low.half.a = 2e-6;
        const float3 colour{0.30f, 0.20f, 0.06f};
        std::vector<float3> leaves(size_t(m) * m);
        uint32_t state = 777;
        auto next = [&] { state = state * 1664525u + 1013904223u; return (double(state >> 8) + 0.5) / 16777216.0; };
        for (float3 &p : leaves) {
            const float light = float(0.05 + 1.9 * next() * next());
            for (int c = 0; c < 3; ++c)
                p[c] = colour[c] * light + float(0.002 * (next() - 0.5));
        }
        auto mean = [&](const std::vector<float3> &v) {
            std::array<double, 3> sum{};
            for (const float3 &p : v)
                for (int c = 0; c < 3; ++c)
                    sum[size_t(c)] += p[c];
            return sum;
        };
        const std::array<double, 3> b0 = mean(leaves);
        reduceColourNoise(leaves, m, m, low);
        const std::array<double, 3> b1 = mean(leaves);
        const double red = (b1[0] / b1[1]) / (b0[0] / b0[1]), blue = (b1[2] / b1[1]) / (b0[2] / b0[1]);
        std::snprintf(line, sizeof line, "a textured area of one colour keeps its colour: red over green x%.4f, blue x%.4f",
                      red, blue);
        check(std::abs(red - 1) < 0.002 && std::abs(blue - 1) < 0.002, line);
    }
}

// A preset's crop (FrameGeometry::takeCrop, PresetStore): the same share of
// the frame from the middle, turned with the picture or kept as saved.
void presetCropChecks()
{
    std::printf("a preset's crop\n");
    const PointD landscape{6000, 4000}, upright{4000, 6000}, wide{6000, 3375};
    auto near = [](double a, double b) { return std::abs(a - b) < 1e-3; };
    // 5:4, drawn left of centre on a landscape frame
    FrameGeometry saved;
    saved.setAspect(CropAspect::FiveFour, landscape);
    saved.setCrop({600, 400, 4000, 3200}, landscape);
    const RectD drawn = saved.cropRect(landscape);

    FrameGeometry g;
    g.takeCrop(saved, landscape, true, landscape);
    const RectD same = g.cropRect(landscape);
    check(near(same.w, drawn.w) && near(same.h, drawn.h) && near(same.midX(), landscape.x / 2)
              && near(same.midY(), landscape.y / 2),
          "on a frame like its own it comes back as large as drawn, from the middle");

    g = {};
    g.takeCrop(saved, landscape, true, upright);
    RectD r = g.cropRect(upright);
    check(near(r.w / r.h, 4.0 / 5.0) && g.isPortrait(upright)
              && cropAspectLabel(g.aspect, g.isPortrait(upright)) == "4:5",
          "following the orientation, it stands as 4:5 on an upright frame");
    check(near(r.w * r.h, drawn.w * drawn.h) && near(r.midX(), upright.x / 2) && near(r.midY(), upright.y / 2),
          "with its share of the frame, from the middle");

    g = {};
    g.takeCrop(saved, landscape, false, upright);
    r = g.cropRect(upright);
    check(near(r.w / r.h, 5.0 / 4.0) && !g.isPortrait(upright) && g.portrait == false,
          "kept as saved, it stays 5:4 on an upright frame");
    check(r.w <= upright.x + 1e-6 && g.contains(r, upright), "and fits inside it, smaller");

    // an untouched 3:2 (the largest centred) follows or stays
    FrameGeometry plain;
    plain.setAspect(CropAspect::ThreeTwo, landscape);
    g = {};
    g.takeCrop(plain, landscape, true, upright);
    check(!g.crop && near(*g.ratio(upright), 2.0 / 3.0), "a 3:2 never drawn stands as 2:3 when following");
    g = {};
    g.takeCrop(plain, landscape, false, upright);
    check(!g.crop && near(*g.ratio(upright), 3.0 / 2.0), "and stays 3:2 kept as saved");

    // Original and Free keep the shape they were saved with when kept
    FrameGeometry original;
    g = {};
    original.setCrop({1000, 500, 3000, 2000}, landscape);
    g.takeCrop(original, landscape, false, upright);
    r = g.cropRect(upright);
    check(r.w > r.h, "an Original crop kept as saved stays landscape on an upright frame");
    FrameGeometry free;
    free.setAspect(CropAspect::Free, landscape);
    free.setCrop({0, 0, 6000, 2000}, landscape);
    g = {};
    g.takeCrop(free, landscape, true, upright);
    r = g.cropRect(upright);
    check(near(r.h / r.w, 3.0), "a free 3:1 crop stands as 1:3 when following");
    g = {};
    g.takeCrop(free, landscape, false, wide);
    r = g.cropRect(wide);
    check(near(r.w / r.h, 3.0) && g.contains(r, wide), "and stays 3:1 on a 16:9 frame kept as saved");

    // the picture's own turns and levelling stay
    g = {};
    g.quarterTurns = 1;
    g.straighten = 3;
    g.takeCrop(saved, landscape, true, upright);
    check(g.quarterTurns == 1 && g.straighten == 3 && g.contains(g.cropRect(upright), upright),
          "the picture's turn and levelling stay, the crop inside the levelled frame");

    // on disk: kept beside the Mac's keys, read back as saved
    QTemporaryDir dir;
    PresetStore store(dir.path());
    Preset p;
    p.name = QStringLiteral("Square-ish");
    p.crop = saved.cropOnly();
    p.cropFrame = landscape;
    p.cropFollowsOrientation = false;
    store.save(p);
    Preset none;
    none.name = QStringLiteral("No crop");
    store.save(none);
    const std::vector<Preset> back = store.load();
    const auto named = [&](const QString &n) {
        return *std::find_if(back.begin(), back.end(), [&](const Preset &q) { return q.name == n; });
    };
    const Preset kept = named(QStringLiteral("Square-ish"));
    check(kept.crop && *kept.crop == saved.cropOnly() && kept.cropFrame == landscape && !kept.cropFollowsOrientation,
          "a saved crop reads back with its frame and orientation rule");
    check(!named(QStringLiteral("No crop")).crop, "a preset saved without one has none");
}

// The lens list's rules (app/LensLibrary): format labels, the line about the
// format, search, every filter with its counts, the sorts and their
// headings, the short list, the kept state; and 300 rows arranged quickly.
static void lensListChecks()
{
    std::printf("the lens list: labels, search, filters, sorting, short list\n");
    auto lens = [](const char *id, const char *name, int year, QStringList madeFor, const char *type, QStringList traits,
                   double f, double focal, double diagonal, const char *category, bool base, const char *sharpness) {
        PsfInfo p;
        p.id = QString::fromUtf8(id);
        p.name = QString::fromUtf8(name);
        p.year = year;
        p.madeFor = madeFor;
        p.designType = QString::fromUtf8(type);
        p.traits = traits;
        p.apertureMin = f;
        p.apertureMax = 16;
        p.focalLengthMm = focal;
        p.diagonalMm = diagonal;
        p.category = QString::fromUtf8(category);
        p.base = base;
        p.sharpness = QString::fromUtf8(sharpness);
        p.mtf50PictureOpen = QString::fromUtf8(sharpness) == "very sharp" ? 1800 : QString::fromUtf8(sharpness) == "soft" ? 300 : 900;
        return p;
    };
    std::vector<PsfInfo> lenses = {
        lens("builtin:1902-tessar", "Tessar 75 mm (1902)", 1902, {"4x5", "5x7"}, "tessar", {"neutral"}, 5.5, 75, 43.3, "patent-simulation", true, "sharp"),
        lens("builtin:1932-sonnar", "Sonnar 5 cm f/1.5 (1932)", 1932, {"35mm"}, "sonnar", {"glow", "curved-field"}, 1.5, 50, 43.3, "patent-simulation", true, "moderately sharp"),
        lens("builtin:1953-planar", "Planar 80 mm f/2.8 (1953)", 1953, {"6x6"}, "double-gauss", {"neutral"}, 2.8, 80, 79.2, "patent-simulation", true, "very sharp"),
        lens("builtin:1839-chevalier", "Chevalier (1839)", 1839, {"8x10"}, "landscape", {"soft-focus"}, 16, 400, 313, "historical-reconstruction", false, "soft"),
        lens("builtin:art-1-petzval", "Petzval look", 1840, {"35mm"}, "petzval", {"swirl"}, 2.2, 85, 43.3, "artistic", true, ""),
        lens("imported", "Imported profile", 0, {}, "", {}, 2, 50, 43.3, "measured", false, ""),
    };
    // labels and the format line
    check(lenslib::rowLabel(lenses[0]) == QStringLiteral("4x5–5x7") && lenslib::rowLabel(lenses[1]) == "35 mm"
              && lenslib::rowLabel(lenses[5]).isEmpty() && lenslib::formatLabel("half-frame") == "half/cine",
          "format labels: one format, a range, none");
    check(lenslib::formatLine(lenses[2], "6x6") == "Made for 6x6. Simulated on 6x6, with the lens at its own size.",
          "a lens on its own format: at its own size");
    const QString scaled = lenslib::formatLine(lenses[3], "35mm");
    check(scaled.startsWith("Made for 8x10 (diagonal 313 mm). Simulated on 35 mm, with the lens scaled to 0.14x")
              && scaled.endsWith("the blur becomes smaller."),
          ("an 8x10 lens on 35 mm is scaled down: " + scaled).toStdString());
    check(lenslib::formatLine(lenses[0], "8x10").contains("scaled to 1.5x") && lenslib::formatLine(lenses[0], "8x10").contains("larger"),
          "a lens made for 4x5 to 5x7 on 8x10: scaled from the nearest, 5x7");
    LensSimulation l;
    check(lenslib::effectiveFormat(l, "35 mm") == "35mm" && lenslib::effectiveFormat(l, "120") == "6x9", "Lens format follows the film");
    l.format = "4x5";
    check(lenslib::effectiveFormat(l, "35 mm") == "4x5", "Lens format chosen");
    l.format = "native";
    check(lenslib::effectiveFormat(l, "35 mm").isEmpty(), "the profile's own design format has no key");
    // search: every term, in any field
    auto found = [&](const QString &search) {
        QStringList ids;
        for (const PsfInfo &p : lenses) if (lenslib::matches(p, search)) ids << p.id;
        return ids.join(',');
    };
    check(found("sonnar 1.5") == "builtin:1932-sonnar", "search: name and speed");
    check(found("SOFT 8x10") == "builtin:1839-chevalier" && found("8×10") == "builtin:1839-chevalier", "search: trait and format, case and × ignored");
    check(found("1953") == "builtin:1953-planar" && found("reconstruction") == "builtin:1839-chevalier", "search: year and kind");
    check(found("").count(',') == 5 && found("nothing-like-this").isEmpty(), "search: empty matches all, a miss matches none");
    // every filter, and its counts
    using F = lenslib::Facet;
    auto passing = [&](const lenslib::Filters &filters, const QString &current = "35mm") {
        QStringList ids;
        for (const PsfInfo &p : lenses) if (lenslib::passes(p, filters, current)) ids << p.id;
        return ids.join(',');
    };
    lenslib::Filters filters;
    filters.chosen[F::Format] = {"5x7", "6x6"};
    check(passing(filters) == "builtin:1902-tessar,builtin:1953-planar", "Format: either format (or)");
    filters.chosen[F::Format] = {"current"};
    check(passing(filters) == "builtin:1932-sonnar,builtin:art-1-petzval", "Format: the current Lens format");
    filters = {};
    filters.chosen[F::Era] = {"before 1890"};
    check(passing(filters) == "builtin:1839-chevalier,builtin:art-1-petzval", "Era");
    filters = {};
    filters.chosen[F::Angle] = {"normal"};
    check(passing(filters) == "builtin:1932-sonnar,builtin:1953-planar,builtin:1839-chevalier,imported", "Angle of view");
    filters = {};
    filters.chosen[F::Speed] = {"up to f/2"};
    check(passing(filters) == "builtin:1932-sonnar,imported", "Speed");
    filters.chosen[F::Speed] = {"f/1.4 and faster", "up to f/2.8"};
    check(passing(filters) == "builtin:1953-planar,builtin:art-1-petzval", "Speed: two classes");
    filters = {};
    filters.chosen[F::Design] = {"tessar"};
    check(passing(filters) == "builtin:1902-tessar", "Design");
    filters = {};
    filters.chosen[F::Character] = {"glow", "swirl"};
    check(passing(filters) == "builtin:1932-sonnar,builtin:art-1-petzval", "Character");
    filters = {};
    filters.chosen[F::Sharpness] = {"not modelled"};
    check(passing(filters) == "builtin:art-1-petzval,imported", "Sharpness");
    filters = {};
    filters.realOnly = true;
    check(passing(filters) == "builtin:1902-tessar,builtin:1932-sonnar,builtin:1953-planar,imported", "Real lens data only");
    filters.chosen[F::Character] = {"neutral"};
    filters.search = "planar";
    check(passing(filters) == "builtin:1953-planar", "filters and search together (and)");
    filters = {};
    filters.chosen[F::Format] = {"35mm"};
    check(lenslib::countWith(lenses, filters, "35mm", F::Format, "6x6") == 1
              && lenslib::countWith(lenses, filters, "35mm", F::Character, "glow") == 1
              && lenslib::countWith(lenses, filters, "35mm", F::Character, "soft-focus") == 0,
          "counts: within a filter as if chosen too, across filters what is left");
    check(lenslib::optionsOf(F::Design, lenses).contains("double-gauss") && lenslib::optionsOf(F::Format, lenses).first() == "current",
          "the options: the design types the lenses have; Current Lens format first");
    // sorting and headings
    auto order = [&](lenslib::SortKey key, bool ascending, const QString &current = "35mm") {
        QStringList out;
        for (const auto &row : lenslib::arrange(lenses, {}, current, key, ascending))
            out << (row.isHeading() ? "[" + row.heading + "]" : lenses[size_t(row.lens)].id.section(':', -1));
        return out.join(' ');
    };
    check(order(lenslib::SortKey::Format, true) == "[35 mm (current Lens format) · 2] art-1-petzval 1932-sonnar [6x6 · 1] 1953-planar "
                                                  "[4x5 · 1] 1902-tessar [8x10 · 1] 1839-chevalier [Other · 1] imported",
          ("by format, the current first: " + order(lenslib::SortKey::Format, true)).toStdString());
    check(order(lenslib::SortKey::Format, true, "5x7").startsWith("[5x7 (current Lens format) · 1] 1902-tessar"),
          "a lens made for several formats sits under the current one");
    check(order(lenslib::SortKey::Format, false).startsWith("[35 mm (current Lens format) · 2] 1932-sonnar art-1-petzval [8x10 · 1]"),
          "by format, descending: the current still first");
    check(order(lenslib::SortKey::Name, true) == "1839-chevalier imported art-1-petzval 1953-planar 1932-sonnar 1902-tessar",
          ("by name, no headings: " + order(lenslib::SortKey::Name, true)).toStdString());
    check(order(lenslib::SortKey::Year, true).startsWith("[Before 1890 · 2] 1839-chevalier art-1-petzval [1890–1929 · 1]")
              && order(lenslib::SortKey::Year, true).endsWith("[Year unknown · 1] imported"),
          ("by year: " + order(lenslib::SortKey::Year, true)).toStdString());
    check(order(lenslib::SortKey::Speed, true).startsWith("[Up to f/2 · 2] 1932-sonnar imported [Up to f/2.8 · 2] art-1-petzval 1953-planar"),
          ("by speed: " + order(lenslib::SortKey::Speed, true)).toStdString());
    check(order(lenslib::SortKey::Sharpness, false).startsWith("[Very sharp · 1] 1953-planar")
              && order(lenslib::SortKey::Sharpness, false).contains("[Not modelled · 2]"),
          ("by sharpness: " + order(lenslib::SortKey::Sharpness, false)).toStdString());
    check(order(lenslib::SortKey::Angle, true).startsWith("[Normal · 4]"),
          ("by angle of view: " + order(lenslib::SortKey::Angle, true)).toStdString());
    // the kept state
    {
        lenslib::Filters kept;
        kept.chosen[F::Design] = {"sonnar", "tessar"};
        kept.realOnly = true;
        kept.search = "not kept";
        lenslib::Filters back;
        lenslib::SortKey key;
        bool ascending = true;
        lenslib::readState(lenslib::storeState(kept, lenslib::SortKey::Speed, false), back, key, ascending);
        check(back.chosen[F::Design] == kept.chosen[F::Design] && back.realOnly && back.search.isEmpty()
                  && key == lenslib::SortKey::Speed && !ascending,
              "filters and sort are kept, the search is not");
    }
    // the short list
    auto groups = [&](const QStringList &favourites, const QStringList &recent, const QString &format, bool all,
                      const QString &current) {
        QStringList out;
        for (const auto &g : lenslib::shortList(lenses, favourites, recent, format, all, current)) {
            out << "[" + g.heading + "]";
            for (int i : g.lenses) out << lenses[size_t(i)].id.section(':', -1);
        }
        return out.join(' ');
    };
    check(groups({}, {}, "35mm", false, "") == "[Base lenses · 35 mm] 1932-sonnar art-1-petzval",
          ("base lenses of the current format: " + groups({}, {}, "35mm", false, "")).toStdString());
    check(groups({}, {}, "35mm", true, "") == "[Base lenses · 35 mm] 1932-sonnar art-1-petzval [Base lenses · 6x6] 1953-planar "
                                              "[Base lenses · 4x5] 1902-tessar",
          "every format's with the setting, the current first");
    check(groups({}, {}, "645", false, "").contains("[Base lenses · 35 mm]"), "a format with no base lens: every format's");
    check(groups({"builtin:1953-planar"}, {"builtin:1839-chevalier", "builtin:1953-planar"}, "35mm", false, "imported")
              == "[Favourites] 1953-planar [Recent] imported 1839-chevalier [Base lenses · 35 mm] 1932-sonnar art-1-petzval",
          "favourites, then recent (the lens in use among them), then base lenses, none twice");
    // Follow the film: the lenses that fit a film, best first
    auto forFilm = [&](const QString &format, int year) {
        QStringList ids;
        for (int i : lenslib::lensesForFilm(lenses, format, year)) ids << lenses[size_t(i)].id.section(':', -1);
        return ids.join(' ');
    };
    check(lenslib::filmLensFormat("9x12 cm") == "4x5" && lenslib::filmLensFormat("8x10") == "8x10"
              && lenslib::filmLensFormat("35 mm") == "35mm" && lenslib::filmLensFormat("120") == "6x9",
          "the film's format as a Lens format: plates by size, 120 as 6x9");
    check(lenslib::filmYear("nbs_1922_panchromatic_plate") == 1922 && lenslib::filmYear("kodak_portra_400") == 0,
          "a 1922 plate has its year, a film still made none");
    check(forFilm("4x5", 1922) == "1902-tessar" && forFilm("8x10", 1922) == "1839-chevalier",
          ("a 1922 plate gets a lens made for plates of its size: " + forFilm("4x5", 1922)).toStdString());
    check(forFilm("35mm", 0) == "1932-sonnar art-1-petzval",
          ("real lens data of normal angle first, the look after: " + forFilm("35mm", 0)).toStdString());
    check(forFilm("35mm", 1900) == "art-1-petzval", "not newer than the film, when such a lens exists");
    check(forFilm("35mm", 1800) == "1932-sonnar art-1-petzval", "none that old: every lens of the format");
    check(forFilm("6x7", 0) == "1953-planar", "no lens made for the format: the nearest format's");
    {
        const std::vector<int> fit = lenslib::lensesForFilm(lenses, "35mm", 0);
        check(lenses[size_t(lenslib::filmPick(lenses, fit, "builtin:art-1-petzval"))].id == "builtin:art-1-petzval"
                  && lenses[size_t(lenslib::filmPick(lenses, fit, "builtin:1953-planar"))].id == "builtin:1932-sonnar"
                  && lenslib::filmPick(lenses, {}, "") == -1,
              "a lens in use that fits the film is kept, one that does not is replaced by the first");
    }
    check(lenslib::forFilmHeading("4x5", 1922) == QStringLiteral("For this film · 4x5, up to 1922"), "its heading");
    {
        QStringList out;
        for (const auto &g : lenslib::shortList(lenses, {"builtin:1902-tessar"}, {}, "4x5", false, "",
                                                lenslib::lensesForFilm(lenses, "4x5", 1922), "For this film")) {
            out << "[" + g.heading + "]";
            for (int i : g.lenses) out << lenses[size_t(i)].id.section(':', -1);
        }
        check(out.join(' ') == "[For this film] 1902-tessar",
              ("the menu opens with the film's lenses, none twice: " + out.join(' ')).toStdString());
    }
    // 300 rows: arranged at once, so typing in the search does not lag
    std::vector<PsfInfo> many;
    for (int i = 0; i < 300; ++i) {
        PsfInfo p = lenses[size_t(i % 5)];
        p.id += QString::number(i);
        p.name += QString::number(i);
        p.year += i % 90;
        many.push_back(p);
    }
    QElapsedTimer clock;
    clock.start();
    size_t rows = 0;
    for (int k = 0; k < lenslib::kSortCount; ++k)
        rows += lenslib::arrange(many, {}, "35mm", lenslib::SortKey(k), true).size();
    lenslib::Filters typed;
    typed.search = "sonnar 1.5";
    const int hits = lenslib::countPassing(many, typed, "35mm");
    const qint64 ms = clock.elapsed();
    check(rows >= 6 * 300 && hits == 60 && ms < 500, "300 lenses: every sort and a search in " + std::to_string(ms) + " ms");
}

// The sharpness in focus (LensSharpness) against spots whose MTF50 is known:
// a uniform disc of diameter d falls to half contrast at 0.7051 / d, and a
// point at f/8 is left with diffraction alone, 0.404 / (0.000588 mm x 8).
static void lensSharpnessChecks()
{
    std::printf("the lens's sharpness in focus: MTF50 of known spots\n");
    const int taps = 4000, nf = 3, nd = 1, base = 1 + nf + nd;
    PsfSlice slice;
    slice.taps = taps;
    slice.data.resize(base + nf * nd * 3 * taps);
    slice.data[0] = {float(nf), float(nd), float(base), float(taps)};
    const double fields[3] = {0, 0.5, 1}, diameters[3] = {0.02, 0.04, 0.08};
    for (int f = 0; f < nf; ++f) {
        slice.data[1 + f].x = float(fields[f]);
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < taps; ++i) {
                const double r = diameters[f] / 2 * std::sqrt((i + 0.5) / taps), a = i * 2.39996322972865;
                slice.data[base + f * nd * 3 * taps + c * taps + i] = {float(r * std::cos(a)), float(r * std::sin(a)), 1.f, 0.f};
            }
    }
    auto within = [](double value, double expected) { return std::abs(value - expected) < expected * 0.01; };
    lenssharp::Setup setup;
    lenssharp::Sharpness sharp = lenssharp::measure(slice, setup);
    check(!sharp.noBlur && within(sharp.centre, 35.25) && within(sharp.halfway, 17.63) && within(sharp.corner, 8.81),
          "discs of 20, 40 and 80 um read 35.3, 17.6 and 8.8 cycles per mm at the centre, halfway and in the corners");
    check(sharp.average < sharp.centre && sharp.average > sharp.corner && within(sharp.average, 18.2),
          "the average over the picture lies between the centre and the corners");
    setup.offAxis = 0;
    sharp = lenssharp::measure(slice, setup);
    check(within(sharp.average, 35.25) && within(sharp.corner, 35.25), "Off-axis aberrations at 0% gives the whole picture the centre's value");
    for (size_t i = base; i < slice.data.size(); ++i) slice.data[i].x = slice.data[i].y = 0;
    setup.offAxis = 1;
    sharp = lenssharp::measure(slice, setup);
    check(sharp.noBlur && sharp.centre == 0, "a point spot has no sharpness to estimate");
    setup.working = 8;
    sharp = lenssharp::measure(slice, setup);
    check(sharp.noBlur && within(sharp.centre, 85.88) && within(sharp.average, 85.88), "a point spot at f/8 reads the diffraction limit");
    check(std::strcmp(lenssharp::verdict(499), "soft") == 0 && std::strcmp(lenssharp::verdict(500), "moderately sharp") == 0 &&
          std::strcmp(lenssharp::verdict(1000), "sharp") == 0 && std::strcmp(lenssharp::verdict(1500), "very sharp") == 0,
          "the verdict bands start at 500, 1,000 and 1,500 lp/ph");
}

static void lensGuideChecks()
{
    using lensguides::Part;
    LensSimulation lens;
    lens.size = 7.2;
    lens.aspect = 0.48;
    lens.falloff = 1;
    QTransform canvas;
    canvas.translate(925, 562);
    canvas.rotate(27);
    canvas.scale(44, 91);
    auto hit = [&](double x, double y) {
        QTransform outer = canvas; // locked: the focus shape grown by the fall-off
        outer.scale(1 + lens.falloff / 100, 1 + lens.falloff / 100);
        return lensguides::hit(canvas.map(QPointF(x, y)), canvas, outer, lens);
    };
    check(lensguides::isFalloff(hit(1, 0)) && lensguides::isFalloff(hit(0, -1)),
          "overlapping dots grab fall-off at its minimum");
    check(hit(0, 0) == Part::Center && hit(0.35, 0.2) == Part::None,
          "focus centre is draggable and the intervening picture is free");
    const QPointF diagonal(0.6, 0.8);
    check(hit(0.6, 0.8) == Part::FocusOutline, "inner contour remains available between overlapping dots");
    LensSimulation changed = lens;
    // grab and pointer in the outer boundary's own units: 1.01 x 1.4 = 1.414
    lensguides::resize(changed, lens, Part::FalloffHorizontal, QPointF(1, 0), QPointF(1.4, 0));
    check(std::abs(changed.falloff - 41.4) < 1e-8 && changed.size == lens.size && changed.aspect == lens.aspect,
          "dragging a shared dot opens fall-off without moving the sharp boundary");
    lens.falloff = 65;
    check(hit(-1, 0) == Part::Horizontal && hit(0, -1) == Part::Vertical &&
          hit(0.6 * 1.65, 0.8 * 1.65) == Part::Falloff, "separated dots and outer contour are independent");
    changed = lens;
    lensguides::resize(changed, lens, Part::FocusOutline, diagonal * 1.03, diagonal * 1.03);
    check(changed == lens, "an off-centre grab does not snap on mouse-down");
    lensguides::resize(changed, lens, Part::FocusOutline, diagonal, diagonal * 1.5);
    check(std::abs(changed.size - lens.size * 1.5) < 1e-8 && changed.aspect == lens.aspect &&
          changed.falloff == lens.falloff, "inner outline scales both axes proportionally");
    lens.mode = 1;
    check(hit(4, -1) == Part::FocusOutline && hit(-4, 1.65) == Part::Falloff,
          "linear-band edges can be dragged away from the dots");
    lens.wholeImage = true;
    check(hit(4, -1) == Part::FocusOutline && !lens.inFocusCharacter(),
          "the Custom Lens keeps its focus mask with Entire image");
    lens.profileId = "builtin:04-ultra-fast";
    check(hit(4, -1) == Part::FocusOutline && lens.inFocusCharacter(),
          "Entire image with an optical profile keeps the focus mask for its in-focus PSF");
    lens.profileId.clear();
    check(LensSimulation{}.signedDefocus == -0.5, "the default background lies at twice the focus distance");
    {
        // a depth map 4 by 2: near on its left half, ten times as far on its right
        const DepthMap depth(4, 2, {60000, 60000, 6000, 6000, 60000, 60000, 6000, 6000});
        using Plane = std::vector<uint16_t>;
        check(depth.plane(4, 2, 1, 0, 2, 2) == Plane{60000, 6000, 60000, 6000},
              "a depth map's box of a frame of its own size is its pixels");
        check(depth.plane(4, 2, -1, 1, 2, 1) == Plane{60000, 60000} && depth.plane(4, 2, 3, 0, 2, 1) == Plane{6000, 6000},
              "beyond the frame a depth map's edge repeats");
        // one surface that slopes away
        const DepthMap slope(4, 1, {40000, 42000, 44000, 46000});
        check(depth.plane(2, 1, 0, 0, 2, 1) == Plane{60000, 6000} && slope.plane(2, 1, 0, 0, 2, 1) == Plane{41000, 45000},
              "a smaller frame takes the mean of the depth map's pixels under each of its own");
        check(slope.plane(8, 1, 0, 0, 8, 1) == Plane{40000, 40500, 41500, 42500, 43500, 44500, 45500, 46000},
              "a larger frame reads between the depth map's pixels");
        check(depth.plane(1, 1, 0, 0, 1, 1) == Plane{60000} &&
                  depth.plane(8, 4, 0, 0, 8, 1) == Plane{60000, 60000, 60000, 60000, 6000, 6000, 6000, 6000},
              "at any size a step in depth stays a step: a pixel over it takes one side, not a depth between the two");
        {
            // a step the map draws out over three pixels; a surface that slopes up to a step
            const int w = 3000;
            Plane soft(w), sloped(w);
            for (int x = 0; x < w; ++x) {
                soft[x] = x < 1499 ? 60000 : x == 1499 ? 48000 : x == 1500 ? 30000 : x == 1501 ? 14000 : 6000;
                sloped[x] = x < 1500 ? uint16_t(30000 + 8 * x) : 6000;
            }
            const Plane crisp = crispDepthEdges(soft, w, 1);
            check(crisp[1498] == 60000 && crisp[1499] == 60000 && crisp[1500] == 6000 && crisp[1501] == 6000 &&
                      crispDepthEdges(crisp, w, 1) == crisp && crispDepthEdges(sloped, w, 1) == sloped,
                  "a depth map's drawn-out step is made a single pixel wide when it is read, a slope is left alone");
        }
        check(std::abs(depth.focus(0.2, 0.5) - 60000 / 65535.0f) < 1e-6f &&
                  std::abs(depth.focus(0.9, 0.5) - 6000 / 65535.0f) < 1e-6f,
              "the depth in focus is the median around the focus point");
        check(LensSimulation{}.depthField == 0 && LensSimulation{}.depthRange == 100 &&
                  recipeFromJson({{"lensSimulation", QJsonObject{{"depthField", 40}, {"depthRange", 900}}}}).lens.depthField == 40 &&
                  recipeFromJson({{"lensSimulation", QJsonObject{{"depthRange", 900}}}}).lens.depthRange == 400,
              "Focus depth and Depth range start where the depth alone sets the blur, and are saved with the edit");
        Recipe byDepth;
        byDepth.lens.enabled = true;
        byDepth.lens.sharpFrom = 1;
        check(LensSimulation{}.sharpFrom == 0 && recipeFromJson(recipeToJson(byDepth)).lens.sharpFrom == 1 &&
                  recipeFromJson({{"lensSimulation", QJsonObject{{"sharpAreaFrom", 7}}}}).lens.sharpFrom == 1,
              "the sharp area comes from the focus shape unless the edit asks for the depth map too");
        check(DepthMap(1, 1, {0}).focus(0.5, 0.5) > 0 && DepthMap(1, 1, {0}).id != depth.id,
              "a focus at infinity keeps a depth to divide by, and every depth map has its own id");
    }
    check(LensSimulation{}.wholeImage, "Apply lens to starts at Entire image");
    {
        LensSimulation custom;
        custom.enabled = true;
        custom.amount = 20;
        custom.radius = 4;
        const bool blurring = custom.active() && custom.usesFocusMask();
        custom.addBlur = false;
        LensSimulation profile = custom;
        profile.profileId = "zeiss-otus-55";
        LensSimulation glowing = custom, vignetted = custom;
        glowing.diffusion = 40;
        vignetted.customVignetting = 100;
        check(blurring && !custom.active() && !custom.usesFocusMask() && custom.blurOff() && profile.active() &&
                  profile.characterOnly() && glowing.active() && vignetted.active() && !glowing.usesFocusMask() &&
                  LensSimulation{}.customVignetting == 0 && recipeFromJson(recipeToJson([&] {
                      Recipe r;
                      r.lens = glowing;
                      r.lens.customVignetting = 50;
                      return r;
                  }())).lens == [&] { LensSimulation l = glowing; l.customVignetting = 50; return l; }(),
              "the Custom Lens without out-of-focus blur draws only its glow, softness and vignetting, and the "
              "switch and its vignetting keep in the edit");
    }
    check(recipeFromJson({}).lens.wholeImage && !recipeFromJson({{"lensSimulation", QJsonObject{{"mode", 0}}}}).lens.wholeImage,
          "a new edit opens at Entire image, a saved Bokeh only stays Bokeh only");
    check(LensSimulation::withoutDeadZone(0.02, -0.5) == 0.1 && LensSimulation::withoutDeadZone(0, -0.5) == -0.1 &&
              LensSimulation::withoutDeadZone(-0.3, 0.5) == -0.3 &&
              recipeFromJson({{"lensSimulation", QJsonObject{{"signedDefocus", 0}}}}).lens.signedDefocus == -0.1,
          "Background / foreground skips the band around zero, where nothing would blur");
    Recipe saved;
    saved.lens = lens;
    auto restored = recipeFromJson(recipeToJson(saved)).lens;
    check(restored == lens && restored.renderMode() == 2, "whole-image coverage remembers a linear mask in sidecars");
    applyLensPreset(restored, 1);
    check(restored.wholeImage && restored.mode == 1, "an optical preset preserves scope and mask shape");
    restored.wholeImage = false;
    check(restored.renderMode() == 1 && restored.size == lens.size && restored.aspect == lens.aspect &&
          restored.falloff == lens.falloff, "returning to bokeh restores the previous mask");
    const auto old = recipeFromJson({{"lensSimulation", QJsonObject{{"mode", 2}}}}).lens;
    check(old.wholeImage && old.mode == 0, "legacy Global opens as Entire image with an elliptical fallback");
    check(old.vignetting == 0 && LensSimulation{}.vignetting == 100,
          "edits saved before the vignetting control keep their look; new profiles start at 100%");
    for (const LensControl &p : lensControls) {
        if (p.member != &LensSimulation::cx && p.member != &LensSimulation::cy)
            check(p.help && *p.help, "visible lens sliders describe their effect");
    }
    // The viewer's focus map works out the defocus as lens_bokeh.comp does.
    {
        LensSimulation shaped;
        shaped.cx = 50; shaped.cy = 50; shaped.size = 20; shaped.falloff = 50; shaped.aspect = 1; shaped.mode = 0;
        shaped.profileId = "profile";
        shaped.signedDefocus = -1;
        const FocusMap byShape(shaped, 600, 400, 0);
        check(byShape.at(0.5, 0.5, 0) == 0 && byShape.at(0.6, 0.5, 0) == 0,
              "the focus map is clear inside the focus shape");
        check(byShape.at(0.95, 0.5, 0) == -1, "beyond the fall-off the focus map shows the full blur, behind the focus");
        const double halfway = byShape.at(0.5 + 100.0 / 600, 0.5, 0);   // 1.25 radii out: half the fall-off
        check(std::abs(halfway + 0.5) < 1e-9, "the focus map follows the fall-off's curve");
        shaped.depthRange = 100;
        shaped.depthField = 0;
        const FocusMap byDepth(shaped, 600, 400, 0.5);
        check(byDepth.at(0.95, 0.5, 0.5) == 0, "a point at the focus's depth is clear in the focus map");
        check(byDepth.at(0.95, 0.5, 0) == -1 && byDepth.at(0.95, 0.5, 1) == 1,
              "the focus map tells behind the focus from in front of it");
        check(byDepth.at(0.5, 0.5, 0) == 0, "the focus shape's inside stays clear whatever the depth");
        shaped.depthField = 100;    // nothing blurs within a defocus of 0.5
        const FocusMap zoned(shaped, 600, 400, 0.5);
        check(zoned.at(0.95, 0.5, 0.7) == 0 && zoned.at(0.95, 0.5, 0.26) == 0 && zoned.at(0.95, 0.5, 0) == -1,
              "Focus depth widens the clear part of the focus map");
    }
    // The focus masks (FocusField.h): each moves the blur's share by its
    // coverage and its Deblur / blur, one after another.
    {
        LensSimulation shaped;
        shaped.cx = 50; shaped.cy = 50; shaped.size = 20; shaped.falloff = 50; shaped.aspect = 1; shaped.mode = 0;
        shaped.profileId = "profile";
        shaped.signedDefocus = -1;
        const FocusMap plain(shaped, 600, 400, 0);
        check(!FocusField::of({}, 600, 400), "without focus masks there is no field");
        FocusMask oval;
        oval.id = "a";
        oval.shape = 1;
        oval.points = {{0.875, 0.5}, {0.95, 0.5}, {0.875, 0.7}};   // centre and two axis ends: at the right, outside the focus shape
        oval.feather = 0;
        check(oval.amount == 0 && oval.respectFocus == 100 && oval.respectFalloff == 100,
              "a new focus mask starts neutral and respects the focus area and its fall-off");
        check(!FocusField::of({oval}, 600, 400) || FocusField::of({oval}, 600, 400)->apply(0.3, 0.875, 0.5) == 0.3,
              "a neutral focus mask changes nothing");
        oval.amount = -100;
        oval.enabled = false;
        check(!FocusField::of({oval}, 600, 400), "a focus mask switched off leaves no field");
        oval.enabled = true;
        const auto sharp = FocusField::of({oval}, 600, 400);
        check(sharp && sharp->width == 1024 && sharp->height == 683, "the field is 1024 along the frame's long edge");
        check(FocusField::of({oval}, 6000, 4000) == sharp, "the preview and the export read one field");
        const FocusMap masked(shaped, 600, 400, 0, sharp.get());
        check(plain.at(0.875, 0.5, 0) == -1 && masked.at(0.875, 0.5, 0) == 0, "a mask at Deblur 100 % is sharp inside");
        bool same = true;
        for (double fy = 0.05; fy < 1; fy += 0.1)
            for (double fx = 0.05; fx < 0.75; fx += 0.05)
                same = same && masked.at(fx, fy, 0) == plain.at(fx, fy, 0);
        check(same, "outside a mask the focus shape's blur is untouched");
        // a blurring mask goes no further than the focus shape blurs the frame
        {
            LensSimulation wide = shaped;
            wide.falloff = 476;
            const FocusMap open(wide, 600, 400, 0);
            const double most = open.largestShare();
            check(plain.largestShare() == 1 && most > 0.05 && most < 0.9 && std::abs(open.at(1, 1, 0) + most) < 1e-9,
                  "the largest share of the blur is the frame's most blurred point");
            FocusMask blur = oval;
            blur.amount = 100;
            blur.respectFocus = 0;
            const auto all = FocusField::of({blur}, 600, 400);
            blur.respectFocus = 100;
            const auto along = FocusField::of({blur}, 600, 400);
            const FocusMap toAll(wide, 600, 400, 0, all.get()), toAlong(wide, 600, 400, 0, along.get());
            check(std::abs(toAll.at(0.875, 0.5, 0) + most) < 1e-6 && toAlong.at(0.875, 0.5, 0) >= -most - 1e-9 &&
                      toAlong.at(0.875, 0.5, 0) < open.at(0.875, 0.5, 0),
                  "a mask at Blur 100 % blurs as much as the frame's most blurred point, never more");
            // Adaptive blur: as much as the most blurred point within its search radius outside it
            FocusMask near = oval;
            near.points = {{0.65, 0.5}, {0.69, 0.5}, {0.65, 0.56}};   // just outside the focus shape, early in the fall-off
            near.amount = 100;
            near.respectFocus = 0;
            near.adaptive = true;
            near.searchRadius = 30;                                  // of a 600 px wide photo
            const FocusSurround around = FocusSurround::of(wide, 600);
            const auto adapted = FocusField::of({near}, 600, 400, {}, around);
            const FocusMap toNear(wide, 600, 400, 0, adapted.get());
            double ring = 0;
            for (double a = 0; a < 6.2832; a += 0.01)   // the search reaches 54 px from the centre, 57 to be safe
                ring = std::max(ring, open.shapeShare(0.65 + std::cos(a) * 0.095, 0.5 + std::sin(a) * 0.095 * 1.5));
            const double got = -toNear.at(0.65, 0.5, 0);
            check(got > open.shapeShare(0.65, 0.5) && got < most * 0.9 && got <= ring + 1e-6 && got > ring * 0.7,
                  "an adaptive mask at Blur 100 % blurs as its surroundings do, less than the frame's most blurred point");
            // a lower amount never blurs more than 100 %, anywhere under the mask
            {
                FocusMask part = near;
                part.respectFocus = 100;
                bool rising = true;
                double last[3] = {0, 0, 0};
                const double probes[3][2] = {{0.65, 0.5}, {0.67, 0.53}, {0.66, 0.47}};
                for (double amount : {20.0, 40.0, 56.0, 70.0, 85.0, 100.0}) {
                    part.amount = amount;
                    const auto field = FocusField::of({part}, 600, 400, {}, around);
                    const FocusMap at(wide, 600, 400, 0, field.get());
                    for (int i = 0; i < 3; ++i) {
                        const double here = -at.at(probes[i][0], probes[i][1], 0);
                        rising = rising && here >= last[i] - 1e-9;
                        last[i] = here;
                    }
                }
                check(rising, "an adaptive mask blurs more the higher its amount, most at 100 %");
            }
            // picked on the picture: as much as the focus shape blurs that point
            {
                FocusMask picked = near;
                picked.fromPoint = true;
                picked.pointX = 0.85;
                picked.pointY = 0.5;
                const auto field = FocusField::of({picked}, 600, 400, {}, around);
                const double got = -FocusMap(wide, 600, 400, 0, field.get()).at(0.65, 0.5, 0);
                check(std::abs(got - open.shapeShare(0.85, 0.5)) < 1e-4 && got > ring,
                      "an adaptive mask with a picked point at Blur 100 % blurs as that point is blurred");
            }
            // two picked points: the blur runs from the first point's to the second's along the line
            {
                FocusMask two = near;
                two.points = {{0.78, 0.5}, {0.95, 0.5}, {0.78, 0.75}};
                two.feather = 0;
                two.fromPoint = true;
                two.pointX = 0.65;
                two.pointY = 0.5;
                const auto one = FocusField::of({two}, 600, 400, {}, around);
                two.twoPoints = true;
                two.point2X = 0.65;
                two.point2Y = 0.5;
                const auto same = FocusField::of({two}, 600, 400, {}, around);
                check(one->gain == same->gain && one->offset == same->offset && one->cap == same->cap &&
                          one->capGain == same->capGain,
                      "a two-point mask with both points in one place is the one-point mask");
                two.point2X = 0.9;
                const auto field = FocusField::of({two}, 600, 400, {}, around);
                const FocusMap at(wide, 600, 400, 0, field.get());
                const double first = -at.at(0.65, 0.5, 0), second = -at.at(0.9, 0.5, 0), middle = -at.at(0.775, 0.5, 0);
                const double a = open.shapeShare(0.65, 0.5), b = open.shapeShare(0.9, 0.5);
                bool rising = true;
                double last = 0;
                for (double x = 0.62; x < 0.94; x += 0.01) {
                    const double here = -at.at(x, 0.5, 0);
                    rising = rising && here >= last - 1e-6;
                    last = here;
                }
                const double half = std::pow(0.5 * (std::pow(a, 1 / focusMaskCurve) + std::pow(b, 1 / focusMaskCurve)),
                                             focusMaskCurve);
                check(b > a * 1.2 && std::abs(first - a) < 3e-3 && std::abs(second - b) < 3e-3 &&
                          std::abs(middle - half) < 3e-3 && rising && std::abs(-at.at(0.93, 0.5, 0) - b) < 3e-3,
                      "a two-point mask blurs as point 1 there, as point 2 there and past it, evenly between");
                two.pointWeight = -100;
                const auto late = FocusField::of({two}, 600, 400, {}, around);
                two.pointWeight = 100;
                const auto early = FocusField::of({two}, 600, 400, {}, around);
                const double lateMiddle = -FocusMap(wide, 600, 400, 0, late.get()).at(0.775, 0.5, 0);
                const double earlyMiddle = -FocusMap(wide, 600, 400, 0, early.get()).at(0.775, 0.5, 0);
                check(lateMiddle < middle - 1e-3 && earlyMiddle > middle + 1e-3,
                      "Weight left keeps point 1's blur further along the line, right point 2's");
                // deblur: the same course, toward each point's blur
                two.pointWeight = 0;
                two.amount = -100;
                two.respectFalloff = 0;
                const auto down = FocusField::of({two}, 600, 400, {}, around);
                const FocusMap sharper(wide, 600, 400, 0, down.get());
                const double d1 = -sharper.at(0.65, 0.5, 0), d2 = -sharper.at(0.9, 0.5, 0);
                check(d2 > d1 && d2 <= open.shapeShare(0.9, 0.5) + 1e-6 && d1 <= a + 3e-3,
                      "a two-point deblurring mask comes down less toward point 2 than toward point 1");
            }
            // without a focus shape: the frame is sharp, a blurring mask goes to the scene's full blur
            {
                LensSimulation none = wide;
                none.focusShapeOn = false;
                const FocusMap bare(none, 600, 400, 0);
                bool sharp = true;
                for (double fy = 0.05; fy < 1; fy += 0.15)
                    for (double fx = 0.05; fx < 1; fx += 0.15)
                        sharp = sharp && bare.at(fx, fy, 0) == 0;
                LensSimulation inverted = none;
                inverted.inverted = true;
                check(sharp && bare.largestShare() == 1 && FocusMap(inverted, 600, 400, 0).at(0.5, 0.5, 0) == -1,
                      "without a focus shape the whole frame is sharp (inverted: fully blurred)");
                FocusMask blur = oval;
                blur.amount = 100;
                blur.respectFocus = 100;
                blur.adaptive = true;
                none.masks = {blur};
                const std::vector<FocusMask> masks = none.fieldMasks();
                const auto field = FocusField::of(masks, 600, 400, {}, FocusSurround::of(none, 600));
                const FocusMap blurred(none, 600, 400, 0, field.get());
                check(masks[0].respectFocus == 0 && !masks[0].adaptive && wide.fieldMasks() == wide.masks &&
                          std::abs(blurred.at(0.875, 0.5, 0) + 1) < 1e-6 && blurred.at(0.3, 0.5, 0) == 0,
                      "without a focus shape a mask at Blur 100 % blurs as much as the scene, nothing else blurs");
                Recipe r;
                r.lens = none;
                r.lens.enabled = true;
                r.lens.masks[0].twoPoints = true;
                r.lens.masks[0].point2X = 0.25;
                r.lens.masks[0].point2Y = 0.75;
                r.lens.masks[0].pointWeight = -40;
                const Recipe back = recipeFromJson(recipeToJson(r));
                check(!back.lens.focusShapeOn && back.lens.masks.size() == 1 && back.lens.masks[0].twoPoints &&
                          back.lens.masks[0].point2X == 0.25 && back.lens.masks[0].point2Y == 0.75 &&
                          back.lens.masks[0].pointWeight == -40 && recipeFromJson(recipeToJson(Recipe{})).lens.focusShapeOn,
                      "the sidecar keeps Focus shape off and a mask's two points and Weight");
            }
            // Adaptive deblur: the mask's most blurred point comes down to its least blurred surroundings
            {
                FocusMask far = oval;
                far.points = {{0.85, 0.5}, {0.89, 0.5}, {0.85, 0.56}};
                far.respectFocus = 0;
                far.amount = -100;
                far.adaptive = true;
                far.searchRadius = 30;
                far.respectFalloff = 0;
                double inside = 0, least = 1;
                for (double a = 0; a < 6.2832; a += 0.01) {
                    for (double r = 0; r < 0.035; r += 0.002)
                        inside = std::max(inside, open.shapeShare(0.85 + std::cos(a) * r, 0.5 + std::sin(a) * r * 1.5));
                    least = std::min(least, open.shapeShare(0.85 + std::cos(a) * 0.045, 0.5 + std::sin(a) * 0.045 * 1.5));
                }
                const auto field = FocusField::of({far}, 600, 400, {}, around);
                const FocusMap at(wide, 600, 400, 0, field.get());
                const double centre = -at.at(0.85, 0.5, 0);
                far.adaptive = false;
                const auto sharp = FocusField::of({far}, 600, 400, {}, around);
                const double plainDeblur = -FocusMap(wide, 600, 400, 0, sharp.get()).at(0.85, 0.5, 0);
                check(least < inside && centre < open.shapeShare(0.85, 0.5) && centre > plainDeblur + 0.01 &&
                          centre <= least * 1.05 + 1e-6,
                      "an adaptive deblurring mask at -100 % comes down to its surroundings' least blur, not to sharp");
                far.adaptive = true;
                far.fromPoint = true;
                far.pointX = 0.75;
                far.pointY = 0.5;
                far.amount = -100;
                const auto toPoint = FocusField::of({far}, 600, 400, {}, around);
                const double pointed = -FocusMap(wide, 600, 400, 0, toPoint.get()).at(0.85, 0.5, 0);
                check(pointed < open.shapeShare(0.85, 0.5) && pointed <= open.shapeShare(0.75, 0.5) + 1e-4 && pointed > 0,
                      "an adaptive deblurring mask with a picked point comes down to that point's blur");
                // with Respect fall-off the blur under it still grows with the fall-off, only less
                far.fromPoint = false;
                far.searchRadius = 1000;   // reaches the sharp area: the surroundings alone would make it sharp
                far.respectFalloff = 100;
                const auto along = FocusField::of({far}, 600, 400, {}, around);
                const FocusMap kept(wide, 600, 400, 0, along.get());
                const double nearer = -kept.at(0.83, 0.5, 0), further = -kept.at(0.87, 0.5, 0);
                const double ratio = open.shapeShare(0.87, 0.5) / open.shapeShare(0.83, 0.5);
                check(nearer > 0 && further > nearer && std::abs(further / nearer - ratio) < 1e-3 &&
                          std::abs(nearer - open.shapeShare(0.83, 0.5) * std::pow(1 / focusMaskSteeper, focusMaskCurve)) < 1e-4,
                      "adaptive deblur with Respect fall-off keeps the fall-off's course under the mask, a third of its root");
            }
            // in a feather the added blur falls off with the coverage: at most
            // the coverage's part of the way to the full blur, on the root scale
            {
                FocusMask soft = oval;
                soft.points = {{0.85, 0.5}, {0.92, 0.5}, {0.85, 0.6}};
                soft.feather = 0.12;
                soft.amount = 100;
                const auto field = FocusField::of({soft}, 600, 400);
                const std::vector<float> area = FocusField::maskArea(soft, field->width, field->height);
                const double topRoot = std::pow(most, 1 / focusMaskCurve);
                bool falls = true;
                int partial = 0;
                for (int y = 0; y < field->height; y += 7)
                    for (int x = 0; x < field->width; x += 7) {
                        const double m = area[size_t(y) * field->width + x];
                        if (m < 0.05 || m > 0.95)
                            continue;
                        ++partial;
                        const double fx = (x + 0.5) / field->width, fy = (y + 0.5) / field->height;
                        const double q = std::pow(open.shapeShare(fx, fy), 1 / focusMaskCurve);
                        const double got = std::pow(field->apply(open.shapeShare(fx, fy), fx, fy, most), 1 / focusMaskCurve);
                        falls = falls && got <= std::max((1 - m) * q + m * topRoot, q) + 2e-3;
                    }
                check(falls && partial > 100, "a feathered blurring mask's added blur falls off with its coverage");
            }
            near.adaptive = false;
            const auto plainNear = FocusField::of({near}, 600, 400, {}, around);
            check(std::abs(FocusMap(wide, 600, 400, 0, plainNear.get()).at(0.65, 0.5, 0) + most) < 1e-6,
                  "without Adaptive blur the same mask goes to the frame's most blurred point");
        }
        // a feathered mask changes nothing at all beyond its feather, and all of it well inside
        {
            FocusMask soft = oval;
            soft.feather = 0.04;
            soft.points = {{0.2, 0.3}, {0.32, 0.3}, {0.2, 0.48}};
            const auto field = FocusField::make({soft}, 4928, 3264);
            bool untouched = true;
            for (int y = 0; y < field->height; ++y)
                for (int x = 0; x < field->width; ++x)
                    if ((x + 0.5) / field->width > 0.6 || (y + 0.5) / field->height > 0.8)
                        untouched = untouched && field->gain[size_t(y) * field->width + x] == 1 &&
                                    field->offset[size_t(y) * field->width + x] == 0 &&
                                    field->outside[size_t(y) * field->width + x] == 0;
            check(untouched && field->apply(1, 0.2, 0.3) == 0,
                  "a feathered mask is exactly none far outside its outline and exactly all at its middle");
        }
        // a brush mask: freehand strokes add and take away, Find object strokes cover what was found
        {
            FocusMask brush;
            brush.id = "b";
            brush.shape = 3;
            brush.amount = -100;
            brush.feather = 0;
            FocusBrushStroke line;
            line.points = {{0.1, 0.2}, {0.4, 0.2}};
            line.radius = 0.05;
            brush.strokes = {line};
            const std::vector<float> area = FocusField::brushCoverage(brush, 300, 200);
            auto at = [&](const std::vector<float> &a, double fx, double fy) {
                return a[size_t(fy * 200) * 300 + size_t(fx * 300)];
            };
            check(at(area, 0.25, 0.2) == 1 && at(area, 0.25, 0.3) == 0 && at(area, 0.45, 0.2) == 0,
                  "a freehand stroke covers what the brush went over and nothing beyond its radius");
            FocusBrushStroke away = line;
            away.points = {{0.25, 0.2}};
            away.subtract = true;
            brush.strokes.push_back(away);
            const std::vector<float> less = FocusField::brushCoverage(brush, 300, 200);
            check(at(less, 0.25, 0.2) == 0 && at(less, 0.12, 0.2) == 1, "a stroke drawn with Alt takes its area away");
            FocusBrushStroke object;
            object.points = {{0.7, 0.7}};
            object.smart = true;
            brush.strokes = {object};
            const std::vector<float> waiting = FocusField::brushCoverage(brush, 300, 200);
            check(*std::max_element(waiting.begin(), waiting.end()) == 0,
                  "a Find object stroke covers nothing until the object model has answered");
            int fw = 0, fh = 0;
            FocusField::fieldSizeOf(600, 400, fw, fh);
            brush.strokes[0].found.width = fw;
            brush.strokes[0].found.height = fh;
            brush.strokes[0].found.values.assign(size_t(fw) * fh, 0);
            for (int y = fh / 2; y < fh; ++y)
                for (int x = fw / 2; x < fw; ++x)
                    brush.strokes[0].found.values[size_t(y) * fw + x] = 255;
            const auto field = FocusField::of({brush}, 600, 400);
            check(field && field->apply(1, 0.8, 0.8) == 0 && field->apply(1, 0.2, 0.2) == 1,
                  "a brush mask deblurs what its found object covers and leaves the rest");
            Recipe kept;
            kept.lens.enabled = true;
            brush.strokes.push_back(line);
            brush.strokes.push_back(away);
            FocusBrushStroke edge = line;
            edge.autoMask = true;
            edge.found = brush.strokes[0].found;
            brush.strokes.push_back(edge);
            kept.lens.masks = {brush};
            check(recipeFromJson(recipeToJson(kept)).lens.masks == kept.lens.masks,
                  "a brush mask's strokes and found objects are remembered in sidecars");
        }
        // a range keeps a mask only on the picked colour and/or a band of lightness
        {
            const int rw = 40, rh = 20;
            std::vector<float> lab(size_t(rw) * rh * 3);
            for (int y = 0; y < rh; ++y)
                for (int x = 0; x < rw; ++x) {
                    float *v = &lab[(size_t(y) * rw + x) * 3];
                    // left: a light beige, right: a dark green
                    v[0] = x < rw / 2 ? 85.0f : 35.0f;
                    v[1] = x < rw / 2 ? 4.0f : -30.0f;
                    v[2] = x < rw / 2 ? 25.0f : 30.0f;
                }
            FocusMask ranged;
            ranged.id = "r";
            ranged.shape = 1;
            ranged.amount = -100;
            ranged.feather = 0.01;
            ranged.points = {{0.5, 0.5}, {1.5, 0.5}, {0.5, 1.5}};   // over the whole frame
            ranged.rangeColour = true;
            ranged.rangeColours = {{80, 5, 22, 0.2, 0.5}};          // a shade of the beige
            const FocusObject kept = FocusField::rangeOf(ranged, lab, rw, rh);
            check(kept.values[5] == 255 && kept.values[rw - 5] == 0,
                  "a colour range keeps the picked colour, in shade too, and drops another");
            ranged.rangeColour = false;
            ranged.rangeLuminance = true;
            ranged.rangeLow = 50;
            ranged.rangeSmooth = 10;
            const FocusObject light = FocusField::rangeOf(ranged, lab, rw, rh);
            check(light.values[5] == 255 && light.values[rw - 5] == 0, "a lightness range keeps only its band");
            ranged.rangeArea = light;
            const auto before = FocusField::maskArea(ranged, rw, rh);
            check(before[5] > 0.99f && before[rw - 5] > 0.99f, "a range whose area is not made yet keeps everything");
            ranged.rangeFor = FocusField::rangeKey(ranged);
            const auto after = FocusField::maskArea(ranged, rw, rh);
            const auto field = FocusField::of({ranged}, 600, 300);
            check(after[5] > 0.99f && after[rw - 5] < 0.01f && field && field->apply(1, 0.1, 0.5) == 0
                      && field->apply(1, 0.9, 0.5) == 1,
                  "a mask with a made range deblurs only where its range keeps it");
            Recipe saved;
            saved.lens.enabled = true;
            ranged.rangeColour = true;
            ranged.rangeColours = {{80, 5, 22, 0.2, 0.5}, {60, 10, 30, 0.25, 0.4}};
            ranged.rangeFor = FocusField::rangeKey(ranged);
            saved.lens.masks = {ranged};
            check(recipeFromJson(recipeToJson(saved)).lens.masks == saved.lens.masks,
                  "a mask's range, its colours and what it keeps are remembered in sidecars");
            FocusMask whole;
            whole.id = "w";
            whole.shape = 4;
            whole.amount = -100;
            whole.rangeColour = true;
            const auto none = FocusField::maskArea(whole, rw, rh);
            check(*std::max_element(none.begin(), none.end()) == 0, "a colour mask covers nothing before a colour is picked");
            whole.rangeColours = {{80, 5, 22, 0.2, 0.5}};
            whole.rangeArea = FocusField::rangeOf(whole, lab, rw, rh);
            whole.rangeFor = FocusField::rangeKey(whole);
            const auto every = FocusField::of({whole}, 600, 300);
            check(every && every->apply(1, 0.1, 0.5) == 0 && every->apply(1, 0.9, 0.5) == 1,
                  "a colour mask covers every part of the frame with the picked colour and nothing else");
            FocusBrushStroke narrow;
            narrow.points = {{0.1, 0.2}, {0.1, 0.8}};
            narrow.radius = 0.15;
            whole.feather = 0;
            whole.strokes = {narrow};
            const auto painted = FocusField::of({whole}, 600, 300);
            check(painted && painted->apply(1, 0.1, 0.5) == 0 && painted->apply(1, 0.4, 0.5) == 1
                      && painted->apply(1, 0.9, 0.5) == 1,
                  "brush strokes narrow a colour mask to where they went");
            saved.lens.masks = {whole};
            check(recipeFromJson(recipeToJson(saved)).lens.masks == saved.lens.masks,
                  "a colour mask is remembered in sidecars");
        }
        // Feather along object: a dark bar 4 pixels thick across a light background
        {
            const int bw = 400, bh = 240;
            std::vector<float> lab(size_t(bw) * bh * 3);
            const auto inBar = [](int y) { return y >= 118 && y < 122; };
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x) {
                    float *v = &lab[(size_t(y) * bw + x) * 3];
                    v[0] = inBar(y) ? 40.0f : 75.0f;
                    v[1] = inBar(y) ? 10.0f : 0.0f;
                    v[2] = inBar(y) ? 20.0f : 5.0f;
                }
            // the mask: the bar from x 40 to 120, as an Auto Mask stroke found it
            FocusMask along;
            along.id = "along";
            along.shape = 3;
            along.amount = -100;
            along.feather = 0.25;   // 60 pixels
            FocusBrushStroke stroke;
            stroke.points = {{0.1, 0.5}, {0.3, 0.5}};
            stroke.radius = 0.05;
            stroke.autoMask = true;
            stroke.found.width = bw;
            stroke.found.height = bh;
            stroke.found.values.assign(size_t(bw) * bh, 0);
            for (int y = 118; y < 122; ++y)
                for (int x = 40; x < 120; ++x)
                    stroke.found.values[size_t(y) * bw + x] = 255;
            along.strokes = {stroke};
            const std::vector<float> plain = FocusField::maskArea(along, bw, bh);
            along.featherAlong = true;
            check(FocusField::maskArea(along, bw, bh) == plain && !FocusField::featherAlongReady(along),
                  "Feather along object keeps the plain Feather until its area is made");
            along.featherArea = FocusField::featherAlongOf(along, lab, bw, bh);
            along.featherFor = FocusField::featherKey(along);
            const std::vector<float> grown = FocusField::maskArea(along, bw, bh);
            const auto at = [&](const std::vector<float> &a, int x, int y) { return a[size_t(y) * bw + x]; };
            float outside = 0;
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x)
                    if (y < 116 || y > 123)
                        outside = std::max(outside, at(grown, x, y));
            bool core = true;
            for (int y = 118; y < 122; ++y)
                for (int x = 40; x < 120; ++x)
                    core = core && at(grown, x, y) == 1.0f;
            check(core, "Feather along object keeps a thin mask at full strength");
            check(at(plain, 80, 119) > 0.97f && at(plain, 80, 120) > 0.97f,
                  "the plain Feather keeps a thin brush mask nearly whole at its middle");
            check(outside < 0.01f && at(plain, 80, 100) > 0.05f,
                  "Feather along object leaves the background beside a thin object alone");
            check(std::abs(at(grown, 150, 119) - 0.5f) < 0.05f && at(grown, 125, 119) > 0.8f && at(grown, 185, 119) < 0.02f,
                  "Feather along object fades along the object over the Feather's length, half at half of it");
            along.objectTolerance = 60;
            check(!FocusField::featherAlongReady(along) && FocusField::maskArea(along, bw, bh) == plain,
                  "a changed Object tolerance asks for a new area and keeps the plain Feather meanwhile");
            along.objectTolerance = 25;
            along.featherAlong = false;
            check(FocusField::maskArea(along, bw, bh) == plain, "Feather along object off: the plain Feather, to the bit");
            along.featherAlong = true;
            Recipe saved;
            saved.lens.enabled = true;
            saved.lens.masks = {along};
            const Recipe back = recipeFromJson(recipeToJson(saved));
            check(back.lens.masks == saved.lens.masks && FocusField::featherAlongReady(back.lens.masks.front()),
                  "Feather along object, its tolerance and its area are remembered in sidecars");
            // an oval over the bar's left part: the same, from its filled outline
            FocusMask oval = along;
            oval.shape = 1;
            oval.strokes.clear();
            oval.points = {{0.2, 119.5 / bh}, {0.25, 119.5 / bh}, {0.2, 119.5 / bh + 1.5 / bh}};
            oval.featherArea = FocusField::featherAlongOf(oval, lab, bw, bh);
            oval.featherFor = FocusField::featherKey(oval);
            const std::vector<float> ovalArea = FocusField::maskArea(oval, bw, bh);
            float ovalOutside = 0;
            for (int x = 0; x < bw; ++x)
                ovalOutside = std::max(ovalOutside, at(ovalArea, x, 100));
            check(FocusField::featherAlongReady(oval) && at(ovalArea, 80, 119) == 1.0f && at(ovalArea, 120, 119) > 0.5f
                      && ovalOutside < 0.01f,
                  "Feather along object works on an oval too");
            FocusMask gradient = oval;
            gradient.shape = 2;
            check(FocusField::featherKey(gradient).empty() && !FocusField::featherAlongReady(gradient),
                  "a gradient has no Feather along object");
            // a gradient's Feather: from the middle down, full at y 0.4, none at 0.6
            FocusMask ramp;
            ramp.id = "ramp";
            ramp.shape = 2;
            ramp.amount = 100;
            ramp.points = {{0.5, 0.4}, {0.5, 0.6}};
            const std::vector<float> hard = FocusField::maskArea(ramp, bw, bh);
            const auto row = [&](const std::vector<float> &a, double fy) { return at(a, bw / 2, int(fy * bh)); };
            ramp.gradientFeather = 0.05;
            const std::vector<float> softened = FocusField::maskArea(ramp, bw, bh);
            check(row(hard, 0.38) == 1.0f && row(hard, 0.62) == 0.0f && row(softened, 0.38) < 0.995f
                      && row(softened, 0.62) > 0.005f && std::abs(row(softened, 0.5) - row(hard, 0.5)) < 0.02f
                      && row(softened, 0.1) > 0.999f && row(softened, 0.9) < 0.001f,
                  "a gradient's Feather fades it in before its first line and out past its second");
            ramp.inverted = true;
            const std::vector<float> flipped = FocusField::maskArea(ramp, bw, bh);
            check(std::abs(row(flipped, 0.62) + row(softened, 0.62) - 1) < 1e-6f, "an inverted gradient's Feather is its mirror");
            Recipe ramps;
            ramps.lens.enabled = true;
            ramps.lens.masks = {ramp};
            check(recipeFromJson(recipeToJson(ramps)).lens.masks == ramps.lens.masks, "a gradient's Feather is remembered in sidecars");
        }
        oval.points = {{0.5, 0.5}, {0.6, 0.5}, {0.5, 0.7}};     // over the focus shape's sharp middle
        auto root = [](double k) { return std::pow(k, 1 / focusMaskCurve); };
        auto share = [](double q) { return std::pow(std::clamp(q, 0.0, 1.0), focusMaskCurve); };
        // Deblur: the share's root drawn toward 0 by the amount
        oval.amount = -40;
        const auto part = FocusField::of({oval}, 600, 400);
        check(part->apply(0, 0.5, 0.5) == 0 && std::abs(part->apply(1, 0.5, 0.5) - share(0.6)) < 1e-6 &&
                  std::abs(part->apply(0.3, 0.5, 0.5) - share(0.6 * root(0.3))) < 1e-6,
              "a deblurring mask takes its amount off the share, on the progressive scale");
        // Blur, Respect fall-off 0 %: everything past the sharp area toward the full blur alike
        {
            FocusMask blur = oval;
            blur.amount = 100;
            blur.respectFalloff = 0;
            const auto even = FocusField::of({blur}, 600, 400);
            const FocusMap added(shaped, 600, 400, 0, even.get());
            check(plain.at(0.5, 0.5, 0) == 0 && added.at(0.5, 0.5, 0) == 0 && even->apply(0, 0.5, 0.5) == 0,
                  "a blurring mask keeps the focus shape's sharp area sharp");
            check(std::abs(even->apply(0.02, 0.5, 0.5) - 1) < 1e-6 && std::abs(even->apply(0.3, 0.5, 0.5) - 1) < 1e-6,
                  "at Respect fall-off 0 % all past the sharp area gets the full blur");
            blur.amount = 50;
            const auto half = FocusField::of({blur}, 600, 400);
            check(std::abs(half->apply(0.3, 0.5, 0.5) - share(0.5 * root(0.3) + 0.5)) < 1e-6,
                  "at Blur 50 % halfway toward it");
            // Respect fall-off 100 %: the share made steeper, so the added blur follows the fall-off
            blur.amount = 100;
            blur.respectFalloff = 100;
            const auto steep = FocusField::of({blur}, 600, 400);
            check(steep->apply(0, 0.5, 0.5) == 0 &&
                      std::abs(steep->apply(0.01, 0.5, 0.5) - share(focusMaskSteeper * root(0.01))) < 1e-6 &&
                      steep->apply(0.01, 0.5, 0.5) > 0.01 && steep->apply(0.3, 0.5, 0.5) == 1,
                  "at Respect fall-off 100 % the added blur grows with the focus fall-off");
            blur.respectFalloff = 50;
            const auto between = FocusField::of({blur}, 600, 400);
            const double q = root(0.01), edge = FocusField::outsideFocusArea(q);
            check(std::abs(between->apply(0.01, 0.5, 0.5) - share(0.5 * focusMaskSteeper * q + 0.5 * edge)) < 1e-6,
                  "between the two the target is their mix");
            // Respect focus area 0 %: the sharp area is blurred too, whatever the fall-off
            blur.respectFocus = 0;
            const auto into = FocusField::of({blur}, 600, 400);
            blur.amount = 50;
            const auto halfInto = FocusField::of({blur}, 600, 400);
            check(into->apply(0, 0.5, 0.5) == 1 && into->apply(0.3, 0.5, 0.5) == 1 &&
                      std::abs(halfInto->apply(0, 0.5, 0.5) - share(0.5)) < 1e-6,
                  "at Respect focus area 0 % a blurring mask blurs the sharp area as well");
            blur.respectFocus = 100;
            // a neutral mask over a deblurring one leaves it as it was
            FocusMask neutral = oval;
            neutral.id = "n";
            neutral.amount = 0;
            const auto under = FocusField::of({oval, neutral}, 600, 400);
            check(under->gain == part->gain && under->offset == part->offset && under->outside == part->outside,
                  "a mask at the middle changes nothing, also over another");
        }
        // two feathered masks over each other: where each covers half, a
        // quarter of the blur stays, and nothing ever exceeds the scene's blur
        FocusMask left = oval, right = oval;
        left.id = "l"; right.id = "r";
        left.amount = right.amount = -100;
        left.feather = right.feather = 0.05;
        left.points = {{0.35, 0.5}, {0.5, 0.5}, {0.35, 0.8}};
        right.points = {{0.65, 0.5}, {0.5, 0.5}, {0.65, 0.8}};
        const auto one = FocusField::of({left}, 600, 400), other = FocusField::of({right}, 600, 400);
        const auto both = FocusField::of({left, right}, 600, 400), swapped = FocusField::of({right, left}, 600, 400);
        double worst = 0, order = 0, least = 1, most = 0;
        for (int i = 0; i < both->width * both->height; ++i) {
            worst = std::max(worst, double(std::abs(both->gain[i] - one->gain[i] * other->gain[i])));
            order = std::max(order, double(std::abs(both->gain[i] - swapped->gain[i])));
            least = std::min(least, double(both->gain[i]));
            most = std::max(most, double(both->gain[i] + both->offset[i] + both->outside[i]));
        }
        // on the masks' progressive scale (focusMaskCurve): half the coverage leaves 0.5^2.5 of the blur
        const double seam = std::pow(one->apply(1, 0.5, 0.5), 1 / focusMaskCurve);
        check(std::abs(seam - 0.5) < 0.05 &&
              std::abs(std::pow(both->apply(1, 0.5, 0.5), 1 / focusMaskCurve) - seam * seam) < 0.01,
              "where two sharp masks each cover half, each halves what the other leaves");
        check(std::abs(one->apply(1, 0.5, 0.5) - std::pow(seam, 2.5)) < 1e-9 && one->apply(1, 0.5, 0.5) < 0.22,
              "across a feather the blur falls fast at first: half the coverage leaves under a quarter of it");
        check(worst < 1e-6 && order < 1e-6 && least >= 0 && most <= 1 + 1e-6,
              "overlapping masks never count twice: the share stays between none and all of the blur");
        FocusMask more = left, less = right;
        more.amount = less.amount = 100;
        more.respectFalloff = less.respectFalloff = 0;
        const auto doubled = FocusField::of({more, less}, 600, 400);
        double over = 0;
        for (int i = 0; i < doubled->width * doubled->height; ++i)
            over = std::max(over, double(doubled->gain[i] + doubled->offset[i] + doubled->outside[i]));
        check(over <= 1 + 1e-6 && doubled->apply(1, 0.5, 0.5) > 1 - 1e-6 && doubled->apply(1, 0.5, 0.5) <= 1,
              "two masks adding blur over each other stop at the scene's full blur");
        // A mask is drawn on the picture the lens shows; the blur is made before the lens's
        // distortion moves the picture. The field the blur reads holds each mask where the
        // lens will show it (FocusWarp): a barrel of 4.3 % at Distortion 200 %.
        {
            FocusWarp warp;
            for (int i = 0; i <= 8; ++i)
                warp.nodes.push_back({i / 8.0, -0.043 * (i / 8.0) * (i / 8.0)});
            warp.gain = 2;
            warp.fill = 1 - 2 * 0.043;
            FocusMask soft = oval;
            soft.amount = -100;
            soft.feather = 0.01;
            soft.points = {{0.2, 0.3}, {0.32, 0.3}, {0.2, 0.48}};
            const auto drawn = FocusField::of({soft}, 4928, 3264);
            check(FocusField::of({soft}, 4928, 3264, FocusWarp{}) == drawn, "without distortion the blur reads the field as drawn");
            for (const bool fades : {false, true}) {
                // Fading in outside the focus shape, a warp of twice the lens's own folds the
                // picture over at the shape's edge (two places show one point); at the lens's
                // own distortion every point is shown once.
                warp.fades = fades;
                warp.gain = fades ? 1 : 2;
                warp.fill = 1 - warp.gain * 0.043;
                warp.shape = shaped;
                warp.shape.depthRange = 0;
                const auto read = FocusField::of({soft}, 4928, 3264, warp);
                double back = 0, apart = 0, moved = 0;
                for (double fy = 0.06; fy < 1; fy += 0.11) {
                    for (double fx = 0.04; fx < 1; fx += 0.07) {
                        // the lens shows at (fx, fy) what the blurred picture holds at (x, y)
                        double x = fx * 4928, y = fy * 3264;
                        FocusField::source(warp, 4928, 3264, x, y);
                        moved = std::max(moved, std::hypot(x - fx * 4928, y - fy * 3264));
                        double sx = x, sy = y;
                        FocusField::shown(warp, 4928, 3264, sx, sy);
                        back = std::max(back, std::hypot(sx - fx * 4928, sy - fy * 3264));
                        apart = std::max(apart, std::abs(read->apply(1, x / 4928, y / 3264) - drawn->apply(1, fx, fy)));
                    }
                }
                check(moved > (fades ? 30 : 60) && back < 0.05, fades ? "the fading warp is undone to a twentieth of a pixel"
                                                        : "the warp is undone to a twentieth of a pixel");
                check(read != drawn && apart < 0.02, fades ? "with a fading warp a mask acts where it was drawn"
                                                             : "through the lens's distortion a mask acts where it was drawn");
            }
        }
        // a later mask wins over an earlier one where both cover fully
        more.points = less.points = {{0.5, 0.5}, {0.7, 0.5}, {0.5, 0.7}};
        more.feather = less.feather = 0;
        less.amount = -100;
        check(FocusField::of({more, less}, 600, 400)->apply(0.5, 0.5, 0.5) == 0 &&
              FocusField::of({less, more}, 600, 400)->apply(0.5, 0.5, 0.5) == 1,
              "where two masks cover fully the later one in the list decides");
        // what a render's pixels read (GpuGraph::depthPlane) is the field the focus map reads
        std::vector<float> plane(size_t(64) * 48 * 4);
        both->plane(6000, 4000, 2900, 1900, 64, 48, plane.data(), 4);
        double apart = 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x) {
                const float *p = &plane[(size_t(y) * 64 + x) * 4];
                const double k = 0.7;
                const double q = std::pow(k, 1 / focusMaskCurve);
                // decoded as the kernels' maskedShare does
                const double gainAt = double(p[1]) * 2048, gain = std::floor(gainAt) / 2048;
                const double capGain = 1 - (gainAt - std::floor(gainAt)) / 0.999;
                const double outside = std::floor(p[3] + 0.0005) / 1023, cap = (p[3] - std::floor(p[3])) / 0.999;
                const double here = p[1] == 1 && p[2] == 0 && p[3] == 0 ? k
                    : std::pow(std::clamp(gain * q + p[2] + outside * FocusField::outsideFocusArea(q), 0.0,
                                          std::max(cap + capGain * q, q)), focusMaskCurve);
                apart = std::max(apart, std::abs(here - both->apply(k, (2900 + x + 0.5) / 6000, (1900 + y + 0.5) / 4000)));
            }
        // (the gain travels in 2048ths, beside the ceiling's share of the point's own root)
        check(apart < 1e-3, "a render's tile reads the same field as the focus map");
        // with a depth map the mask scales the scene's own defocus
        shaped.depthRange = 100;
        shaped.depthField = 0;
        FocusMask aside = oval;
        aside.points = {{0.875, 0.5}, {0.95, 0.5}, {0.875, 0.7}};   // outside the focus shape, at its full blur
        const auto scaled = FocusField::of({aside}, 600, 400);
        const FocusMap deep(shaped, 600, 400, 0.5, scaled.get());
        check(std::abs(deep.at(0.875, 0.5, 0) + share(0.6)) < 1e-6 && deep.at(0.875, 0.5, 0.5) == 0,
              "with a depth map a mask scales the scene's defocus and keeps the focus's depth sharp");
        // sidecars
        Recipe saved;
        saved.lens = shaped;
        saved.lens.enabled = true;
        saved.lens.masks = {left, right, more};
        saved.lens.masks[1].inverted = true;
        saved.lens.masks[1].amount = 25;
        saved.lens.masks[1].respectFocus = 70;
        saved.lens.masks[1].respectFalloff = 40;
        saved.lens.masks[2].enabled = false;
        saved.lens.masks[2].shape = 2;
        saved.lens.masks[2].name = "Foreground";
        const Recipe restored = recipeFromJson(recipeToJson(saved));
        check(restored.lens.masks == saved.lens.masks, "focus masks are remembered in sidecars");
        // masks saved with Blur and Keep focus area sharp, before Deblur / blur
        {
            QJsonObject json = recipeToJson(saved), lens = json.value("lensSimulation").toObject();
            QJsonArray list = lens.value("focusMasks").toArray();
            QJsonObject kept = list[0].toObject(), set = list[1].toObject();
            for (QJsonObject *o : {&kept, &set}) {
                o->remove("amount");
                o->remove("respectFocus");
                o->remove("respectFalloff");
                o->insert("blur", 40);
            }
            kept.insert("keepFocusArea", true);
            set.insert("keepFocusArea", false);
            list[0] = kept;
            list[1] = set;
            lens.insert("focusMasks", list);
            json.insert("lensSimulation", lens);
            const Recipe old = recipeFromJson(json);
            const double r40 = std::pow(0.4, 1 / 2.5);
            check(std::abs(old.lens.masks[0].amount + 100 * (1 - r40)) < 1e-9 && old.lens.masks[0].respectFocus == 100 &&
                      old.lens.masks[0].respectFalloff == 100 && std::abs(old.lens.masks[1].amount - (200 * r40 - 100)) < 1e-9 &&
                      old.lens.masks[1].respectFocus == 0 && old.lens.masks[1].respectFalloff == 0,
                  "older focus masks open with their Blur on the Deblur / blur scale");
        }
        check(recipeFromJson(recipeToJson(Recipe{})).lens.masks.empty() &&
              !recipeToJson(saved).value("lensSimulation").toObject().value("focusMasks").toArray().isEmpty(),
              "an edit without focus masks writes none");
    }
    // From the depth model's output to the map (tools/depth/DepthPipeline.h):
    // a wall 2 m away on the left, one 8 m away on the right, sky above.
    {
        using namespace depthmap;
        int seenWidth = 0, seenHeight = 0;
        modelSize(5184, 3456, 1036, seenWidth, seenHeight);
        check(seenWidth == 1036 && seenHeight == 686, "the depth model sees a 3:2 picture at 1036 x 686");
        const int w = 70, h = 42, width = 350, height = 210;
        ModelOutput model{w, h, std::vector<float>(size_t(w) * h), std::vector<float>(size_t(w) * h, 1.0f), 2.0f};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                // times the scale of 2: 2 m and 8 m. The model's steps lie
                // a pixel of its own, five of the picture's, beside the picture's edges.
                model.z[size_t(y) * w + x] = x < 36 ? 1.0f : 4.0f;
                if (y < 9) model.mask[size_t(y) * w + x] = 0;
            }
        std::vector<uint8_t> picture(size_t(width) * height * 3);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < 3; ++c)
                    picture[(size_t(y) * width + x) * 3 + c] = uint8_t(y < 40 ? 200 : x < 175 ? 40 + 30 * c : 150 - 20 * c);
        const Map map = toMap(model, picture, width, height);
        const auto at = [&](int x, int y) { return double(map.inverse[size_t(y) * width + x]); };
        check(std::abs(at(60, 120) - 0.5) < 0.005 && std::abs(at(300, 120) - 0.125) < 0.002,
              "the depth map holds one over each wall's distance in metres");
        check(at(100, 10) == 0 && at(100, 80) > 0, "the sky lies at infinity in the depth map");
        int ramp = 0;
        for (int x = 0; x < width; ++x)
            if (at(x, 120) < 0.5 - 0.02 && at(x, 120) > 0.125 + 0.03) ++ramp;
        check(ramp == 0, "a step in depth is a single pixel wide in the depth map, not the model's blur");
        check(at(174, 120) > 0.45 && at(175, 120) < 0.16 && at(100, 39) == 0 && at(100, 40) > 0.45,
              "a step in depth lies on the picture's edge beside it, not where the model put it");
        // the parts of it
        std::vector<float> spike(21 * 21, 0.0f);
        spike[10 * 21 + 10] = 1;
        const std::vector<float> spread = extreme(spike, 21, 21, 3, true);
        check(std::count(spread.begin(), spread.end(), 1.0f) == 33 && spread[10 * 21 + 13] == 1 && spread[7 * 21 + 12] == 0,
              "the largest value is taken within a round reach");
        std::vector<float> flat(40 * 30 * 3, 0.25f);
        const std::vector<float> smaller = resize(flat, 40, 30, 3, 13, 7, areaTaps);
        check(std::all_of(smaller.begin(), smaller.end(), [](float v) { return std::abs(v - 0.25f) < 1e-6f; }),
              "reducing a picture for the depth model keeps its mean");
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    QString packsDir = PackLibrary::defaultDirectory();
    if (const qsizetype i = args.indexOf("--packs"); i >= 0 && i + 1 < args.size()) {
        packsDir = args[i + 1];
        args.remove(i, 2);
    }
    if (!args.isEmpty()) {
        std::fprintf(stderr, "usage: flxport-checks [--packs DIR]\n");
        return 2;
    }

    try {
        PackLibrary packs(packsDir);
        // The paper as a film is picked (Settings, Film & Paper), in both rules:
        // tests/app's sequence, the memory kept as the documents keep it.
        Recipe r;
        PaperMemory memory;
        PaperRule rule = PaperRule::FollowsFilm;
        auto pick = [&](const std::string &stock) { r = pickingFilm(r, stock, packs, rule, memory); };
        auto paper = [&](const std::string &stock) {
            rememberPaper(memory, stock, r.filmStock, packs);
            r.printStock = stock;
        };
        auto from = [&](const std::string &film, const std::string &on) {
            r.filmStock = film;
            r.printStock = on;
        };

        std::printf("the paper follows the film\n");
        from("kodak_portra_400", "kodak_portra_endura");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_ektacolor_edge", "Gold 200 brings its own paper, Ektacolor Edge (" + r.printStock + ")");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "Tri-X its own, Multigrade (" + r.printStock + ")");
        paper("kodak_portra_endura");
        pick("ilford_hp5_plus");
        check(r.printStock == "ilford_multigrade_rc_deluxe",
              "HP5 its own again, whatever was chosen for Tri-X (" + r.printStock + ")");
        pick("kodak_exr_200t");
        check(r.printStock == "fujifilm_fcp_3519", "EXR 200T moves the print onto F-CP 3519 (" + r.printStock + ")");
        pick("fujifilm_eterna_500t");
        check(r.printStock == "fujifilm_fcp_3510", "Eterna 500T onto its own, F-CP 3510");
        pick("kodak_5251_50t");
        check(r.printStock == "kodak_5385", "5251 onto its companion print film, 5385 (" + r.printStock + ")");
        pick("kodak_double_x_5222");
        check(r.printStock == "kodak_2302", "Double-X onto its silver release print film, 2302 (" + r.printStock + ")");
        paper("kodak_2393");
        pick("kodak_vision3_250d");
        check(r.printStock == "kodak_2383", "Vision3 250D onto 2383, from a print film chosen by hand too");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_portra_endura", "a still film leaves the print film for its own paper");

        std::printf("the paper stays with the kind of film\n");
        memory.clear();
        rule = PaperRule::StaysWithKind;
        from("kodak_portra_400", "kodak_portra_endura");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_portra_endura", "Gold 200 stays on the colour paper Portra 400 was on");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe",
              "Tri-X, the first black-and-white film, its own paper (" + r.printStock + ")");
        pick("ilford_hp5_plus");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "another black-and-white film keeps the paper");
        paper("kodak_portra_endura");
        pick("kodak_tri_x_400");
        check(r.printStock == "kodak_portra_endura", "a colour paper chosen for a silver film stays with the next one");
        paper("ilford_multigrade_rc_deluxe");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_portra_endura", "back to colour film, back to the colour paper it was on");
        paper("fujifilm_crystal_archive_typeii");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "back to black and white, back to its paper");
        pick("kodak_gold_200");
        check(r.printStock == "fujifilm_crystal_archive_typeii",
              "and to colour again, the colour paper picked last (" + r.printStock + ")");
        pick("kodak_exr_200t");
        check(r.printStock == "fujifilm_fcp_3519", "the first motion picture film, its own print film, F-CP 3519");
        pick("fujifilm_eterna_500t");
        check(r.printStock == "fujifilm_fcp_3519", "another motion picture film keeps the print film");
        paper("kodak_2393");
        pick("kodak_vision3_250d");
        check(r.printStock == "kodak_2393", "a print film chosen by hand stays (" + r.printStock + ")");
        pick("kodak_double_x_5222");
        check(r.printStock == "kodak_2302", "Double-X, the first silver motion picture film, its own print film, 2302");
        pick("kodak_vision3_500t");
        check(r.printStock == "kodak_2393", "back to colour motion picture film, back to its print film (" + r.printStock + ")");
        pick("kodak_portra_400");
        check(r.printStock == "fujifilm_crystal_archive_typeii", "a still film leaves the print film for its colour paper");
        paper("kodak_2383");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_2383", "a print film chosen for a still film stays");
        pick("fujifilm_provia_100f");
        check(r.printStock == "kodak_2383", "a slide, seen on the light table, leaves the paper as it was");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_2383", "and the colour negative after it keeps it");
        check(std::string(paperRuleName(PaperRule::FollowsFilm)) == "film" && paperRuleNamed("kind") == PaperRule::StaysWithKind
                  && paperRuleNamed("") == PaperRule::StaysWithKind
                  && filmKindNamed(filmKindName(FilmKind::BlackAndWhiteMotionPicture)) == FilmKind::BlackAndWhiteMotionPicture
                  && std::string(filmKindName(FilmKind::ColourMotionPicture)) == "colourMotionPicture",
              "the rule and the kinds by the names the Mac keeps them under");

        std::printf("a picture's start: the default film and paper\n");
        Recipe start = startingRecipe(packs, "", "");
        check(start.filmStock == "kodak_portra_400" && start.printStock == "kodak_portra_endura",
              "with nothing set, Portra 400 on its own paper, as before");
        start = startingRecipe(packs, "kodak_tri_x_400", "");
        check(start.filmStock == "kodak_tri_x_400" && start.printStock == "ilford_multigrade_rc_deluxe"
                  && start.grade == double(packs.pack("kodak_tri_x_400").defaultGrade()),
              "a default film alone, on its own paper at its own grade (" + start.printStock + ")");
        start = startingRecipe(packs, "kodak_tri_x_400", "kodak_portra_endura");
        check(start.filmStock == "kodak_tri_x_400" && start.printStock == "kodak_portra_endura",
              "and on the default paper set");
        start = startingRecipe(packs, "fujifilm_provia_100f", "");
        check(start.filmStock == "fujifilm_provia_100f" && !start.scanFilm
                  && packs.pack("fujifilm_provia_100f").isViewedDirectly(start.scanFilm),
              "a default slide is seen on the light table");
        start = startingRecipe(packs, "not_a_film", "not_a_paper");
        check(start.filmStock == "kodak_portra_400" && start.printStock == "kodak_portra_endura",
              "a default film or paper no longer in the app falls back to Portra 400 and its paper");

        std::printf("a paper's own default contrast: albumen opens harder\n");
        {
            const double albumen = double(packs.pack("albumen_gold_toned_1870").defaultGrade());
            check(albumen > 67 && albumen < 69, "albumen paper's own default is near R68");
            Recipe a = startingRecipe(packs, "nbs_1922_ordinary_plate", "albumen_gold_toned_1870");
            check(a.grade == albumen, "a plate starting on albumen opens at the paper's grade");
            a = pickingPaper(a, "artura_iris_glossy_1920", packs);
            check(a.grade == double(kGradeReference), "a grade left at the default goes back with another paper");
            a = pickingPaper(a, "albumen_gold_toned_1870", packs);
            check(a.grade == albumen, "and comes again with albumen");
            a.grade = 90;
            a = pickingPaper(a, "artura_iris_glossy_1920", packs);
            check(a.grade == 90, "a grade set by hand stays when the paper changes");
            Recipe p = startingRecipe(packs, "harman_phoenix_200", "albumen_gold_toned_1870");
            const double phoenix = double(packs.pack("harman_phoenix_200").defaultGrade());
            check(std::abs(p.grade - phoenix * albumen / double(kGradeReference)) < 1e-9,
                  "a film's own default and the paper's multiply");
            p = loadingFilm(p, "kodak_portra_400", packs);
            check(p.printStock == "albumen_gold_toned_1870" && p.grade == albumen,
                  "a film change keeps a default grade at the default for the new film on this paper");
        }
        groupChecks(packs);
        filmMenuChecks(packs);
        colourFilterChecks(packs);
        instantChecks(packs);
        screenPlateChecks(packs);
        commentChecks(packs);
        ovalChecks(packs);
        lensGuideChecks();
        lensListChecks();
        lensSharpnessChecks();
        {
            QTemporaryDir opticsDir;
            check(opticsDir.isValid(), "temporary profile library");
            psf::setUserDirectory(opticsDir.filePath("profiles"));
            const QString example = ":/legacy-lens-profiles/02-soap-bubble.flxpsf";
            const QString imported = psf::importFile(example);
            check(imported.size()==64 && psf::importFile(example)==imported, "idempotent immutable profile import");
            auto external = psf::slice(imported, 4, 2);
            auto internal = psf::slice("builtin:02-soap-bubble", 4, 2);
            check(external && internal && external->taps==internal->taps &&
                  external->data.size()==internal->data.size() &&
                  std::memcmp(external->data.data(),internal->data.data(),external->data.size()*sizeof(Vec4))==0,
                  "imported and bundled PSFs return identical optical samples");
            QFile broken(opticsDir.filePath("invalid.flxpsf"));
            if (broken.open(QIODevice::WriteOnly)) { broken.write("{}"); broken.close(); }
            bool rejected=false;
            try { psf::importFile(broken.fileName()); } catch (const std::runtime_error &) { rejected=true; }
            check(rejected && QDir(opticsDir.filePath("profiles")).entryList({"*.flxpsf"},QDir::Files).size()==1,
                  "invalid imports leave the lens library intact");
            // The current lenses: the shipped atlases and the traced designs
            // that are not legacy, by name. No fixed count, so lenses can be added.
            QStringList current;
            for (const QString &file : QDir(":/lens-profiles").entryList({"*.flxpsf"}, QDir::Files))
                current << "builtin:" + file.chopped(7);
            {
                QFile designs(":/lens-designs/designs.json");
                check(designs.open(QIODevice::ReadOnly), "the traced lenses' prescriptions are embedded");
                for (const QString &key : QJsonDocument::fromJson(designs.readAll()).object().keys())
                    if (!psf::isLegacy("builtin:" + key)) current << "builtin:" + key;
            }
            current.sort();
            current.removeDuplicates();
            const auto profiles = psf::catalog();
            check(current.size() >= 10 && profiles.size() == size_t(current.size()) + 1,
                  "every current lens plus the imported test profile");
            check(psf::catalog("builtin:tronnier-50").size() == size_t(current.size()) + 2 && psf::slice("builtin:tronnier-50",4,2),
                  "an old recipe still resolves its original lens without offering it to new pictures");
            {
                // The menu lists real lenses from oldest to newest (their IDs
                // begin with the year), then the look models.
                QStringList order;
                for (const auto &entry : profiles) if (entry.id.startsWith("builtin:")) order << entry.id;
                static const QRegularExpression byYear("^builtin:(1[89]|20)[0-9][0-9]-"), look("^builtin:art-");
                bool looksLast = true;
                for (int i = 1; i < order.size(); ++i)
                    if (look.match(order[i - 1]).hasMatch() && !look.match(order[i]).hasMatch()) looksLast = false;
                bool named = true, byAge = true;
                for (const QString &id : order) if (!byYear.match(id).hasMatch() && !look.match(id).hasMatch()) named = false;
                for (int i = 1; i < order.size(); ++i)
                    if (byYear.match(order[i]).hasMatch() && order[i].mid(8, 4) < order[i - 1].mid(8, 4)) byAge = false;
                check(order == current && looksLast && named && byAge && byYear.match(order.value(0)).hasMatch(),
                      "lens menu runs from old to new");
                // Every lens in the menu loads (a traced one is traced here); one
                // that does not says why instead of leaving the menu silently.
                for (const auto &entry : profiles) {
                    if (!entry.id.startsWith("builtin:")) continue;
                    const auto loaded = psf::slice(entry.id, entry.apertureMin, entry.focusMin);
                    check(loaded && !loaded->data.empty() && psf::traceError(entry.id).isEmpty(),
                          ("lens loads: " + entry.id + " " + psf::traceError(entry.id)).toStdString());
                }
                auto open = psf::slice("builtin:1956-nikkor-n-50", 1.1, 1), stopped = psf::slice("builtin:1956-nikkor-n-50", 8, 1);
                check(open && stopped && open->cornerEV < stopped->cornerEV - 0.8,
                      "the traced f/1.1 lens vignettes far more wide open than stopped down");
                auto ring = psf::slice("builtin:1983-olympus-reflex-500", 8, 10);
                check(ring && ring->taps == 128, "the traced mirror lens loads with 128 rays per node");
                // Distortion and lateral colour come from the traced chief rays.
                auto nikkor = psf::slice("builtin:1956-nikkor-n-50", 1.1, 1);
                auto sonnar = psf::slice("builtin:1932-zeiss-sonnar-50", 1.5, 1);
                check(nikkor && nikkor->character.distortion.size() == nikkor->character.field.size() &&
                      nikkor->character.distortion.back() < -0.03f, "the f/1.1 lens shows barrel distortion");
                check(sonnar && sonnar->character.distortion.back() > 0.01f && sonnar->character.veilingGlare > 0.03 &&
                      sonnar->character.hasCast(), "the uncoated Sonnar shows pincushion, glare and a cast");
                {
                    // The Varisoft's soft-focus ring: at its sharp position the
                    // in-focus spot on axis (field 0, defocus 0) is far smaller.
                    auto sharpRing = psf::slice("builtin:1978-minolta-varisoft-85", 2.8, 2, 0);
                    auto softRing = psf::slice("builtin:1978-minolta-varisoft-85", 2.8, 2, 1);
                    auto spot = [](const std::shared_ptr<const PsfSlice> &s) {
                        const int nf = int(s->data[0].x), nd = int(s->data[0].y);
                        const int bounds = 1 + nf + nd;
                        int focus = 0;
                        for (int d = 0; d < nd; ++d) if (s->data[1 + nf + d].x == 0) focus = d;
                        return s->data[bounds + focus].x;
                    };
                    check(sharpRing && softRing && spot(sharpRing) < 0.5f * spot(softRing),
                          "the Varisoft's soft-focus ring widens the in-focus spot");
                }
                auto otus = psf::slice("builtin:2013-zeiss-otus-55", 1.4, 1);
                check(otus && otus->character.distortion.empty() && otus->character.veilingGlare > 0,
                      "a lens without a prescription has glare but no warp data");
                {
                    // Diffraction: a round iris gives the Airy pattern (84% of the light
                    // within 1.22 lambda N), an 8-blade iris 8 spikes; all light is kept.
                    const auto airy = diffraction::kernel(0, 1, 0, 0, 0);
                    double within = airy.centre, all = airy.centre;
                    for (const auto &ring : airy.rings) { all += ring.energy; if (ring.radius < 1.25) within += ring.energy; }
                    check(airy.directions == 0 && std::abs(all - 1) < 1e-3 && within > 0.78 && within < 0.9,
                          "a round iris diffracts into the Airy pattern");
                    const auto eight = diffraction::kernel(8, 0, 0, 0, 0), nine = diffraction::kernel(9, 0, 0, 0, 0);
                    check(eight.directions == 8 && nine.directions == 18 && eight.spikeEnergy > 0.03,
                          "a bladed iris diffracts into spikes, twice as many for an odd count");
                    auto varisoft = psf::slice("builtin:1978-minolta-varisoft-85", 8, 2);
                    check(varisoft && varisoft->character.hasPupil && varisoft->character.blades == 8,
                          "the Varisoft's 8-blade iris is in its profile");
                }
                LensSimulation l;
                l.enabled = true;
                l.profileId = "builtin:1956-nikkor-n-50";
                l.distortionGain = 200;
                l.lensAmount = 50;
                check(std::abs(l.characterGain(&LensSimulation::distortionGain) - 1) < 1e-9,
                      "a characteristic's gain is scaled by Amount");
            }
            for (const auto &entry : profiles) {
                if (!entry.id.startsWith("builtin:")) continue;
                check(!psf::isLegacy(entry.id), "legacy lens is absent from the starter menu");
                check(!entry.description.isEmpty(), "every built-in lens names its release and what it is known for");
                auto sliced = psf::slice(entry.id, 3.25, 2.1);
                check(sliced && sliced->taps >= 64 && sliced->supportPerDiagonal > 0, "interpolated pupil atlas");
                if (sliced) {
                    const auto h=sliced->data[0];
                    // the rays end where each cell's spread follows them
                    const int cells=int(h.x)*int(h.y)*std::max(int(sliced->data[1].y),1);
                    const int raysEnd=int(h.z)+cells*3*sliced->taps;
                    check(int(sliced->data.size())==raysEnd+cells,"each atlas cell has its spread after the rays");
                    for (int k=int(h.z);k<raysEnd;k+=sliced->taps) {
                        float mass=0;
                        for (int i=0;i<sliced->taps;++i) mass+=sliced->data[k+i].z;
                        check(mass>0.25f && mass<1.002f,"sliced RGB pupil throughput");
                    }
                }
            }
            {
                // Vignetting: the lens's predicted relative illumination at the focus plane.
                auto apo = psf::slice("builtin:06-modern-apo", 1.4, 1.5);
                const double cos4 = 4 * std::log2(std::cos(14.279161127 * 0.0174532925199433));
                check(apo && std::abs(apo->cornerEV - cos4) < 0.01, "an unclipped pupil vignettes by the cos^4 law");
                auto open = psf::slice("builtin:04-ultra-fast", 1, 1.5), stopped = psf::slice("builtin:04-ultra-fast", 4, 1.5);
                check(open && stopped && open->cornerEV < stopped->cornerEV - 0.5 && stopped->cornerEV < 0,
                      "pupil clipping deepens vignetting wide open");
                if (open) {
                    const auto h = open->data[0];
                    const int corner = 1 + int(h.x) + int(h.y) + (int(h.x) - 1) * int(h.y);
                    check(open->data[corner].z < 0.6f && open->data[1 + int(h.x) + int(h.y)].z == 1.0f,
                          "the clipping part is stored for Pupil shading to leave out");
                }
                for (const auto &entry : psf::catalog())
                    if (entry.id.startsWith("builtin:"))
                        check(entry.defaultPupilShading == 0, "Vignetting, not Pupil shading, carries built-in edge falloff");
                auto stf = psf::slice("builtin:01-apodized-stf", 2.8, 1.5);
                check(stf && stf->cornerEV > -0.15, "a uniform transmission loss is not vignetting");
                QFile source(":/legacy-lens-profiles/06-modern-apo.flxpsf");
                check(source.open(QIODevice::ReadOnly), "profile for relative illumination");
                QJsonObject o = QJsonDocument::fromJson(source.readAll()).object();
                const QJsonArray curve{1.0, 0.8, 0.5};
                const QJsonArray apertures{curve, curve, curve};
                o.insert("relativeIllumination", QJsonArray{apertures, apertures});
                QFile supplied(opticsDir.filePath("illumination.flxpsf"));
                if (supplied.open(QIODevice::WriteOnly)) { supplied.write(QJsonDocument(o).toJson()); supplied.close(); }
                auto measured = psf::slice(psf::importFile(supplied.fileName()), 2, 2);
                check(measured && std::abs(measured->cornerEV + 1) < 1e-6, "a supplied relative illumination replaces the model");
                o.insert("relativeIllumination", QJsonArray{apertures});
                if (supplied.open(QIODevice::WriteOnly)) { supplied.write(QJsonDocument(o).toJson()); supplied.close(); }
                bool refused = false;
                try { psf::importFile(supplied.fileName()); } catch (const std::runtime_error &) { refused = true; }
                check(refused, "relative illumination must match the focus and aperture axes");
                QFile::remove(supplied.fileName());
            }
            Recipe legacy = recipeFromJson({});
            check(!legacy.lens.active(), "legacy recipes bypass lens simulation");
            for (int i = 0; i < 8; ++i) {
                applyLensPreset(legacy.lens, i);
                legacy.lens.falloff = 127.35; // preview drags can store sub-slider precision
                check(recipeFromJson(recipeToJson(legacy)).lens == legacy.lens, "editable lens preset round trip");
            }
            const auto limited = recipeFromJson(QJsonObject{{"lensSimulation", QJsonObject{
                {"blades", 89}, {"squeeze", 0}, {"size", -1}, {"boost", 100}}}}).lens;
            check(limited.blades == 16 && limited.squeeze == 0.25 && limited.size == 0.5 && limited.boost == 4,
                  "lens sidecars stay inside supported optical ranges");
            check(limited.advancedHighlights && limited.boostEV() == 4,
                  "edits from before the Highlight boost slider keep their EV boost");
            const auto disabledOld = recipeFromJson(QJsonObject{{"lensSimulation", QJsonObject{{"enabled", false}}}}).lens;
            check(disabledOld.advancedHighlights && disabledOld.boostEV() == 0,
                  "older lens sidecars without a boost stay unboosted");
            LensSimulation simple;
            check(!simple.advancedHighlights && simple.highlightBoost == 0 && simple.boostEV() == 0,
                  "new lens edits start without a highlight boost");
            simple.highlightBoost = 100;
            check(simple.boostEV() == 1 && simple.thresholdEV() == -0.5 && simple.kneeEV() == 1 &&
                      simple.boostSaturation() == 100,
                  "a simple boost of 100 % lifts by 1 EV without a reading of the frame");
            simple.enabled = true;
            simple.highlightBoost = 150;
            simple.boost = 3; // hidden advanced value must not render in simple mode
            Recipe simpleRecipe;
            simpleRecipe.lens = simple;
            const auto reopened = recipeFromJson(recipeToJson(simpleRecipe)).lens;
            check(reopened == simple && !reopened.advancedHighlights && reopened.boostEV() == 1.5,
                  "simple highlight boost round trips through sidecars");
            const auto strongest = recipeFromJson(QJsonObject{{"lensSimulation", QJsonObject{{"highlightBoost", 1000}}}}).lens;
            check(strongest.highlightBoost == 400 && strongest.boostEV() == 4,
                  "the simple highlight boost reaches the same 4 EV as the advanced one");
            {
                // A frame with 1 % small lights at linear white over mid grey.
                std::vector<float> frame(4 * 10000, 0.18f);
                for (int i = 0; i < 100; ++i)
                    frame[4 * i] = frame[4 * i + 1] = frame[4 * i + 2] = 1.0f;
                const auto light = measureLensSceneLight(frame.data(), 10000, 4);
                check(light && std::abs(light->highlightEV) < 1e-4 && std::abs(light->medianEV - std::log2(0.18)) < 1e-4,
                      "the simple highlight boost reads the brightest 0.1 % and the median of the frame");
                LensSimulation adaptive;
                adaptive.highlightBoost = 100;
                adaptive.scene = light;
                check(std::abs(adaptive.thresholdEV() - (std::log2(0.18) + 2.5)) < 1e-4 &&
                      std::abs(adaptive.boostEV() - (3 + std::log2(0.18))) < 1e-4,
                      "100 % lifts the highlights to three stops above the median");
                adaptive.scene = LensSceneLight{3, -3}; // lamps far above the median
                check(adaptive.thresholdEV() == 2, "bright lamps set the threshold one stop below themselves");
                adaptive.highlightThreshold = 25;
                check(adaptive.thresholdEV() == 1, "Threshold 25% starts the boost two stops below the lamps");
                adaptive.highlightThreshold = 50;
                adaptive.scene = LensSceneLight{-2.5, -3}; // flat frame: nothing stands out
                check(adaptive.thresholdEV() - adaptive.kneeEV() / 2 >= -3 + 2 &&
                      adaptive.thresholdEV() - adaptive.kneeEV() / 2 > -2.5,
                      "a flat frame's brightest areas stay below the selection");
                adaptive.scene = light;
                adaptive.highlightBoost = 50;
                check(std::abs(adaptive.boostEV() - (3 + std::log2(0.18)) / 2) < 1e-4, "the percentage scales that lift");
                adaptive.scene = LensSceneLight{3, -3}; // already very contrasty
                adaptive.highlightBoost = 100;
                check(adaptive.boostEV() == 0.25, "contrasty frames still get a gentle lift");
                adaptive.scene = LensSceneLight{-1, -2}; // flat frame, highlights barely above the median
                adaptive.highlightBoost = 400;
                check(adaptive.boostEV() == 4, "the simple lift stays within the 4 EV limit");
                adaptive.advancedHighlights = true;
                adaptive.boost = 0.5;
                check(adaptive.boostEV() == 0.5 && adaptive.thresholdEV() == adaptive.threshold,
                      "advanced highlight controls ignore the frame's reading");
                adaptive.advancedHighlights = false;
                adaptive.highlightBoost = 100;
                adaptive.scene = light;
                adaptive.printContrastRatio = 2;
                const double fixedLift = adaptive.boostEV();
                check(std::abs(fixedLift - (3 + std::log2(0.18))) < 1e-4, "by default the boost ignores the print");
                adaptive.highlightFollowsPrint = true;
                adaptive.scene = LensSceneLight{-1, -3};
                check(std::abs(adaptive.boostEV() - 0) < 1e-9,
                      "a print twice as contrasty takes a stop off the boost");
                adaptive.printContrastRatio = 0.5;
                check(std::abs(adaptive.boostEV() - 2) < 1e-9, "a print half as contrasty adds a stop");
                adaptive.printContrastRatio = 0;
                check(std::abs(adaptive.boostEV() - 1) < 1e-9, "an unread print leaves the boost as it is");
                Recipe following;
                following.lens.highlightFollowsPrint = true;
                following.lens.printContrastRatio = 1.7;
                const auto followingBack = recipeFromJson(recipeToJson(following)).lens;
                check(followingBack.highlightFollowsPrint && followingBack.printContrastRatio == 0,
                      "following the print is saved; the print's reading is not");
                Recipe measured;
                measured.lens.scene = light;
                check(!recipeToJson(measured).contains("lensSimulation"), "the frame's reading is never saved");
                const std::vector<float> black(4 * 100, 0.0f);
                check(!measureLensSceneLight(black.data(), 100, 4), "a black frame falls back to the fixed boost");
            }
            LensSimulation kept = simple;
            applyLensPreset(kept, 3);
            check(kept.highlightBoost == 150 && !kept.advancedHighlights && kept.boostEV() == 1.5,
                  "lens presets keep the chosen highlight boost");
            {
                const auto older = recipeFromJson(QJsonObject{{"lensSimulation", QJsonObject{
                    {"enabled", true}, {"profileId", "builtin:06-modern-apo"}, {"amount", 30}}}}).lens;
                check(older.advancedBlur && older.format == "native" && older.strength() == 30,
                      "edits from before the lens format keep their blur strength and the profile's own format");
                LensSimulation physical;
                physical.enabled = true;
                physical.profileId = "builtin:06-modern-apo";
                physical.amount = 0;
                check(physical.physical() && physical.active() && physical.strength() == 100 &&
                      std::abs(physical.pixels(6000, 4000) - 6000 * LensSimulation::simpleRadiusCap / 100) < 1e-9,
                      "a profile without advanced blur controls applies its physical blur");
                physical.format = "6x9";
                Recipe formatted;
                formatted.lens = physical;
                check(recipeFromJson(recipeToJson(formatted)).lens == physical, "the lens format round trips");
                check(std::abs(fittedDiagonal(36, 24, 6000, 4000) - std::hypot(36.0, 24.0)) < 1e-9 &&
                      std::abs(fittedDiagonal(84, 56, 4000, 6000) - std::hypot(84.0, 56.0)) < 1e-9 &&
                      std::abs(fittedDiagonal(56, 56, 6000, 4000) - std::hypot(56.0, 56.0 * 2 / 3)) < 1e-9,
                      "a picture's diagonal on a format, as large as it fits");
                check(lensFormat("8x10") && !lensFormat("9x12"), "lens formats are looked up by key");
                LensSimulation scaled;
                scaled.format = "native";
                scaled.apertureF = 8;
                check(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) == 1, "the profile's own format and focal length keep the blur");
                scaled.photoFocal35 = 50;
                const double focalRatio = 50 / (135 * std::hypot(36.0, 24.0) / 43.27);
                check(std::abs(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) - focalRatio * focalRatio) < 1e-9,
                      "a wider photograph blurs less, with the square of the focal length");
                scaled.photoFocal35 = 0;
                scaled.apertureF = 32;
                check(std::abs(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) - 0.25) < 1e-9,
                      "beyond the profile's sampled f-numbers the blur shrinks as 1/N");
                scaled.apertureF = 8;
                scaled.focusMetres = 16;
                check(std::abs(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) - 0.25) < 1e-9,
                      "beyond the profile's traced focus distances the blur shrinks with the distance");
                scaled.focusMetres = 3;
                check(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) == 1,
                      "within the traced focus distances the profile's own blur stands");
                scaled.sceneFocusMetres = 40;
                check(scaled.focusDistance() == 40 &&
                      std::abs(lensBlurScale(scaled, 43.27, 135, 8, 1.5, 4, 36, 24, 6000, 4000) - 0.1) < 1e-9,
                      "a depth map's own focus distance stands in for Profile focus distance");
                scaled.sceneFocusMetres = 0;
                check(std::abs(lensDefaultFocus(1.5, 43.27, 75, 450) - 9) < 1e-9 && lensDefaultFocus(1.5, 43.27, 75, 35) == 1.5 &&
                      lensDefaultFocus(1.5, 43.27, 75, 0) == 1.5,
                      "a profile starts focused where its subject fills a longer photograph's frame as its own");
                check(lensApertureLimit(2, 8, std::hypot(245.0, 195.0)) == 64 && lensApertureLimit(2, 8, std::hypot(84.0, 56.0)) == 32 &&
                      lensApertureLimit(2, 8, std::hypot(36.0, 24.0)) == 22 && lensApertureLimit(8, 8, 300) == 8,
                      "lenses stop down as far as usual for their format; a fixed aperture stays fixed");
                check(nearestApertureStop(54.44, 2, 64) == 57 && nearestApertureStop(3.3, 2.8, 22) == 3.2 &&
                      nearestApertureStop(5.6, 5.5, 22) == 5.6 && nearestApertureStop(5.52, 5.5, 22) == 5.5 &&
                      nearestApertureStop(100, 2, 64) == 64, "Profile aperture moves in third stops from the lens's widest");
            }
        }
        nameChecks();
        compressionChecks();
        undoChecks();
        presetCropChecks();
        libraryChecks();
        duplicateChecks();
        resamplerChecks();
        exportRecoveryChecks();
        decoderDetailChecks();
    } catch (const std::exception &e) {
        std::fprintf(stderr, "flxport-checks: %s\n", e.what());
        return 1;
    }
    if (failures == 0)
        std::printf("\nall checks pass\n");
    else
        std::printf("\n%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
