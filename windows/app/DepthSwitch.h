#pragma once
#include "Duplicates.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>

#include <atomic>
#include <memory>

struct DepthMap;

// Where a picture's depth map is, for the lens's Sharp area from the focus
// shape and the depth map. The app makes a map with flx-depth (tools/depth)
// and the depth model, once per picture, and keeps it in its data folder
// (Document::makeDepthMap). A picture with a map has its lens blur follow
// the map, and the Lens panel shows the depth's own sliders.

// The depth map's blur is an experiment, off unless Settings, General,
// Experimental turns it on (depthBlurExperiment in AppSettings, read at
// launch and on each change) or the test switch FLX_DEPTH_DIR below is set.
// Off, no picture has a map: the Lens panel offers no depth map and no model
// download, no map is made, and a picture saved with Sharp area from the
// focus shape and the depth map renders with the focus shape alone; its
// setting is kept for when the experiment is on again. Read from any thread.
inline std::atomic<bool> &depthBlurSwitch()
{
    static std::atomic<bool> on{false};
    return on;
}
inline bool depthBlurOn()
{
    static const bool testSwitch = !qEnvironmentVariable("FLX_DEPTH_DIR").isEmpty();
    return testSwitch || depthBlurSwitch().load(std::memory_order_relaxed);
}

// The folder the app keeps the maps it made in.
inline QString depthMapFolder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("Depth maps"));
}

// The map the app makes for this picture: named after the picture, with its
// folder in a hash, so that two pictures of one name in different folders
// each keep their own.
inline QString madeDepthMapFile(const QString &picture)
{
    // a duplicate (".NEF#2") shares its file's map
    const QFileInfo file(duplicates::file(picture));
    const QByteArray folder = QCryptographicHash::hash(QDir::cleanPath(file.absolutePath()).toLower().toUtf8(),
                                                       QCryptographicHash::Sha1).toHex().left(10);
    return QDir(depthMapFolder()).filePath(file.completeBaseName() + QLatin1Char('.') + file.suffix().toLower()
                                           + QLatin1Char('.') + QString::fromLatin1(folder) + QStringLiteral(".png"));
}

// The map's file for this picture, or none. A switch for judging maps made
// elsewhere comes first: the environment variable FLX_DEPTH_DIR names a
// folder with a map per picture, the picture's name with .png, .tif or
// .tiff in place of its suffix (RenderEngine's readDepthMap gives the form).
inline QString depthMapFile(const QString &picture)
{
    if (picture.isEmpty() || !depthBlurOn())
        return {};
    static const QString directory = qEnvironmentVariable("FLX_DEPTH_DIR");
    if (!directory.isEmpty()) {
        const QString base = QFileInfo(duplicates::file(picture)).completeBaseName();
        for (const char *suffix : {".png", ".tif", ".tiff"}) {
            const QFileInfo file(QDir(directory).filePath(base + QLatin1String(suffix)));
            if (file.isFile())
                return file.absoluteFilePath();
        }
    }
    const QFileInfo made(madeDepthMapFile(picture));
    return made.isFile() ? made.absoluteFilePath() : QString();
}

// The program that runs the depth model, beside the app.
inline QString depthRunnerFile()
{
#ifdef Q_OS_WIN
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("flx-depth.exe"));
#else
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("flx-depth"));
#endif
}

// The depth model, MoGe-2 (ViT-L, with normals) as its authors exported it
// to ONNX: 1.3 GB, not part of the installer's own files. Where the
// environment variable FLX_DEPTH_MODEL says, else beside the app, where the
// installer puts it when asked to download it (tools/pc/installer.iss), else
// in the app's data folder, where the Lens panel's download puts it.
inline QString depthModelFile()
{
    static const QString elsewhere = qEnvironmentVariable("FLX_DEPTH_MODEL");
    if (!elsewhere.isEmpty())
        return elsewhere;
    const QString name = QStringLiteral("moge-2-vitl-normal.onnx");
    const QString installed = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("models/") + name);
    if (QFileInfo(installed).isFile())
        return installed;
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("Models/") + name);
}

// Whether the app can make a map itself: the experiment is on, and the
// runner and the model are there.
inline bool depthMapsCanBeMade()
{
    return depthBlurOn() && QFileInfo(depthRunnerFile()).isFile() && QFileInfo(depthModelFile()).isFile();
}

// That map, read once and again when its file is written again
// (RenderEngine.cpp); none where the picture has no map or it cannot be read.
// The renderer and the viewer's focus map share it, from their own threads.
std::shared_ptr<const DepthMap> depthMapOf(const QString &picture);
