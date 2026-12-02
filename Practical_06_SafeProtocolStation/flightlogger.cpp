#include "flightlogger.h"

#include <QFile>
#include <QTextStream>

FlightLogger::FlightLogger(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LogRecord>();
}

void FlightLogger::write(const QString &severity, quint8 sysid, const QString &message)
{
    LogRecord r{QDateTime::currentDateTime(), severity, sysid, message};
    records.push_back(r);
    emit recordAdded(r);
}

bool FlightLogger::saveToFile(const QString &path) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out.setGenerateByteOrderMark(true);
    out << "время;серьёзность;sysid;сообщение\n";
    for (const LogRecord &r : records) {
        QString msg = r.message;
        if (msg.contains(';') || msg.contains('"')) {
            msg.replace('"', "\"\"");
            msg = '"' + msg + '"';
        }
        out << r.timestamp.toString("yyyy-MM-dd HH:mm:ss.zzz") << ';' << r.severity << ';'
            << int(r.sysid) << ';' << msg << '\n';
    }
    return true;
}
