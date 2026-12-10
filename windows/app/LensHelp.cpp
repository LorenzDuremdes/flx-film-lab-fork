#include "LensHelp.h"

#include "Tooltips.h"

#include <QHash>

QString lensBrief(const char *key)
{
    static const QHash<QString, QString> briefs = {
        {"lensAmount", "Scales all characteristics of the lens below at once. 100% is the real lens, 0% turns them off "
            "and 200% doubles them."},
        {"bokehGain", "Scales the size of the out-of-focus blur. 100% is the real lens, lower values blur less and "
            "higher values blur more."},
        {"offAxisGain", "Scales how much the blur changes toward the corners (coma, cat-eye, swirl). 100% is the real "
            "lens, and 0% gives the whole frame the centre's blur."},
        {"focusGain", "Scales the softness the lens's aberrations give the sharp area. 100% is the real lens, lower "
            "values keep more of the photograph's detail and 0% keeps all of it."},
        {"diffractionGain", "Softens the whole picture by diffraction at the iris. 100% is the physical size, 0% turns "
            "it off and higher values soften more."},
        {"starGain", "Sets the brightness and length of the diffraction stars around lamps. 100% gives each lamp its "
            "estimated real light, and 0% turns the stars off."},
        {"starThreshold", "Sets which highlights count as lamps for the stars. Lower values include dimmer ones, such "
            "as lit windows, and higher values keep only the brightest."},
        {"distortionGain", "Bends straight lines as the lens does. 100% is the real lens, 0% keeps lines straight and "
            "higher values bend them more."},
        {"chromaticGain", "Adds the lens's colour fringes toward the corners. 100% is the real lens, 0% turns them off "
            "and higher values widen them."},
        {"glareGain", "Adds veiling glare inside the lens, which lifts the shadows and lowers contrast. 100% is the "
            "estimate for this lens, and 0% turns it off."},
        {"castGain", "Tints the light as the lens's glass does. 100% is the estimate for this lens, 0% is neutral and "
            "higher values tint more."},
        {"vignetting", "Darkens the frame toward the corners at this aperture. 100% is the profile's amount, 0% turns "
            "it off and 200% doubles it in stops."},
        {"softFocus", "Turns the lens's soft-focus ring, which adds a glow around a sharp core. Higher values are "
            "softer, and stopping down shrinks the glow."},
        {"apertureF", "Sets the lens's f-number. Lower numbers open the lens, which gives more blur and darker "
            "corners. Higher numbers stop it down, which gives less blur."},
        {"focusMetres", "Sets the distance the lens is focused at. A closer distance gives more blur at the same "
            "aperture, and a farther one gives less."},
        {"pupilShading", "Darkens where the lens blocks incoming light. Higher values darken more, and 0% turns it off."},
        {"amount", "Scales the out-of-focus blur. Higher values blur more, and 0% does not blur at all. Most of the track is for "
                   "small values."},
        {"highlightBoost", "Adds back light the sensor clipped, so blurred lamps and reflections glow brighter. "
                           "Higher values assume brighter lights, and 0% turns it off."},
        {"highlightThreshold", "Sets which highlights are boosted. Lower values include dimmer ones, such as lit "
            "windows, and higher values keep only the brightest lights."},
        {"boost", "Brightens highlights before the lens spreads them. Each EV doubles their light, and 0 EV turns it "
            "off."},
        {"size", "Sets the size of the sharp area, as a share of the short edge. Higher values enlarge it. Drag its outline on "
                 "the picture."},
        {"falloff", "Sets the distance from the sharp area to full blur, as a share of Focus radius. Higher values "
            "give a gentler transition and lower values an abrupt one."},
        {"signedDefocus", "Sets where the blur lies. Negative values place it behind the subject and positive values "
            "in front. Values farther from zero blur more."},
        {"angle", "Turns the focus shape around its centre. On the picture, drag an inner dot along the outline."},
        {"falloffAspect", "Sets the width of the unlocked fall-off relative to its height. Above 1 it is wider, and "
            "below 1 it is taller."},
        {"threshold", "Sets the brightness where the boost begins, in stops from linear white. Higher values boost "
            "only the brightest lights."},
        {"saturation", "Sets the colour of the light the boost adds. 100% keeps its colour, lower values turn it "
            "toward white and higher values saturate it."},
        {"aberration", "Shifts light within blurred highlights. Positive values brighten the rim and negative values "
            "the centre. With Out-of-focus blur off, it adds a soft halo around the sharp picture."},
        {"diffusion", "Adds a glow of spread light around blurred detail, or around the sharp picture with "
            "Out-of-focus blur off. Higher values glow more, and 0% turns it off."},
        {"customVignetting", "Darkens the frame toward the corners by one stop at 100% and two at 200%. 0% turns it off."},
        {"soft", "Softens the rim of out-of-focus highlights. Higher values fade it gradually and lower values keep it "
            "crisp."},
    };
    return briefs.value(QString::fromUtf8(key));
}

QString lensTooltip(const char *key, const QString &full, const QString &status)
{
    QString brief = lensBrief(key);
    if (brief.isEmpty()) brief = tips::split(full).brief;
    if (!status.isEmpty()) brief += QLatin1Char(' ') + status;
    // the status as a paragraph of its own: the full text may end in a list
    return tips::text(brief, status.isEmpty() ? full : full + QStringLiteral("\n\n") + status);
}
