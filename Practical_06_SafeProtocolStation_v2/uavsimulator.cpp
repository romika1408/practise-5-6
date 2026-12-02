#include "uavsimulator.h"

#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QUdpSocket>
#include <QtMath>

using namespace MyProtocol;

namespace {
constexpr int TICK_MS = 100;                  // 10 Гц
constexpr double DT = TICK_MS / 1000.0;
constexpr double HOME_LAT = 55.7520, HOME_LON = 37.6175;
constexpr double EARTH_R = 6378137.0;
constexpr double CLIMB_RATE = 3.0, DESCENT_RATE = 1.5, CRUISE_SPEED = 8.0, ORBIT_R = 120.0;
}

UavSimulator::UavSimulator(QObject *parent)
    : QObject(parent)
    , m_parser(new MyProtocolParser(this))
{
    m_timer.setInterval(TICK_MS);
    connect(&m_timer, &QTimer::timeout, this, &UavSimulator::onTimer);
    connect(m_parser, &MyProtocolParser::frameReceived, this, &UavSimulator::handleFrame);
    connect(m_parser, &MyProtocolParser::crcError, this, [this](quint8, quint16, quint16) {
        emit logMessage(tr("Отброшен кадр от НСУ с ошибкой CRC"));
    });
    m_clock.start();
}

UavSimulator::~UavSimulator()
{
    stop();
}

bool UavSimulator::start(quint16 listenPort)
{
    if (isRunning())
        return true;
    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, listenPort)) {
        emit logMessage(tr("Не удалось открыть порт %1: %2").arg(listenPort).arg(m_socket->errorString()));
        delete m_socket;
        m_socket = nullptr;
        return false;
    }
    connect(m_socket, &QUdpSocket::readyRead, this, &UavSimulator::readDatagrams);
    m_registered = false;
    m_parser->resetSequence(GCS_SYSID);
    emit registrationChanged(false, QString());
    m_timer.start();
    emit logMessage(tr("Эмулятор sysid %1 запущен на порту %2 — ожидание регистрации НСУ").arg(m_sysid).arg(listenPort));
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
    m_registered = false;
    emit registrationChanged(false, QString());
    emit logMessage(tr("Эмулятор остановлен (передача прекращена)"));
}

// ---------------- имитация отказов ----------------
void UavSimulator::injectCorruptCoordinates(int packets)
{
    m_corruptCoords = qMax(1, packets);
    emit logMessage(tr("Следующие %1 пакет(а) — широта 999.0").arg(m_corruptCoords));
}

void UavSimulator::injectAltitudeJump()
{
    m_altJump = true;
    emit logMessage(tr("Следующий пакет — скачок высоты на +800 м"));
}

void UavSimulator::corruptNextPacket()
{
    m_corruptNext = true;
    emit logMessage(tr("Следующий пакет телеметрии будет повреждён (инверсия байта)"));
}

void UavSimulator::dropNextPackets(int count)
{
    m_dropNext = count;
    emit logMessage(tr("Следующие %1 пакета не будут отправлены (seq продолжит расти)").arg(count));
}

void UavSimulator::injectSourceMismatch(int seconds)
{
    m_mismatchTicks = seconds * 1000 / TICK_MS;
    emit logMessage(tr("GNSS расходится с барометром на 80 м в течение %1 с").arg(seconds));
}

void UavSimulator::setSensorFault(bool fault)
{
    m_sensorFault = fault;
    emit logMessage(fault ? tr("ОТКАЗ СЕНСОРА: флаг передаётся в HEARTBEAT") : tr("Отказ сенсора устранён"));
    if (m_registered)
        sendHeartbeat();
}

// ---------------- приём ----------------
void UavSimulator::readDatagrams()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_socket->receiveDatagram();
        if (dg.isValid() && !dg.data().isEmpty())   // пустая датаграмма — ICMP-уведомление Windows
            m_parser->parseDatagram(dg.data());
    }
}

void UavSimulator::handleFrame(const Frame &frame)
{
    if (frame.header.msgid == MSG_REGISTRATION) {
        Registration r;
        if (!unpack(frame.payload, r))
            return;
        const QHostAddress host(r.ipv4);
        const bool changed = !m_registered || host != m_gcsHost || r.port != m_gcsPort;
        m_gcsHost = host;
        m_gcsPort = r.port;
        if (changed) {
            m_registered = true;
            emit registrationChanged(true, QStringLiteral("%1:%2").arg(host.toString()).arg(r.port));
            emit logMessage(tr("Регистрация НСУ %1:%2 — начинаю передачу телеметрии").arg(host.toString()).arg(r.port));
            sendAck(CMD_REGISTRATION, RESULT_ACCEPTED);   // рукопожатие
        }
        return;
    }
    if (frame.header.msgid == MSG_COMMAND) {
        CommandMsg cmd;
        if (unpack(frame.payload, cmd) && cmd.targetSysid == m_sysid)
            handleCommand(cmd);
    }
}

void UavSimulator::handleCommand(const CommandMsg &cmd)
{
    if (!m_registered)
        return;

    // Ненадёжный канал: команда «не дошла» — ни выполнения, ни ACK
    const bool lost = m_ackPolicy == AckPolicy::Never
                      || (m_ackPolicy == AckPolicy::Half && QRandomGenerator::global()->bounded(2) == 0);
    if (lost) {
        emit logMessage(tr("Команда %1 (попытка %2) потеряна в канале — ответа не будет")
                            .arg(commandName(cmd.command)).arg(cmd.attempt));
        return;
    }

    quint8 result = RESULT_ACCEPTED;
    const quint8 s = m_state;
    switch (cmd.command) {
    case CMD_ARM:
        if (s == VS_IDLE) setState(VS_ARMED);
        else if (s != VS_ARMED) result = RESULT_DENIED;
        break;
    case CMD_DISARM:
        if (s == VS_ARMED) setState(VS_IDLE);
        else if (s != VS_IDLE) result = RESULT_DENIED;
        break;
    case CMD_TAKEOFF:
        if (s == VS_ARMED) {
            m_targetAlt = qBound(5.0, double(cmd.param), 200.0);
            setState(VS_TAKEOFF);
        } else if (s != VS_TAKEOFF && s != VS_CRUISE) {
            result = RESULT_DENIED;   // повтор уже выполненной команды — подтверждаем повторно
        }
        break;
    case CMD_RTL:
        if (s == VS_TAKEOFF || s == VS_CRUISE) setState(VS_RTL);
        else if (s != VS_RTL) result = RESULT_DENIED;
        break;
    case CMD_LAND:
        if (s == VS_TAKEOFF || s == VS_CRUISE || s == VS_RTL) setState(VS_LAND);
        else if (s == VS_ARMED) setState(VS_IDLE);   // на земле посадка = выключение двигателей
        else if (s != VS_LAND && s != VS_IDLE) result = RESULT_DENIED;
        break;
    case CMD_REQUEST_PARAMS:
        emit logMessage(tr("Запрос параметров: target_alt=%1 м, версия протокола %2").arg(m_targetAlt).arg(m_version));
        break;
    default:
        result = RESULT_UNSUPPORTED;
        break;
    }
    emit logMessage(tr("Команда %1 (попытка %2) -> %3").arg(commandName(cmd.command)).arg(cmd.attempt).arg(resultName(result)));
    sendAck(cmd.command, result);
    sendHeartbeat();
}

void UavSimulator::setState(quint8 s)
{
    if (s == m_state)
        return;
    m_state = s;
    emit stateChanged(s);
    emit logMessage(tr("Состояние борта: %1").arg(vehicleStateName(s)));
}

// ---------------- полёт ----------------
void UavSimulator::onTimer()
{
    ++m_tick;
    switch (m_state) {
    case VS_IDLE:
    case VS_ARMED:
        m_alt = 0.0;
        m_speed = 0.0;
        break;
    case VS_TAKEOFF:
        m_alt = qMin(m_targetAlt, m_alt + CLIMB_RATE * DT);
        m_speed = CLIMB_RATE;
        if (m_alt >= m_targetAlt - 0.01) {
            m_orbitAngle = std::atan2(m_north, m_east);
            setState(VS_CRUISE);
        }
        break;
    case VS_CRUISE: {
        // выходим на орбиту вокруг точки старта
        m_orbitAngle += CRUISE_SPEED / ORBIT_R * DT;
        const double tn = ORBIT_R * qSin(m_orbitAngle), te = ORBIT_R * qCos(m_orbitAngle);
        const double dn = tn - m_north, de = te - m_east, d = std::hypot(dn, de);
        const double step = qMin(d, CRUISE_SPEED * 1.5 * DT);
        if (d > 1e-6) { m_north += dn / d * step; m_east += de / d * step; }
        m_speed = CRUISE_SPEED;
        break;
    }
    case VS_RTL: {
        const double d = std::hypot(m_north, m_east);
        const double step = qMin(d, CRUISE_SPEED * DT);
        if (d > 1e-6) { m_north -= m_north / d * step; m_east -= m_east / d * step; }
        m_speed = CRUISE_SPEED;
        if (d < 1.0)
            setState(VS_LAND);
        break;
    }
    case VS_LAND:
        m_alt = qMax(0.0, m_alt - DESCENT_RATE * DT);
        m_speed = DESCENT_RATE;
        if (m_alt <= 0.0)
            setState(VS_IDLE);   // посадка завершена, двигатели выключены
        break;
    }

    const double lat = HOME_LAT + qRadiansToDegrees(m_north / EARTH_R);
    const double lon = HOME_LON + qRadiansToDegrees(m_east / (EARTH_R * qCos(qDegreesToRadians(HOME_LAT))));
    emit tick(m_alt, lat, lon);

    if (!m_registered)
        return;   // без регистрации НСУ телеметрия не отправляется
    sendTelemetry();
    if (m_tick % 10 == 0)
        sendHeartbeat();
}

void UavSimulator::sendHeartbeat()
{
    Heartbeat hb;
    hb.state = m_state;
    hb.flags = (m_sensorFault ? FLAG_SENSOR_FAULT : 0) | (m_state != VS_IDLE ? FLAG_ARMED : 0);
    hb.battery = quint8(qMax<qint64>(20, 100 - m_clock.elapsed() / 60000));
    sendFrame(MSG_HEARTBEAT, packHeartbeat(hb));
}

void UavSimulator::sendTelemetry()
{
    auto *rng = QRandomGenerator::global();
    Telemetry t;
    t.timeMs = quint32(m_clock.elapsed());
    t.lat = HOME_LAT + qRadiansToDegrees(m_north / EARTH_R);
    t.lon = HOME_LON + qRadiansToDegrees(m_east / (EARTH_R * qCos(qDegreesToRadians(HOME_LAT))));
    t.altBaro = float(qMax(0.0, m_alt + (rng->generateDouble() - 0.5) * 0.4));
    t.altGnss = float(qMax(0.0, m_alt + (rng->generateDouble() - 0.5) * 1.0));
    t.speed = float(m_speed);
    t.batteryVoltage = float(16.8 - m_clock.elapsed() / 600000.0);

    if (m_corruptCoords > 0) {
        --m_corruptCoords;
        t.lat = 999.0;                       // «Испортить координаты»
    }
    if (m_altJump) {
        m_altJump = false;
        t.altBaro += 800.0f;                 // «Прыжок высоты»
        t.altGnss += 800.0f;
    }
    if (m_mismatchTicks > 0) {
        --m_mismatchTicks;
        t.altGnss += 80.0f;                  // рассогласование источников
    }
    sendFrame(MSG_TELEMETRY, packTelemetry(t, m_version), m_version);
}

void UavSimulator::sendAck(quint16 command, quint8 result)
{
    CommandAck ack;
    ack.command = command;
    ack.result = result;
    sendFrame(MSG_COMMAND_ACK, packCommandAck(ack));
}

void UavSimulator::sendFrame(quint8 msgid, const QByteArray &payload, quint8 version)
{
    if (!m_socket || !m_registered)
        return;
    QByteArray frame = encodeFrame(version, m_seq++, m_sysid, msgid, payload);

    if (msgid == MSG_TELEMETRY && m_dropNext > 0) {
        --m_dropNext;                        // имитация потери: seq израсходован, пакет не ушёл
        return;
    }
    if (msgid == MSG_TELEMETRY && m_corruptNext) {
        m_corruptNext = false;
        frame[HEADER_SIZE + 5] = char(~quint8(frame.at(HEADER_SIZE + 5)));   // CRC уже посчитан
    }
    m_socket->writeDatagram(frame, m_gcsHost, m_gcsPort);
    ++m_sent;
}
