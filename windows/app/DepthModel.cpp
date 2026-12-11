#include "DepthModel.h"
#include "DepthSwitch.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>

ModelDownload::ModelDownload(QUrl from, QByteArray sha256Hex, QString to, QString what, QString unzipTo, QObject *parent)
    : QObject(parent), m_from(std::move(from)), m_sha256(std::move(sha256Hex)), m_to(std::move(to)),
      m_what(std::move(what)), m_unzipTo(std::move(unzipTo))
{
}

// MoGe-2 ViT-L with normals, the ONNX export its authors publish (Wang et
// al., Microsoft; MIT licence), at the revision the app's maps were tried with.
ModelDownload &ModelDownload::model()
{
    static ModelDownload download(
        QUrl(QStringLiteral("https://huggingface.co/Ruicheng/moge-2-vitl-normal-onnx/resolve/"
                            "1c02388b024dd34da413e1a934d7a941785f1460/model.onnx")),
        QByteArrayLiteral("afbc4ccc3450298f3afb35b90f015f4c4f552dea21dc6470d5f7b78b77e2d751"), depthModelFile(),
        QStringLiteral("the depth model"));
    return download;
}

// SAM 2.1 (Hiera large; Meta, Apache 2.0) as samexporter exports it to ONNX,
// the zip AnyLabeling publishes, at the revision the brush was tried with;
// installer.iss names the same file. Unpacked into the app's data folder,
// where Document's objectModelFolder looks.
ModelDownload &ModelDownload::objectModel()
{
    static const QString folder = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                      .filePath(QStringLiteral("Models/sam2.1-hiera-large"));
    static ModelDownload download(
        QUrl(QStringLiteral("https://huggingface.co/vietanhdev/segment-anything-2.1-onnx-models/resolve/"
                            "6a3ac868340a3196a349050a6efae22a5acc0330/sam2.1_hiera_large_20260221.zip")),
        QByteArrayLiteral("07c8a5e445414529f0120f5d1c5699f3a70c38b217c249d699fa1308ef1645af"),
        folder + QStringLiteral(".zip"), QStringLiteral("the object model"), folder);
    return download;
}

void ModelDownload::start()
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
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Post-Analog Film Lab"));
    if (m_resumed)
        request.setRawHeader("Range", "bytes=" + QByteArray::number(m_have) + "-");
    m_reply = m_network.get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, &ModelDownload::read);
    connect(m_reply, &QNetworkReply::finished, this, &ModelDownload::done);
    emit changed();
}

void ModelDownload::cancel()
{
    if (m_reply)
        stop({});
}

void ModelDownload::read()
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

void ModelDownload::done()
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
            stop(QStringLiteral("%1 could not be downloaded: %2").arg(m_what)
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
        stop(QStringLiteral("the downloaded file of %1 is not the expected one, and nothing of it was kept").arg(m_what));
        return;
    }
    m_part->close();
    QFile::remove(m_to);
    if (!m_part->rename(m_to)) {
        stop(QStringLiteral("%1 could not be put at %2: %3").arg(m_what, m_to, m_part->errorString()));
        return;
    }
    m_part.reset();
    m_reply->deleteLater();
    m_reply = nullptr;
    if (!m_unzipTo.isEmpty()) {
        unpack();
        return;
    }
    emit changed();
    emit finished();
}

// The zip is unpacked by Windows' own tar (bsdtar, in Windows 10 since 1803),
// into a folder beside the model's that takes its place once all is out.
void ModelDownload::unpack()
{
    const QString into = m_unzipTo + QStringLiteral(".unpacking");
    QDir(into).removeRecursively();
    QDir().mkpath(into);
    m_unzip = new QProcess(this);
    // Windows' own, not another tar that may come first on the PATH
    const QString windows = QDir(qEnvironmentVariable("SystemRoot")).filePath(QStringLiteral("System32/tar.exe"));
    m_unzip->setProgram(QFileInfo(windows).isFile() ? windows : QStringLiteral("tar"));
    m_unzip->setArguments({QStringLiteral("-xf"), QDir::toNativeSeparators(m_to), QStringLiteral("-C"),
                           QDir::toNativeSeparators(into)});
    connect(m_unzip, &QProcess::finished, this, &ModelDownload::unpacked);
    connect(m_unzip, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            unpacked();
    });
    m_unzip->start();
    emit changed();
}

void ModelDownload::unpacked()
{
    if (!m_unzip)
        return;
    QProcess *unzip = m_unzip;
    m_unzip = nullptr;
    unzip->deleteLater();
    const QString into = m_unzipTo + QStringLiteral(".unpacking");
    if (unzip->error() == QProcess::FailedToStart || unzip->exitStatus() != QProcess::NormalExit || unzip->exitCode() != 0) {
        const QString said = QString::fromLocal8Bit(unzip->readAllStandardError()).trimmed();
        QDir(into).removeRecursively();
        stop(QStringLiteral("%1 could not be unpacked%2").arg(m_what, said.isEmpty() ? QString() : QStringLiteral(": ") + said));
        return;
    }
    QDir(m_unzipTo).removeRecursively();
    if (!QDir().rename(into, m_unzipTo)) {
        QDir(into).removeRecursively();
        stop(QStringLiteral("%1 could not be put at %2").arg(m_what, m_unzipTo));
        return;
    }
    QFile::remove(m_to);
    emit changed();
    emit finished();
}

void ModelDownload::stop(const QString &error)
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
