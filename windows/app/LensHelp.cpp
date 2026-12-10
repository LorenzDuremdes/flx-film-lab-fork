#include "LensHelp.h"

#include "Tooltips.h"

#include <QHash>

QString lensBrief(const char *key)
{
    static const QHash<QString, QString> briefs = {
        {"lensAmount", "All characteristics of the lens below at once. 100% is the real lens, 0% turns them off, "
                       "200% doubles them."},
        {"bokehGain", "Size of the out-of-focus blur. 100% is the real lens; lower blurs less, higher more."},
        {"offAxisGain", "How much the blur changes toward the corners (coma, cat-eye, swirl). 100% is the real "
                        "lens; 0% gives the whole frame the centre's blur."},
        {"focusGain", "Softness of the sharp area from the lens's aberrations. 100% is the real lens; lower keeps "
                      "more of the photograph's detail, 0% all of it."},
        {"diffractionGain", "Softening of the whole picture by diffraction at the iris. 100% is the physical size, "
                            "0% turns it off; higher softens more."},
        {"starGain", "Brightness and length of the diffraction stars around lamps. 100% gives each lamp its "
                     "estimated real light; 0% turns them off."},
        {"starThreshold", "Which highlights count as lamps for the stars. Lower includes dimmer ones, such as lit "
                          "windows; higher only the brightest."},
        {"distortionGain", "Bends straight lines as the lens does. 100% is the real lens, 0% keeps lines straight, "
                           "higher bends more."},
        {"chromaticGain", "Colour fringes toward the corners. 100% is the real lens, 0% turns them off, higher "
                          "widens them."},
        {"glareGain", "Veiling glare inside the lens: lifts the shadows and lowers contrast. 100% is the estimate "
                      "for this lens, 0% turns it off."},
        {"castGain", "Colour tint of the lens's glass. 100% is the estimate for this lens, 0% neutral, higher "
                     "tints more."},
        {"vignetting", "Darkening toward the corners at this aperture. 100% is the profile's, 0% turns it off, "
                       "200% doubles it in stops."},
        {"softFocus", "The lens's soft-focus ring: a glow around a sharp core. Higher is softer; stopping down "
                      "shrinks the glow."},
        {"apertureF", "The lens's f-number. Lower opens the lens: more blur, darker corners. Higher stops it "
                      "down: less blur."},
        {"focusMetres", "The distance the lens is focused at. Closer gives more blur at the same aperture, "
                        "farther less."},
        {"pupilShading", "Darkens where the lens blocks incoming light. Higher darkens more; 0% turns it off."},
        {"amount", "Scales the out-of-focus blur. Higher blurs more, 0% not at all. Most of the track is for "
                   "small values."},
        {"highlightBoost", "Adds back light the sensor clipped, so blurred lamps and reflections glow brighter. "
                           "Higher assumes brighter lights; 0% turns it off."},
        {"highlightThreshold", "Which highlights are boosted. Lower includes dimmer ones, such as lit windows; "
                               "higher only the brightest lights."},
        {"boost", "Brightens highlights before the lens spreads them. Each EV doubles their light; 0 EV turns it "
                  "off."},
        {"size", "Size of the sharp area, as a share of the short edge. Higher enlarges it. Drag its outline on "
                 "the picture."},
        {"falloff", "Distance from the sharp area to full blur, as a share of Focus radius. Higher gives a gentler "
                    "transition, lower an abrupt one."},
        {"signedDefocus", "Where the blur lies: negative behind the subject, positive in front. Farther from zero "
                          "blurs more."},
        {"angle", "Turns the focus shape around its centre. On the picture, drag an inner dot along the outline."},
        {"falloffAspect", "Width of the unlocked fall-off relative to its height. Above 1 wider, below 1 taller."},
        {"threshold", "Brightness where the boost begins, in stops from linear white. Higher boosts only the "
                      "brightest lights."},
        {"saturation", "Colour of the light the boost adds. 100% keeps its colour, lower turns it toward white, "
                       "higher saturates it."},
        {"aberration", "Light within blurred highlights: positive brightens the rim, negative the centre. With "
                       "Out-of-focus blur off, a soft halo around the sharp picture."},
        {"diffusion", "A glow of spread light around blurred detail, or with Out-of-focus blur off around the "
                      "sharp picture. Higher glows more; 0% turns it off."},
        {"customVignetting", "Darkening toward the corners: one stop at 100%, two at 200%; 0% turns it off."},
        {"soft", "Softens the rim of out-of-focus highlights. Higher fades it gradually, lower keeps it crisp."},
    };
    return briefs.value(QString::fromUtf8(key));
}

QString lensTooltip(const char *key, const QString &full, const QString &status)
{
    QString brief = lensBrief(key);
    if (brief.isEmpty()) brief = tips::split(full).brief;
    if (!status.isEmpty()) brief += QLatin1Char(' ') + status;
    return tips::text(brief, status.isEmpty() ? full : full + QLatin1Char(' ') + status);
}
