#pragma once

#include <QByteArray>
#include <QMutexLocker>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QString>
#include <algorithm>
#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  undef small // rpcndr.h defines small as char, which breaks the libvterm struct fields
#else
#  include <time.h>
#endif
#include <utility>

namespace belka::perf {

inline QFile* sink()
{
    static QFile* file = [] {
        const QByteArray path = qgetenv("BELKA_PERF_LOG");
        if (path.isEmpty())
            return static_cast<QFile*>(nullptr);
        auto* out = new QFile(QString::fromLocal8Bit(path));
        if (!out->open(QIODevice::Append)) {
            delete out;
            return static_cast<QFile*>(nullptr);
        }
        return out;
    }();
    return file;
}

inline bool enabled()
{
    return sink() != nullptr;
}

inline void write(const QString& line)
{
    static QMutex mutex;
    const QByteArray bytes =
        (QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char('\t') + line + QLatin1Char('\n')).toUtf8();
    QMutexLocker lock(&mutex);
    sink()->write(bytes);
    sink()->flush();
}

inline double threadCpuMs()
{
#ifdef Q_OS_WIN
    FILETIME creation {}, exited {}, kernel {}, user {};
    GetThreadTimes(GetCurrentThread(), &creation, &exited, &kernel, &user);
    const auto ticks = [](const FILETIME& t) {
        return static_cast<double>((static_cast<quint64>(t.dwHighDateTime) << 32) | t.dwLowDateTime);
    };
    return (ticks(kernel) + ticks(user)) / 1e4;
#else
    timespec ts {};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
#endif
}

inline void logElapsed(const QString& label, const QElapsedTimer& timer, const QString& detail = {})
{
    if (!enabled())
        return;
    write(QStringLiteral("span\t%1\twall_ms=%2\tcpu_ms=0.00\t%3")
              .arg(label)
              .arg(static_cast<double>(timer.nsecsElapsed()) / 1e6, 0, 'f', 2)
              .arg(detail));
}

class Span {
public:
    explicit Span(QString label, QString detail = {})
        : m_label(std::move(label))
        , m_detail(std::move(detail))
        , m_active(enabled())
    {
        if (m_active) {
            m_cpuStart = threadCpuMs();
            m_wall.start();
        }
    }

    ~Span()
    {
        if (!m_active)
            return;
        const double wall = static_cast<double>(m_wall.nsecsElapsed()) / 1e6;
        const double cpu = threadCpuMs() - m_cpuStart;
        write(QStringLiteral("span\t%1\twall_ms=%2\tcpu_ms=%3\t%4")
                  .arg(m_label)
                  .arg(wall, 0, 'f', 2)
                  .arg(cpu, 0, 'f', 2)
                  .arg(m_detail));
    }

    Span(const Span&) = delete;
    Span& operator=(const Span&) = delete;

private:
    QString m_label;
    QString m_detail;
    bool m_active;
    double m_cpuStart = 0.0;
    QElapsedTimer m_wall;
};

class Rate {
public:
    explicit Rate(QString label)
        : m_label(std::move(label))
        , m_active(enabled())
    {
        m_window.start();
    }

    bool active() const { return m_active; }

    void add(double ms)
    {
        m_total += ms;
        m_max = std::max(m_max, ms);
        ++m_count;
        if (m_window.elapsed() < 1000)
            return;
        write(QStringLiteral("rate\t%1\tsamples=%2\ttotal_ms=%3\tmax_ms=%4\tavg_ms=%5")
                  .arg(m_label)
                  .arg(m_count)
                  .arg(m_total, 0, 'f', 2)
                  .arg(m_max, 0, 'f', 2)
                  .arg(m_total / m_count, 0, 'f', 2));
        m_total = 0.0;
        m_max = 0.0;
        m_count = 0;
        m_window.restart();
    }

private:
    QString m_label;
    bool m_active;
    double m_total = 0.0;
    double m_max = 0.0;
    int m_count = 0;
    QElapsedTimer m_window;
};

class RateSpan {
public:
    explicit RateSpan(Rate& rate)
        : m_rate(rate)
    {
        if (m_rate.active())
            m_wall.start();
    }

    ~RateSpan()
    {
        if (m_rate.active())
            m_rate.add(static_cast<double>(m_wall.nsecsElapsed()) / 1e6);
    }

    RateSpan(const RateSpan&) = delete;
    RateSpan& operator=(const RateSpan&) = delete;

private:
    Rate& m_rate;
    QElapsedTimer m_wall;
};

}
