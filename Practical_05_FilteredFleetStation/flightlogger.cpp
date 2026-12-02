#include "flightlogger.h"

#include <QFile>
#include <QTextStream>

namespace {
constexpr int POSITION_LOG_PERIOD_S = 60;

QString csvEscape(QString s)
{
    if (s.contains(';') || s.contains('"') || s.contains('\n')) {
        s.replace('"', "\"\"");
        s = '"' + s + '"';
    }
    return s;
}
}

FlightLogger::FlightLogger(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LogRecord>();
    write("info", 0, tr("НСУ запущена"));
}

void FlightLogger::write(const LogRecord &record)
{
    records.push_back(record);
    emit recordAdded(record);
}

void FlightLogger::write(const QString &severity, quint8 sysid, const QString &message)
{
    write(LogRecord{QDateTime::currentDateTime(), severity, sysid, message});
}

void FlightLogger::onTelemetry(quint8 sysid, double lat, double lon, double alt)
{
    // при 10 Гц журнал «распухнет» — пишем только редкую сводку
    const QDateTime now = QDateTime::currentDateTime();
    const auto it = m_lastPositionLog.constFind(sysid);
    if (it != m_lastPositionLog.constEnd() && it->secsTo(now) < POSITION_LOG_PERIOD_S)
        return;
    m_lastPositionLog[sysid] = now;
    write("info", sysid, tr("Позиция: %1, %2, высота %3 м")
                             .arg(lat, 0, 'f', 6).arg(lon, 0, 'f', 6).arg(alt, 0, 'f', 1));
}

void FlightLogger::onFault(quint8 sysid, const QString &reason)
{
    write("critical", sysid, reason);
}

void FlightLogger::onCommand(quint8 sysid, int command, const QString &result)
{
    const bool ok = result.startsWith("ACCEPTED");
    write(ok ? "info" : "warning", sysid, tr("Команда %1: %2").arg(command).arg(result));
}

void FlightLogger::onVehicleAppeared(quint8 sysid)
{
    write("info", sysid, tr("Аппарат подключён (первый пакет телеметрии)"));
}

void FlightLogger::onVehicleLost(quint8 sysid)
{
    m_lastPositionLog.remove(sysid);
    onFault(sysid, tr("Потеря связи: нет пакетов более 3 с"));
}

void FlightLogger::onFlightModeChanged(quint8 sysid, const QString &mode)
{
    write("info", sysid, tr("Режим полёта: %1").arg(mode));
}

void FlightLogger::onArmedChanged(quint8 sysid, bool armed)
{
    write(armed ? "info" : "warning", sysid, armed ? tr("Двигатели взведены (ARMED)")
                                                   : tr("Двигатели разоружены (DISARMED)"));
}

void FlightLogger::onInfo(quint8 sysid, const QString &message)
{
    write("info", sysid, message);
}

void FlightLogger::onWarning(quint8 sysid, const QString &message)
{
    write("warning", sysid, message);
}

bool FlightLogger::saveToFile(const QString &path) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;

    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out.setGenerateByteOrderMark(true);   // чтобы Excel корректно открыл кириллицу
    out << "время;серьёзность;sysid;сообщение\n";
    for (const LogRecord &r : records) {
        out << r.timestamp.toString("yyyy-MM-dd HH:mm:ss.zzz") << ';'
            << r.severity << ';'
            << int(r.sysid) << ';'
            << csvEscape(r.message) << '\n';
    }
    return true;
}
