#include "mavlinkmessageparser.h"

#include <QString>
#include <QtEndian>
#include <cstring>
#include <type_traits>

namespace Mavlink {

quint8 crcExtra(quint8 msgid, bool *known)
{
    if (known)
        *known = true;
    switch (msgid) {
    case MSG_HEARTBEAT: return 50;
    case MSG_ATTITUDE: return 39;
    case MSG_GLOBAL_POSITION_INT: return 104;
    case MSG_COMMAND_LONG: return 152;
    case MSG_COMMAND_ACK: return 143;
    default:
        if (known)
            *known = false;
        return 0;
    }
}

static void crcAccumulate(quint8 data, quint16 &crc)
{
    quint8 tmp = data ^ static_cast<quint8>(crc & 0xFF);
    tmp ^= static_cast<quint8>(tmp << 4);
    crc = static_cast<quint16>((crc >> 8) ^ (quint16(tmp) << 8) ^ (quint16(tmp) << 3) ^ (tmp >> 4));
}

quint16 crcX25(const QByteArray &data, quint8 extra)
{
    quint16 crc = 0xFFFF;
    for (char c : data)
        crcAccumulate(static_cast<quint8>(c), crc);
    crcAccumulate(extra, crc);
    return crc;
}

QByteArray encode(const Message &msg)
{
    QByteArray frame;
    frame.reserve(8 + msg.payload.size());
    frame.append(char(STX_V1));
    frame.append(char(msg.payload.size()));
    frame.append(char(msg.seq));
    frame.append(char(msg.sysid));
    frame.append(char(msg.compid));
    frame.append(char(msg.msgid));
    frame.append(msg.payload);
    const quint16 crc = crcX25(frame.mid(1), crcExtra(msg.msgid));
    frame.append(char(crc & 0xFF));
    frame.append(char(crc >> 8));
    return frame;
}

// ---- вспомогательные функции little-endian записи/чтения ----
template<typename T>
static void put(QByteArray &b, T v)
{
    char raw[sizeof(T)];
    if constexpr (std::is_floating_point_v<T>) {
        quint32 bits;
        std::memcpy(&bits, &v, sizeof bits);
        qToLittleEndian(bits, raw);
    } else {
        qToLittleEndian(v, raw);
    }
    b.append(raw, sizeof(T));
}

template<typename T>
static T get(const QByteArray &b, int offset)
{
    if constexpr (std::is_floating_point_v<T>) {
        const quint32 bits = qFromLittleEndian<quint32>(b.constData() + offset);
        T v;
        std::memcpy(&v, &bits, sizeof v);
        return v;
    } else {
        return qFromLittleEndian<T>(b.constData() + offset);
    }
}

QByteArray packHeartbeat(const Heartbeat &v)
{
    QByteArray b;
    put<quint32>(b, v.customMode);
    put<quint8>(b, v.type);
    put<quint8>(b, v.autopilot);
    put<quint8>(b, v.baseMode);
    put<quint8>(b, v.systemStatus);
    put<quint8>(b, v.mavlinkVersion);
    return b;
}

QByteArray packGlobalPositionInt(const GlobalPositionInt &v)
{
    QByteArray b;
    put<quint32>(b, v.timeBootMs);
    put<qint32>(b, v.lat);
    put<qint32>(b, v.lon);
    put<qint32>(b, v.alt);
    put<qint32>(b, v.relativeAlt);
    put<qint16>(b, v.vx);
    put<qint16>(b, v.vy);
    put<qint16>(b, v.vz);
    put<quint16>(b, v.hdg);
    return b;
}

QByteArray packAttitude(const Attitude &v)
{
    QByteArray b;
    put<quint32>(b, v.timeBootMs);
    put<float>(b, v.roll);
    put<float>(b, v.pitch);
    put<float>(b, v.yaw);
    put<float>(b, v.rollspeed);
    put<float>(b, v.pitchspeed);
    put<float>(b, v.yawspeed);
    return b;
}

QByteArray packCommandLong(const CommandLong &v)
{
    QByteArray b;
    for (float p : v.param)
        put<float>(b, p);
    put<quint16>(b, v.command);
    put<quint8>(b, v.targetSystem);
    put<quint8>(b, v.targetComponent);
    put<quint8>(b, v.confirmation);
    return b;
}

QByteArray packCommandAck(const CommandAck &v)
{
    QByteArray b;
    put<quint16>(b, v.command);
    put<quint8>(b, v.result);
    return b;
}

bool unpack(const QByteArray &p, Heartbeat &v)
{
    if (p.size() < 9) return false;
    v.customMode = get<quint32>(p, 0);
    v.type = get<quint8>(p, 4);
    v.autopilot = get<quint8>(p, 5);
    v.baseMode = get<quint8>(p, 6);
    v.systemStatus = get<quint8>(p, 7);
    v.mavlinkVersion = get<quint8>(p, 8);
    return true;
}

bool unpack(const QByteArray &p, GlobalPositionInt &v)
{
    if (p.size() < 28) return false;
    v.timeBootMs = get<quint32>(p, 0);
    v.lat = get<qint32>(p, 4);
    v.lon = get<qint32>(p, 8);
    v.alt = get<qint32>(p, 12);
    v.relativeAlt = get<qint32>(p, 16);
    v.vx = get<qint16>(p, 20);
    v.vy = get<qint16>(p, 22);
    v.vz = get<qint16>(p, 24);
    v.hdg = get<quint16>(p, 26);
    return true;
}

bool unpack(const QByteArray &p, Attitude &v)
{
    if (p.size() < 28) return false;
    v.timeBootMs = get<quint32>(p, 0);
    v.roll = get<float>(p, 4);
    v.pitch = get<float>(p, 8);
    v.yaw = get<float>(p, 12);
    v.rollspeed = get<float>(p, 16);
    v.pitchspeed = get<float>(p, 20);
    v.yawspeed = get<float>(p, 24);
    return true;
}

bool unpack(const QByteArray &p, CommandLong &v)
{
    if (p.size() < 33) return false;
    for (int i = 0; i < 7; ++i)
        v.param[i] = get<float>(p, i * 4);
    v.command = get<quint16>(p, 28);
    v.targetSystem = get<quint8>(p, 30);
    v.targetComponent = get<quint8>(p, 31);
    v.confirmation = get<quint8>(p, 32);
    return true;
}

bool unpack(const QByteArray &p, CommandAck &v)
{
    if (p.size() < 3) return false;
    v.command = get<quint16>(p, 0);
    v.result = get<quint8>(p, 2);
    return true;
}

QString commandName(quint16 command)
{
    switch (command) {
    case CMD_NAV_RETURN_TO_LAUNCH: return QStringLiteral("RTL");
    case CMD_COMPONENT_ARM_DISARM: return QStringLiteral("ARM/DISARM");
    default: return QStringLiteral("CMD %1").arg(command);
    }
}

QString resultName(quint8 result)
{
    switch (result) {
    case RESULT_ACCEPTED: return QStringLiteral("ACCEPTED");
    case RESULT_TEMPORARILY_REJECTED: return QStringLiteral("TEMPORARILY_REJECTED");
    case RESULT_DENIED: return QStringLiteral("DENIED");
    case RESULT_UNSUPPORTED: return QStringLiteral("UNSUPPORTED");
    case RESULT_FAILED: return QStringLiteral("FAILED");
    default: return QStringLiteral("RESULT %1").arg(result);
    }
}

} // namespace Mavlink

// ---------------------------------------------------------------------------

MavlinkMessageParser::MavlinkMessageParser(QObject *parent)
    : QObject(parent)
{
}

void MavlinkMessageParser::reset()
{
    m_buffer.clear();
}

void MavlinkMessageParser::feed(const QByteArray &bytes)
{
    m_buffer.append(bytes);

    while (true) {
        // ищем начало кадра
        const int start = m_buffer.indexOf(char(Mavlink::STX_V1));
        if (start < 0) {
            m_buffer.clear();
            return;
        }
        if (start > 0)
            m_buffer.remove(0, start);

        if (m_buffer.size() < 8)
            return; // ждём заголовок

        const int len = static_cast<quint8>(m_buffer.at(1));
        const int frameSize = 6 + len + 2;
        if (m_buffer.size() < frameSize)
            return; // ждём остаток кадра

        Mavlink::Message msg;
        msg.seq = static_cast<quint8>(m_buffer.at(2));
        msg.sysid = static_cast<quint8>(m_buffer.at(3));
        msg.compid = static_cast<quint8>(m_buffer.at(4));
        msg.msgid = static_cast<quint8>(m_buffer.at(5));
        msg.payload = m_buffer.mid(6, len);

        const quint16 rxCrc = quint16(static_cast<quint8>(m_buffer.at(6 + len)))
                              | (quint16(static_cast<quint8>(m_buffer.at(7 + len))) << 8);
        bool known = false;
        const quint8 extra = Mavlink::crcExtra(msg.msgid, &known);
        const quint16 calc = Mavlink::crcX25(m_buffer.mid(1, 5 + len), extra);

        if (!known || rxCrc != calc) {
            ++m_crcErrors;
            emit crcError(msg.msgid);
            m_buffer.remove(0, 1); // ложный STX — сдвигаемся на байт
            continue;
        }

        m_buffer.remove(0, frameSize);
        ++m_framesOk;
        emit messageParsed(msg);
    }
}
