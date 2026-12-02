#include "myprotocolparser.h"

#include <QtEndian>
#include <cstring>
#include <type_traits>

namespace MyProtocol {

quint16 crc16(const char *data, int size, quint16 crc)
{
    for (int i = 0; i < size; ++i) {
        crc ^= quint16(quint8(data[i])) << 8;
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

quint16 frameCrc(const QByteArray &frame)
{
    // CRC по заголовку без поля checksum и по полезной нагрузке
    quint16 crc = crc16(frame.constData(), CRC_OFFSET);
    return crc16(frame.constData() + HEADER_SIZE, frame.size() - HEADER_SIZE, crc);
}

namespace {
template<typename T>
void put(QByteArray &b, T v)
{
    char raw[sizeof(T)];
    if constexpr (std::is_same_v<T, float>) {
        quint32 bits; std::memcpy(&bits, &v, 4); qToLittleEndian(bits, raw);
    } else if constexpr (std::is_same_v<T, double>) {
        quint64 bits; std::memcpy(&bits, &v, 8); qToLittleEndian(bits, raw);
    } else {
        qToLittleEndian(v, raw);
    }
    b.append(raw, sizeof(T));
}

template<typename T>
T get(const QByteArray &b, int off)
{
    if constexpr (std::is_same_v<T, float>) {
        const quint32 bits = qFromLittleEndian<quint32>(b.constData() + off);
        float v; std::memcpy(&v, &bits, 4); return v;
    } else if constexpr (std::is_same_v<T, double>) {
        const quint64 bits = qFromLittleEndian<quint64>(b.constData() + off);
        double v; std::memcpy(&v, &bits, 8); return v;
    } else {
        return qFromLittleEndian<T>(b.constData() + off);
    }
}
} // namespace

QByteArray encodeFrame(quint8 version, quint16 seq, quint8 sysid, quint8 msgid, const QByteArray &payload)
{
    QByteArray f;
    f.reserve(HEADER_SIZE + payload.size());
    put<quint8>(f, MAGIC);
    put<quint8>(f, version);
    put<quint8>(f, quint8(payload.size()));
    put<quint16>(f, seq);
    put<quint8>(f, sysid);
    put<quint8>(f, msgid);
    put<quint16>(f, 0);          // место под CRC
    f.append(payload);
    const quint16 crc = frameCrc(f);
    qToLittleEndian(crc, f.data() + CRC_OFFSET);
    return f;
}

QByteArray packHeartbeat(const Heartbeat &v)
{
    QByteArray b;
    put<quint8>(b, v.state);
    put<quint8>(b, v.flags);
    put<quint8>(b, v.battery);
    put<quint8>(b, v.reserved);
    return b;
}

QByteArray packTelemetry(const Telemetry &v, quint8 version)
{
    QByteArray b;
    put<quint32>(b, v.timeMs);
    put<double>(b, v.lat);
    put<double>(b, v.lon);
    put<float>(b, v.altBaro);
    put<float>(b, v.altGnss);
    put<float>(b, v.speed);
    if (version >= VERSION_2)
        put<float>(b, v.batteryVoltage);   // v2: новое поле — в конец нагрузки
    return b;
}

QByteArray packCommand(const CommandMsg &v)
{
    QByteArray b;
    put<quint16>(b, v.command);
    put<float>(b, v.param);
    put<quint8>(b, v.targetSysid);
    put<quint8>(b, v.attempt);
    return b;
}

QByteArray packCommandAck(const CommandAck &v)
{
    QByteArray b;
    put<quint16>(b, v.command);
    put<quint8>(b, v.result);
    return b;
}

QByteArray packRegistration(const Registration &v)
{
    QByteArray b;
    put<quint32>(b, v.ipv4);
    put<quint16>(b, v.port);
    put<quint8>(b, v.gcsId);
    return b;
}

bool unpack(const QByteArray &p, Heartbeat &v)
{
    if (p.size() < PAYLOAD_HEARTBEAT) return false;
    v.state = get<quint8>(p, 0);
    v.flags = get<quint8>(p, 1);
    v.battery = get<quint8>(p, 2);
    v.reserved = get<quint8>(p, 3);
    return true;
}

bool unpack(const QByteArray &p, Telemetry &v)
{
    if (p.size() < PAYLOAD_TELEMETRY_V1) return false;
    v.timeMs = get<quint32>(p, 0);
    v.lat = get<double>(p, 4);
    v.lon = get<double>(p, 12);
    v.altBaro = get<float>(p, 20);
    v.altGnss = get<float>(p, 24);
    v.speed = get<float>(p, 28);
    v.hasV2 = p.size() >= PAYLOAD_TELEMETRY_V2;
    if (v.hasV2)
        v.batteryVoltage = get<float>(p, 32);
    return true;
}

bool unpack(const QByteArray &p, CommandMsg &v)
{
    if (p.size() < PAYLOAD_COMMAND) return false;
    v.command = get<quint16>(p, 0);
    v.param = get<float>(p, 2);
    v.targetSysid = get<quint8>(p, 6);
    v.attempt = get<quint8>(p, 7);
    return true;
}

bool unpack(const QByteArray &p, CommandAck &v)
{
    if (p.size() < PAYLOAD_COMMAND_ACK) return false;
    v.command = get<quint16>(p, 0);
    v.result = get<quint8>(p, 2);
    return true;
}

bool unpack(const QByteArray &p, Registration &v)
{
    if (p.size() < PAYLOAD_REGISTRATION) return false;
    v.ipv4 = get<quint32>(p, 0);
    v.port = get<quint16>(p, 4);
    v.gcsId = get<quint8>(p, 6);
    return true;
}

QString commandName(quint16 command)
{
    switch (command) {
    case CMD_ARM: return QStringLiteral("ARM");
    case CMD_DISARM: return QStringLiteral("DISARM");
    case CMD_TAKEOFF: return QStringLiteral("TAKEOFF");
    case CMD_LAND: return QStringLiteral("LAND");
    case CMD_RTL: return QStringLiteral("RTL");
    case CMD_REQUEST_PARAMS: return QStringLiteral("REQUEST_PARAMS");
    case CMD_REGISTRATION: return QStringLiteral("REGISTRATION");
    default: return QStringLiteral("CMD_%1").arg(command);
    }
}

QString resultName(quint8 result)
{
    switch (result) {
    case RESULT_ACCEPTED: return QStringLiteral("ACCEPTED");
    case RESULT_DENIED: return QStringLiteral("DENIED");
    case RESULT_UNSUPPORTED: return QStringLiteral("UNSUPPORTED");
    default: return QStringLiteral("RESULT_%1").arg(result);
    }
}

QString vehicleStateName(quint8 state)
{
    switch (state) {
    case VS_IDLE: return QStringLiteral("IDLE");
    case VS_ARMED: return QStringLiteral("ARMED");
    case VS_TAKEOFF: return QStringLiteral("TAKEOFF");
    case VS_CRUISE: return QStringLiteral("CRUISE");
    case VS_RTL: return QStringLiteral("RTL");
    case VS_LAND: return QStringLiteral("LAND");
    default: return QStringLiteral("STATE_%1").arg(state);
    }
}

} // namespace MyProtocol

// ---------------------------------------------------------------------------

MyProtocolParser::MyProtocolParser(QObject *parent)
    : QObject(parent)
{
}

void MyProtocolParser::resetSequence(quint8 sysid)
{
    m_lastSeq.remove(sysid);
}

void MyProtocolParser::parseDatagram(const QByteArray &datagram)
{
    using namespace MyProtocol;

    if (datagram.size() < HEADER_SIZE) {
        ++m_formatErrors;
        emit formatError(tr("Короткий пакет: %1 байт").arg(datagram.size()));
        return;
    }

    Frame f;
    f.header.magic = quint8(datagram.at(0));
    f.header.version = quint8(datagram.at(1));
    f.header.len = quint8(datagram.at(2));
    f.header.seq = qFromLittleEndian<quint16>(datagram.constData() + 3);
    f.header.sysid = quint8(datagram.at(5));
    f.header.msgid = quint8(datagram.at(6));
    f.header.checksum = qFromLittleEndian<quint16>(datagram.constData() + CRC_OFFSET);

    if (f.header.magic != MAGIC) {
        ++m_formatErrors;
        emit formatError(tr("Неверный маркер 0x%1").arg(f.header.magic, 2, 16, QLatin1Char('0')));
        return;
    }
    if (f.header.version == 0) {
        ++m_formatErrors;
        emit formatError(tr("Неподдерживаемая версия протокола 0"));
        return;
    }
    if (datagram.size() != HEADER_SIZE + f.header.len) {
        ++m_formatErrors;
        emit formatError(tr("Длина не совпадает: заявлено %1, получено %2")
                             .arg(f.header.len).arg(datagram.size() - HEADER_SIZE));
        return;
    }

    QByteArray zeroCrc = datagram;
    zeroCrc[CRC_OFFSET] = 0;
    zeroCrc[CRC_OFFSET + 1] = 0;
    const quint16 calc = frameCrc(zeroCrc);
    if (calc != f.header.checksum) {
        ++m_crcErrors;
        emit crcError(f.header.sysid, calc, f.header.checksum);
        return;
    }

    f.payload = datagram.mid(HEADER_SIZE);

    // учёт потерь по 16-битному seq
    const auto it = m_lastSeq.constFind(f.header.sysid);
    if (it != m_lastSeq.constEnd()) {
        const quint16 gap = quint16(f.header.seq - it.value() - 1);
        if (gap > 0 && gap < 1000)        // больше — перезапуск отправителя, не потери
            emit packetsLost(f.header.sysid, gap);
    }
    m_lastSeq[f.header.sysid] = f.header.seq;

    if (f.header.version > VERSION_1 && f.header.msgid == MSG_TELEMETRY
        && f.payload.size() > PAYLOAD_TELEMETRY_V1) {
        emit newerVersionFrame(f.header.sysid, f.header.version, f.payload.size() - PAYLOAD_TELEMETRY_V1);
    }

    ++m_framesOk;
    emit frameReceived(f);
}
