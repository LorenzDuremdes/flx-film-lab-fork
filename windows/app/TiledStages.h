#pragma once

#include "Setup.h"

#include <rhi/qrhi.h>

#include <functional>

// Full-frame, linear RGBA intermediates live in host memory between GPU stages.
// The optical pass uses uncropped sensor coordinates. Finishing uses print coordinates.
// The frame's light through the lens (bokeh, diffraction, character), in a new frame.
// `progress`, where given, hears the share done, 0 to 1, after each tile.
using StageProgress = std::function<void(double)>;
Dump renderTiledLens(QRhi *rhi, const Dump &frame, const RenderSetup &setup, qint64 budget, int tileEdge,
                     const StageProgress &progress = {});
void finishTiledPrint(QRhi *rhi, std::vector<float> &print, QSize size, const RenderSetup &setup, qint64 budget,
                      int tileEdge, const StageProgress &progress = {});
