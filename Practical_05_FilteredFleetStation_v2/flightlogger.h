#ifndef FLIGHTLOGGER_H
#define FLIGHTLOGGER_H

#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <vector>

struct LogRecord {
    QDateTime timestamp;
    QString severity;   // "info" / "warning" / "critical"
    quint8 sysid = 0;   // 0 — событие станции
    QString message;
};
Q_DECLARE_METATYPE(LogRecord)

// Структурированный журнал: такой же приёмник сигналов модели, как график
// или таблица. Пишет только значимые события, а не каждый пакет.
class FlightLogger : public QObject
{
    Q_OBJECT
public:
    explicit FlightLogger(QObject *parent = nullptr);

    const std::vector<LogRecord> &allRecords() const { return records; }

public slots:
    void onTelemetry(quint8 sysid, double lat, double lon, double alt);
    void onFault(quint8 sysid, const QString &reason);
    void onCommand(quint8 sysid, int command, const QString &result);
    void onVehicleAppeared(quint8 sysid);
    void onVehicleLost(quint8 sysid);
    void onFlightModeChanged(quint8 sysid, const QString &mode);
    void onArmedChanged(quint8 sysid, bool armed);
    void onInfo(quint8 sysid, const QString &message);
    void onWarning(quint8 sysid, const QString &message);
    bool saveToFile(const QString &path) const;   // экспорт CSV: время; серьёзность; sysid; сообщение

signals:
    void recordAdded(const LogRecord &record);

private:
    void write(const LogRecord &record);
    void write(const QString &severity, quint8 sysid, const QString &message);

    std::vector<LogRecord> records;
    QHash<quint8, QDateTime> m_lastPositionLog;   // сводка позиции не чаще раза в минуту
};

#endif // FLIGHTLOGGER_H
