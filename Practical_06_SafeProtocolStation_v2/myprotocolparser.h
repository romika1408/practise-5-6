#ifndef MYPROTOCOLPARSER_H
#define MYPROTOCOLPARSER_H

#include "protocolheader.h"

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>

namespace MyProtocol {

struct Frame {
    ProtocolHeader header{};
    QByteArray payload;
};

struct Heartbeat {
    quint8 state = VS_IDLE;
    quint8 flags = 0;
    quint8 battery = 100;
    quint8 reserved = 0;
};

struct Telemetry {
    quint32 timeMs = 0;
    double lat = 0.0;
    double lon = 0.0;
    float altBaro = 0.0f;    // высота барометра
    float altGnss = 0.0f;    // высота GNSS
    float speed = 0.0f;
    // поле версии 2 (добавлено в конец полезной нагрузки)
    bool hasV2 = false;
    float batteryVoltage = 0.0f;
};

struct CommandMsg {
    quint16 command = 0;
    float param = 0.0f;
    quint8 targetSysid = 0;
    quint8 attempt = 1;
};

struct CommandAck {
    quint16 command = 0;
    quint8 result = RESULT_ACCEPTED;
};

struct Registration {
    quint32 ipv4 = 0;
    quint16 port = 0;
    quint8 gcsId = GCS_SYSID;
};

// CRC-16/CCITT-FALSE: полином 0x1021, начальное значение 0xFFFF
quint16 crc16(const char *data, int size, quint16 crc = 0xFFFF);
quint16 frameCrc(const QByteArray &frameWithZeroCrc);

QByteArray encodeFrame(quint8 version, quint16 seq, quint8 sysid, quint8 msgid, const QByteArray &payload);

QByteArray packHeartbeat(const Heartbeat &v);
QByteArray packTelemetry(const Telemetry &v, quint8 version);
QByteArray packCommand(const CommandMsg &v);
QByteArray packCommandAck(const CommandAck &v);
QByteArray packRegistration(const Registration &v);

bool unpack(const QByteArray &p, Heartbeat &v);
bool unpack(const QByteArray &p, Telemetry &v);   // v1-парсер: лишние байты v2 не ломают разбор
bool unpack(const QByteArray &p, CommandMsg &v);
bool unpack(const QByteArray &p, CommandAck &v);
bool unpack(const QByteArray &p, Registration &v);

QString commandName(quint16 command);
QString resultName(quint8 result);
QString vehicleStateName(quint8 state);

} // namespace MyProtocol

// Разбор датаграмм MyProtocol: маркер, версия, длина, CRC и учёт потерь по seq.
// Ни при каких входных данных не «падает» — некорректный кадр отбраковывается сигналом.
class MyProtocolParser : public QObject
{
    Q_OBJECT
public:
    explicit MyProtocolParser(QObject *parent = nullptr);

    void parseDatagram(const QByteArray &datagram);
    void resetSequence(quint8 sysid);

    quint64 framesOk() const { return m_framesOk; }
    quint64 crcErrors() const { return m_crcErrors; }
    quint64 formatErrors() const { return m_formatErrors; }

signals:
    void frameReceived(const MyProtocol::Frame &frame);
    void crcError(quint8 sysid, quint16 expected, quint16 received);
    void formatError(const QString &reason);
    void packetsLost(quint8 sysid, int count);
    // пакет более новой версии: известная часть разобрана, хвост проигнорирован
    void newerVersionFrame(quint8 sysid, quint8 version, int extraBytes);

private:
    quint64 m_framesOk = 0;
    quint64 m_crcErrors = 0;
    quint64 m_formatErrors = 0;
    QHash<quint8, quint16> m_lastSeq;
};

#endif // MYPROTOCOLPARSER_H
