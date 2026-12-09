#pragma once

#include <QString>

// The short tooltips of the Lens panel's sliders, by their key in
// lensControls (LensSimulation.h): what the slider does and what higher and
// lower values do, in a line or two. Their full texts, shown with Alt
// (Tooltips.h), are lensControls' own help. A key without a short text here
// starts with the first sentence of its full text.
QString lensBrief(const char *key);

// A Lens slider's tooltip: its short text, with a note on why it has no
// effect where there is one (`status`), and its full text.
QString lensTooltip(const char *key, const QString &full, const QString &status = {});
