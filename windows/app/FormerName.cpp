#include "FormerName.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QVariant>

namespace formername {

namespace {

const QString kFormer = QStringLiteral("FLX Film Lab DNG");

// The former name's folder beside the one `location` gives the app now.
QString formerFolder(const QString &now)
{
    return QFileInfo(now).dir().filePath(kFormer);
}

// Moves the former folder to the new name, unless the new one is in use
// already. A folder that Windows will not move (a file in it is open) stays,
// and the app starts without it.
void adoptFolder(QStandardPaths::StandardLocation location, QStringList &moved)
{
    const QString now = QStandardPaths::writableLocation(location);
    if (now.isEmpty() || QFileInfo::exists(now))
        return;
    const QString former = formerFolder(now);
    if (QFileInfo(former).isDir() && QDir().rename(former, now))
        moved << QDir::toNativeSeparators(former) << QDir::toNativeSeparators(now);
}

} // namespace

void adopt()
{
#if defined(Q_OS_WIN)
    const QString name = QCoreApplication::applicationName();
    if (name == kFormer)
        return;

    // former path, new path, in pairs: the settings name folders by path
    QStringList moved;
    adoptFolder(QStandardPaths::AppDataLocation, moved);
    adoptFolder(QStandardPaths::AppLocalDataLocation, moved);

    QSettings now(QSettings::NativeFormat, QSettings::UserScope, name, name);
    if (!now.allKeys().isEmpty())
        return;
    const QSettings former(QSettings::NativeFormat, QSettings::UserScope, kFormer, kFormer);
    for (const QString &key : former.allKeys()) {
        QVariant value = former.value(key);
        if (value.typeId() == QMetaType::QString) {
            QString text = value.toString();
            for (qsizetype i = 0; i + 1 < moved.size(); i += 2) {
                text.replace(moved[i], moved[i + 1], Qt::CaseInsensitive);
                text.replace(QDir::fromNativeSeparators(moved[i]), QDir::fromNativeSeparators(moved[i + 1]),
                             Qt::CaseInsensitive);
            }
            value = text;
        }
        now.setValue(key, value);
    }
    now.sync();
#endif
}

} // namespace formername
