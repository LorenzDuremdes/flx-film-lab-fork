#pragma once

#include "Setup.h"

#include <rhi/qrhi.h>

// Full-frame, linear RGBA intermediates live in host memory between GPU stages.
// The optical pass uses uncropped sensor coordinates. Finishing uses print coordinates.
void renderTiledLens(QRhi *rhi, Dump &frame, const RenderSetup &setup, qint64 budget, int tileEdge);
void finishTiledPrint(QRhi *rhi, std::vector<float> &print, QSize size, const RenderSetup &setup, qint64 budget, int tileEdge);
