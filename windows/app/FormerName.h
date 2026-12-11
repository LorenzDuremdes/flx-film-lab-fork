#pragma once

// The app was "FLX Film Lab DNG" up to 2.3.0.1 and keeps its settings and
// data under its name: the registry key, %APPDATA% (library, presets, models,
// depth maps) and %LOCALAPPDATA% (traced lenses, cached prints). The first
// start under the new name takes over what the former name left there.
namespace formername {

// Call once, after QCoreApplication has its name and before the settings or
// any data folder are used. Does nothing once the new name has data of its own.
void adopt();

} // namespace formername
