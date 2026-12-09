#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QUrl>

#include <memory>

class QNetworkReply;

class QProcess;

// A model's download: the depth model (DepthSwitch.h says where it goes,
// 1.3 GB) or the object model (SAM 2.1, 805 MB as a zip). Neither is in the
// installer itself: its optional step fetches the same file, or the app
// fetches it when the user asks for it, from a repository at a fixed
// revision, checked against its hash before it is put in place. A download
// broken off is taken up again where it stopped.
class ModelDownload : public QObject
{
    Q_OBJECT
public:
    // `to`: the model's file; the download is kept beside it as <to>.part
    // until it is whole. `what`: the model's name in messages ("the depth
    // model"). `unzipTo`: the download is a zip, unpacked into this folder
    // once it is whole and checked (the zip itself is then removed).
    ModelDownload(QUrl from, QByteArray sha256Hex, QString to, QString what, QString unzipTo = {},
                  QObject *parent = nullptr);
    // the depth model the app uses (depthModelFile)
    static ModelDownload &model();
    // the object model for brush masks' Find object (objectModelFolder in the app's data folder)
    static ModelDownload &objectModel();

    bool active() const { return m_reply != nullptr || m_unzip != nullptr; }
    // whole and being unpacked
    bool unpacking() const { return m_unzip != nullptr; }
    // the share fetched, 0 to 1; under 0 while the size is not known
    double fraction() const { return m_total > 0 ? double(m_have) / double(m_total) : -1; }
    qint64 totalBytes() const { return m_total; }
    // why the last one stopped; empty after a whole one, a cancelled one, or none
    QString error() const { return m_error; }

    void start();
    void cancel();

signals:
    // further along, stopped or done
    void changed();
    // the model is in place
    void finished();

private:
    void read();
    void done();
    void stop(const QString &error);
    void unpack();
    void unpacked();

    QUrl m_from;
    QByteArray m_sha256;
    QString m_to;
    QString m_what;
    QString m_unzipTo;
    QProcess *m_unzip = nullptr;
    QNetworkAccessManager m_network;
    QNetworkReply *m_reply = nullptr;
    std::unique_ptr<QFile> m_part;
    qint64 m_have = 0, m_total = 0, m_told = 0;
    bool m_resumed = false;
    QString m_error;
};
