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

// The depth model's download (DepthSwitch.h says where it goes): 1.3 GB, so
// it is not in the installer and is fetched when the user asks for it, from
// its authors' repository at a fixed revision, and checked against its hash
// before it is put in place. A download broken off is taken up again where
// it stopped.
class DepthModelDownload : public QObject
{
    Q_OBJECT
public:
    // `to`: the model's file; the download is kept beside it as <to>.part until it is whole.
    DepthModelDownload(QUrl from, QByteArray sha256Hex, QString to, QObject *parent = nullptr);
    // the model the app uses (depthModelFile)
    static DepthModelDownload &model();

    bool active() const { return m_reply != nullptr; }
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

    QUrl m_from;
    QByteArray m_sha256;
    QString m_to;
    QNetworkAccessManager m_network;
    QNetworkReply *m_reply = nullptr;
    std::unique_ptr<QFile> m_part;
    qint64 m_have = 0, m_total = 0, m_told = 0;
    bool m_resumed = false;
    QString m_error;
};
