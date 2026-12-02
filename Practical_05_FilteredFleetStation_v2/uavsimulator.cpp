#include "uavsimulator.h"

#include "mavlinkmessageparser.h"

#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QUdpSocket>
#include <QtMath>

namespace {
constexpr int TICK_MS = 100;            // 10 Гц
constexpr double EARTH_R = 6378137.0;
// циклическая смена режимов (ArduCopter custom_mode): AUTO -> LOITER -> GUIDED -> AUTO
constexpr quint32 MODE_STABILIZE = 0;
constexpr quint32 MODE_AUTO = 3;
constexpr quint32 MODE_GUIDED = 4;
constexpr quint32 MODE_LOITER = 5;
constexpr quint32 MODE_RTL = 6;
constexpr int MODE_PERIOD_TICKS = 200;  // смена режима каждые 20 с
}

UavSimulator::UavSimulator(quint8 sysid, QObject *parent)
    : QObject(parent)
    , m_sysid(sysid)
    , m_parser(new MavlinkMessageParser(this))
{
    // у каждого аппарата своя «точка старта», чтобы маркеры не накладывались
    m_baseLat = 55.7520 + 0.0025 * ((sysid - 1) % 4);
    m_baseLon = 37.6175 + 0.0040 * ((sysid - 1) / 4);

    m_timer.setInterval(TICK_MS);
    connect(&m_timer, &QTimer::timeout, this, &UavSimulator::tick);
    connect(m_parser, &MavlinkMessageParser::messageParsed, this, &UavSimulator::handleMessage);
}

UavSimulator::~UavSimulator()
{
    stop();
}

bool UavSimulator::start(const QHostAddress &gcsHost, quint16 gcsPort)
{
    if (isRunning())
        return true;

    m_gcsHost = gcsHost;
    m_gcsPort = gcsPort;

    m_socket = new QUdpSocket(this);
    // порт 0 — ОС выдаёт свободный порт: у каждого экземпляра свой порт-отправитель
    if (!m_socket->bind(QHostAddress::AnyIPv4, 0)) {
        delete m_socket;
        m_socket = nullptr;
        return false;
    }
    connect(m_socket, &QUdpSocket::readyRead, this, &UavSimulator::readCommands);

    m_tick = 0;
    m_modeTicks = 0;
    m_gyroDrift = 0.0;
    m_clock.start();
    m_timer.start();
    sendHeartbeat();
    emit started(m_sysid, m_socket->localPort());
    return true;
}

void UavSimulator::stop()
{
    if (!isRunning())
        return;
    m_timer.stop();
    m_socket->close();
    m_socket->deleteLater();
    m_socket = nullptr;
    emit stopped(m_sysid);
}

bool UavSimulator::isRunning() const
{
    return m_socket != nullptr && m_timer.isActive();
}

quint16 UavSimulator::localPort() const
{
    return m_socket ? m_socket->localPort() : 0;
}

void UavSimulator::tick()
{
    ++m_tick;

    // автоматическая смена режима (для проверки flightModeChanged)
    if (m_armed && ++m_modeTicks >= MODE_PERIOD_TICKS) {
        m_modeTicks = 0;
        switch (m_mode) {
        case MODE_AUTO: m_mode = MODE_LOITER; break;
        case MODE_LOITER: m_mode = MODE_GUIDED; break;
        default: m_mode = MODE_AUTO; break;
        }
    }

    sendTelemetry();
    if (m_tick % 10 == 0)
        sendHeartbeat();
}

void UavSimulator::sendHeartbeat()
{
    Mavlink::Heartbeat hb;
    hb.customMode = m_mode;
    hb.baseMode = m_armed ? 0x80 | 0x01 : 0x01; // MAV_MODE_FLAG_SAFETY_ARMED | CUSTOM_MODE
    hb.systemStatus = m_armed ? 4 : 3;          // ACTIVE / STANDBY
    sendMessage(Mavlink::MSG_HEARTBEAT, Mavlink::packHeartbeat(hb));
}

void UavSimulator::sendTelemetry()
{
    const double t = m_clock.elapsed() / 1000.0;
    auto *rng = QRandomGenerator::global();

    // --- траектория: окружность радиусом 150 м вокруг точки старта ---
    const double radius = 150.0;
    const double omega = 0.05 + 0.01 * (m_sysid % 3); // рад/с
    const double ang = omega * t;
    const double north = radius * qSin(ang);
    const double east = radius * qCos(ang);
    const double lat = m_baseLat + qRadiansToDegrees(north / EARTH_R);
    const double lon = m_baseLon + qRadiansToDegrees(east / (EARTH_R * qCos(qDegreesToRadians(m_baseLat))));

    // --- высота: плавный набор + синусоида; «истинное» значение известно эмулятору ---
    const double climb = qMin(t / 10.0, 1.0);
    m_trueAltitude = climb * (30.0 + 10.0 * m_sysid) + 10.0 * qSin(0.1 * t);

    // имитация шума: m_altitude += (rand - 0.5) * 2.0  -> ±1 м вокруг истинной высоты
    m_altitude = m_trueAltitude;
    m_altitude += (rng->generateDouble() - 0.5) * 2.0 * m_noise;

    Mavlink::GlobalPositionInt pos;
    pos.timeBootMs = static_cast<quint32>(m_clock.elapsed());
    pos.lat = static_cast<qint32>(qRound64(lat * 1e7));
    pos.lon = static_cast<qint32>(qRound64(lon * 1e7));
    pos.alt = static_cast<qint32>(qRound64(m_altitude * 1000.0));
    pos.relativeAlt = static_cast<qint32>(qRound64(m_trueAltitude * 1000.0));
    pos.vx = static_cast<qint16>(radius * omega * qCos(ang) * 100.0);
    pos.vy = static_cast<qint16>(-radius * omega * qSin(ang) * 100.0);
    pos.hdg = static_cast<quint16>(std::fmod(qRadiansToDegrees(-ang) + 360.0, 360.0) * 100.0);
    sendMessage(Mavlink::MSG_GLOBAL_POSITION_INT, Mavlink::packGlobalPositionInt(pos));

    // --- крен: гироскоп с дрейфом + шумный акселерометр ---
    const double trueRoll = qDegreesToRadians(15.0) * qSin(0.5 * t);
    const double trueRollRate = qDegreesToRadians(15.0) * 0.5 * qCos(0.5 * t);
    m_gyroDrift += qDegreesToRadians(0.001);                       // смещение растёт на 0.001 °/с за тик
    const double gyroRate = trueRollRate + m_gyroDrift;
    const double accelRoll = trueRoll + qDegreesToRadians((rng->generateDouble() - 0.5) * 6.0); // ±3°

    Mavlink::Attitude att;
    att.timeBootMs = pos.timeBootMs;
    att.roll = static_cast<float>(accelRoll);
    att.rollspeed = static_cast<float>(gyroRate);
    att.pitch = static_cast<float>(trueRoll);   // в учебных целях: истинный крен для сравнения
    att.yaw = static_cast<float>(-ang);
    sendMessage(Mavlink::MSG_ATTITUDE, Mavlink::packAttitude(att));
}

void UavSimulator::sendMessage(quint8 msgid, const QByteArray &payload)
{
    if (!m_socket)
        return;

    Mavlink::Message msg;
    msg.seq = m_seq++;
    msg.sysid = m_sysid;
    msg.compid = m_compid;
    msg.msgid = msgid;
    msg.payload = payload;

    // имитация потерь: seq увеличен, а пакет не отправлен — НСУ увидит разрыв
    if (m_lossPercent > 0 && QRandomGenerator::global()->bounded(100) < m_lossPercent)
        return;

    m_socket->writeDatagram(Mavlink::encode(msg), m_gcsHost, m_gcsPort);
}

void UavSimulator::readCommands()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_socket->receiveDatagram();
        m_parser->feed(dg.data());
    }
}

void UavSimulator::handleMessage(const Mavlink::Message &msg)
{
    if (msg.msgid != Mavlink::MSG_COMMAND_LONG)
        return;

    Mavlink::CommandLong cmd;
    if (!Mavlink::unpack(msg.payload, cmd) || cmd.targetSystem != m_sysid)
        return;

    quint8 result = Mavlink::RESULT_ACCEPTED;
    switch (cmd.command) {
    case Mavlink::CMD_COMPONENT_ARM_DISARM:
        m_armed = cmd.param[0] > 0.5f;
        m_mode = m_armed ? MODE_AUTO : MODE_STABILIZE;
        m_modeTicks = 0;
        break;
    case Mavlink::CMD_NAV_RETURN_TO_LAUNCH:
        if (m_armed) {
            m_mode = MODE_RTL;
            m_modeTicks = 0;
        } else {
            result = Mavlink::RESULT_DENIED; // нельзя вернуться домой без арминга
        }
        break;
    default:
        result = Mavlink::RESULT_UNSUPPORTED;
        break;
    }

    Mavlink::CommandAck ack;
    ack.command = cmd.command;
    ack.result = result;
    sendMessage(Mavlink::MSG_COMMAND_ACK, Mavlink::packCommandAck(ack));
    sendHeartbeat(); // сразу сообщаем новый режим
    emit commandHandled(m_sysid, cmd.command, result);
}
