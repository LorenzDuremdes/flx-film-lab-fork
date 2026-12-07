#pragma once

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <memory>

struct DepthMap;

// A switch for judging depth maps in the app's own lens stage, before the app
// makes them itself: the environment variable FLX_DEPTH_DIR names a folder
// with a map per picture, the picture's name with .png, .tif or .tiff in
// place of its suffix (RenderEngine's readDepthMap gives the form). A picture
// with a map there has its lens blur follow the map, and the Lens panel
// shows the depth's own sliders. The folder is read when the app starts.
// The map's file for this picture, or none.
inline QString depthMapFile(const QString &picture)
{
    static const QString directory = qEnvironmentVariable("FLX_DEPTH_DIR");
    if (directory.isEmpty() || picture.isEmpty())
        return {};
    const QString base = QFileInfo(picture).completeBaseName();
    for (const char *suffix : {".png", ".tif", ".tiff"}) {
        const QFileInfo file(QDir(directory).filePath(base + QLatin1String(suffix)));
        if (file.isFile())
            return file.absoluteFilePath();
    }
    return {};
}

// That map, read once and again when its file is written again
// (RenderEngine.cpp); none where the picture has no map or it cannot be read.
// The renderer and the viewer's focus map share it, from their own threads.
std::shared_ptr<const DepthMap> depthMapOf(const QString &picture);
