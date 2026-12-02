#ifndef FLIGHTLOGGER_H
#define FLIGHTLOGGER_H

#include <QDateTime>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <vector>

struct LogRecord {
    QDateTime timestamp;
    QString severity;   // "info" / "warning" / "critical"
    quint8 sysid = 0;   // 0 — событие самой НСУ
    QString message;    // причина / описание события
};
Q_DECLARE_METATYPE(LogRecord)

// Журнал событий: время, серьёзность, sysid и причина каждого значимого события.
class FlightLogger : public QObject
{
    Q_OBJECT
public:
    explicit FlightLogger(QObject *parent = nullptr);

    const std::vector<LogRecord> &allRecords() const { return records; }
    bool saveToFile(const QString &path) const;   // CSV: время;серьёзность;sysid;сообщение

public slots:
    void info(quint8 sysid, const QString &message) { write("info", sysid, message); }
    void warning(quint8 sysid, const QString &message) { write("warning", sysid, message); }
    void critical(quint8 sysid, const QString &message) { write("critical", sysid, message); }

signals:
    void recordAdded(const LogRecord &record);

private:
    void write(const QString &severity, quint8 sysid, const QString &message);
    std::vector<LogRecord> records;
};

#endif // FLIGHTLOGGER_H
