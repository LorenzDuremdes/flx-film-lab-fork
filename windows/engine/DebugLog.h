#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include <cstdarg>
#include <cstdio>
#include <mutex>

// A log of what the app does and how long it takes, for finding where time
// goes on a machine that is not the developer's: written to the file
// FLX_LOG names, or to flx-debug.log beside the app where a file of that
// name is there already (so it can be switched on without a command line),
// and to stderr with FLX_TIMING. Off otherwise, at the cost of one test.
// Each line: milliseconds since the first, the thread, the message.
namespace flxlog {

struct State {
    std::FILE *file = nullptr;
    bool toStderr = false;
    QElapsedTimer clock;
    std::mutex mutex;
};

inline State &state()
{
    static State s;
    static std::once_flag once;
    std::call_once(once, [] {
        s.clock.start();
        s.toStderr = qEnvironmentVariableIsSet("FLX_TIMING");
        QString path = qEnvironmentVariable("FLX_LOG");
        if (path.isEmpty() && QCoreApplication::instance()) {
            const QString beside = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("flx-debug.log"));
            if (QFileInfo::exists(beside))
                path = beside;
        }
        if (!path.isEmpty())
            s.file = std::fopen(QFile::encodeName(path).constData(), "a");
    });
    return s;
}

inline bool on()
{
    const State &s = state();
    return s.file || s.toStderr;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))
#endif
inline void line(const char *format, ...)
{
    State &s = state();
    if (!s.file && !s.toStderr)
        return;
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    const QThread *thread = QThread::currentThread();
    const QByteArray name = thread && !thread->objectName().isEmpty() ? thread->objectName().toUtf8()
                          : QCoreApplication::instance() && thread == QCoreApplication::instance()->thread()
                                ? QByteArray("main") : QByteArray("other");
    const double ms = double(s.clock.nsecsElapsed()) / 1e6;
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.file) {
        std::fprintf(s.file, "%10.1f [%s] %s\n", ms, name.constData(), text);
        std::fflush(s.file);
    }
    if (s.toStderr)
        std::fprintf(stderr, "%10.1f [%s] %s\n", ms, name.constData(), text);
}

} // namespace flxlog
