#ifndef MAVLINKMESSAGEPARSER_H
#define MAVLINKMESSAGEPARSER_H

#include <QByteArray>
#include <QObject>

// Упрощённая реализация кадра MAVLink v1:
// [0xFE][len][seq][sysid][compid][msgid][payload ... len][crc_lo][crc_hi]
// CRC — X.25 по байтам len..payload + CRC_EXTRA сообщения.
namespace Mavlink {

constexpr quint8 STX_V1 = 0xFE;

enum MsgId : quint8 {
    MSG_HEARTBEAT = 0,
    MSG_ATTITUDE = 30,
    MSG_GLOBAL_POSITION_INT = 33,
    MSG_COMMAND_LONG = 76,
    MSG_COMMAND_ACK = 77
};

enum Command : quint16 {
    CMD_NAV_RETURN_TO_LAUNCH = 20,
    CMD_COMPONENT_ARM_DISARM = 400
};

enum Result : quint8 {
    RESULT_ACCEPTED = 0,
    RESULT_TEMPORARILY_REJECTED = 1,
    RESULT_DENIED = 2,
    RESULT_UNSUPPORTED = 3,
    RESULT_FAILED = 4
};

struct Message {
    quint8 seq = 0;
    quint8 sysid = 0;
    quint8 compid = 0;
    quint8 msgid = 0;
    QByteArray payload;
};

struct Heartbeat {
    quint32 customMode = 0;
    quint8 type = 2;        // MAV_TYPE_QUADROTOR
    quint8 autopilot = 3;   // MAV_AUTOPILOT_ARDUPILOTMEGA
    quint8 baseMode = 0;
    quint8 systemStatus = 4;
    quint8 mavlinkVersion = 3;
};

struct GlobalPositionInt {
    quint32 timeBootMs = 0;
    qint32 lat = 0;          // градусы * 1e7
    qint32 lon = 0;          // градусы * 1e7
    qint32 alt = 0;          // мм — измеренная (зашумлённая) высота
    qint32 relativeAlt = 0;  // мм — в учебном эмуляторе: «истинная» высота
    qint16 vx = 0, vy = 0, vz = 0;
    quint16 hdg = 0;
};

struct Attitude {
    quint32 timeBootMs = 0;
    float roll = 0, pitch = 0, yaw = 0;                 // рад; roll — угол «акселерометра»
    float rollspeed = 0, pitchspeed = 0, yawspeed = 0;  // рад/с; rollspeed — «гироскоп»
};

struct CommandLong {
    float param[7] = {0, 0, 0, 0, 0, 0, 0};
    quint16 command = 0;
    quint8 targetSystem = 0;
    quint8 targetComponent = 0;
    quint8 confirmation = 0;
};

struct CommandAck {
    quint16 command = 0;
    quint8 result = 0;
};

quint8 crcExtra(quint8 msgid, bool *known = nullptr);
quint16 crcX25(const QByteArray &data, quint8 extra);

QByteArray encode(const Message &msg);

QByteArray packHeartbeat(const Heartbeat &v);
QByteArray packGlobalPositionInt(const GlobalPositionInt &v);
QByteArray packAttitude(const Attitude &v);
QByteArray packCommandLong(const CommandLong &v);
QByteArray packCommandAck(const CommandAck &v);

bool unpack(const QByteArray &p, Heartbeat &v);
bool unpack(const QByteArray &p, GlobalPositionInt &v);
bool unpack(const QByteArray &p, Attitude &v);
bool unpack(const QByteArray &p, CommandLong &v);
bool unpack(const QByteArray &p, CommandAck &v);

QString commandName(quint16 command);
QString resultName(quint8 result);

} // namespace Mavlink

// Потоковый разборщик: принимает произвольные куски байтов,
// выделяет кадры, проверяет CRC и выдаёт сообщения сигналом.
class MavlinkMessageParser : public QObject
{
    Q_OBJECT
public:
    explicit MavlinkMessageParser(QObject *parent = nullptr);

    void feed(const QByteArray &bytes);
    void reset();

    quint64 framesOk() const { return m_framesOk; }
    quint64 crcErrors() const { return m_crcErrors; }

signals:
    void messageParsed(const Mavlink::Message &message);
    void crcError(quint8 msgid);

private:
    QByteArray m_buffer;
    quint64 m_framesOk = 0;
    quint64 m_crcErrors = 0;
};

#endif // MAVLINKMESSAGEPARSER_H
