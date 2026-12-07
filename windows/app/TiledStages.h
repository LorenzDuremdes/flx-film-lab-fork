#pragma once

#include "Setup.h"

#include <rhi/qrhi.h>

#include <functional>
#include <memory>

// Full-frame, linear RGBA intermediates live in host memory between GPU stages.
// The optical pass uses uncropped sensor coordinates. Finishing uses print coordinates.
// The frame's light through the lens (bokeh, diffraction, character), in a new frame.
// `progress`, where given, hears the share done, 0 to 1, after each tile.
using StageProgress = std::function<void(double)>;
Dump renderTiledLens(QRhi *rhi, const Dump &frame, const RenderSetup &setup, qint64 budget, int tileEdge,
                     const StageProgress &progress = {});
// The same frame made a tile at a time, for work that must give way to other
// work on the GPU between tiles (the loupe's, in the background). `frame`
// must outlive the job and stay as it is.
class TiledLensJob
{
public:
    TiledLensJob(QRhi *rhi, const Dump &frame, const RenderSetup &setup, qint64 budget, int tileEdge);
    ~TiledLensJob();
    // The next tile; true once the frame is whole. Throws as renderTiledLens.
    bool advance();
    bool done() const;
    double fraction() const;    // the share done, 0 to 1
    Dump take();                // the frame, once done

private:
    struct State;
    std::unique_ptr<State> d;
};

void finishTiledPrint(QRhi *rhi, std::vector<float> &print, QSize size, const RenderSetup &setup, qint64 budget,
                      int tileEdge, const StageProgress &progress = {});
