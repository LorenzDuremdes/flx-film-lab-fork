#include "DepthModel.h"
#include "DepthSwitch.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>

DepthModelDownload::DepthModelDownload(QUrl from, QByteArray sha256Hex, QString to, QObject *parent)
    : QObject(parent), m_from(std::move(from)), m_sha256(std::move(sha256Hex)), m_to(std::move(to))
{
}

// MoGe-2 ViT-L with normals, the ONNX export its authors publish (Wang et
// al., Microsoft; MIT licence), at the revision the app's maps were tried with.
DepthModelDownload &DepthModelDownload::model()
{
    static DepthModelDownload download(
        QUrl(QStringLiteral("https://huggingface.co/Ruicheng/moge-2-vitl-normal-onnx/resolve/"
                            "1c02388b024dd34da413e1a934d7a941785f1460/model.onnx")),
        QByteArrayLiteral("afbc4ccc3450298f3afb35b90f015f4c4f552dea21dc6470d5f7b78b77e2d751"), depthModelFile());
    return download;
}

void DepthModelDownload::start()
{
    if (m_reply)
        return;
    m_error.clear();
    QDir().mkpath(QFileInfo(m_to).absolutePath());
    m_part = std::make_unique<QFile>(m_to + QStringLiteral(".part"));
    if (!m_part->open(QIODevice::ReadWrite)) {
        stop(QStringLiteral("the download cannot be written to %1: %2").arg(m_part->fileName(), m_part->errorString()));
        return;
    }
    // what an earlier try left is kept, and the rest asked for
    m_have = m_part->size();
    m_part->seek(m_have);
    m_total = 0;
    m_told = m_have;
    m_resumed = m_have > 0;
    QNetworkRequest request(m_from);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("FLX Film Lab"));
    if (m_resumed)
        request.setRawHeader("Range", "bytes=" + QByteArray::number(m_have) + "-");
    m_reply = m_network.get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, &DepthModelDownload::read);
    connect(m_reply, &QNetworkReply::finished, this, &DepthModelDownload::done);
    emit changed();
}

void DepthModelDownload::cancel()
{
    if (m_reply)
        stop({});
}

void DepthModelDownload::read()
{
    if (!m_reply || !m_part)
        return;
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 200 && status != 206)
        return;     // an error's page is not the model: done() tells
    if (m_total == 0) {
        // A server that does not take up a download where it stopped sends the whole file again.
        if (m_resumed && status == 200) {
            m_part->resize(0);
            m_part->seek(0);
            m_have = m_told = 0;
        }
        const qint64 coming = m_reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        m_total = coming > 0 ? m_have + coming : 0;
    }
    const QByteArray bytes = m_reply->readAll();
    if (m_part->write(bytes) != bytes.size()) {
        stop(QStringLiteral("the download cannot be written: %1").arg(m_part->errorString()));
        return;
    }
    m_have += bytes.size();
    // told about every 8 MB: every block would redraw the panel some thousand times
    if (m_have - m_told >= 8 * 1024 * 1024) {
        m_told = m_have;
        emit changed();
    }
}

void DepthModelDownload::done()
{
    if (!m_reply)
        return;
    read();
    if (!m_reply)
        return;
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (m_reply->error() != QNetworkReply::NoError || (status != 200 && status != 206)) {
        // 416: what is kept is already all of it, or not this file's; the hash below tells which
        if (status != 416) {
            stop(QStringLiteral("the depth model could not be downloaded: %1")
                     .arg(m_reply->error() != QNetworkReply::NoError ? m_reply->errorString()
                                                                     : QStringLiteral("the server answered %1").arg(status)));
            return;
        }
    }
    m_part->flush();
    m_part->seek(0);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(m_part.get()) || hash.result().toHex() != m_sha256) {
        // not the file expected: nothing of it is kept, so the next try starts afresh
        m_part->remove();
        stop(QStringLiteral("the downloaded depth model is not the file expected; nothing of it was kept"));
        return;
    }
    m_part->close();
    QFile::remove(m_to);
    if (!m_part->rename(m_to)) {
        stop(QStringLiteral("the depth model could not be put at %1: %2").arg(m_to, m_part->errorString()));
        return;
    }
    m_part.reset();
    m_reply->deleteLater();
    m_reply = nullptr;
    emit changed();
    emit finished();
}

void DepthModelDownload::stop(const QString &error)
{
    m_error = error;
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_part.reset();     // closed; what it holds is taken up by the next try
    emit changed();
}
