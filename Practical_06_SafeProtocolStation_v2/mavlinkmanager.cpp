#include "mavlinkmanager.h"

#include <QNetworkDatagram>
#include <QUdpSocket>

using namespace MyProtocol;

MavlinkManager::MavlinkManager(QObject *parent)
    : QObject(parent)
    , m_parser(new MyProtocolParser(this))
{
    connect(m_parser, &MyProtocolParser::frameReceived, this, &MavlinkManager::handleFrame);
    connect(m_parser, &MyProtocolParser::crcError, this, &MavlinkManager::crcError);
    connect(m_parser, &MyProtocolParser::formatError, this, &MavlinkManager::formatError);
    connect(m_parser, &MyProtocolParser::packetsLost, this, &MavlinkManager::packetsLost);
    connect(m_parser, &MyProtocolParser::newerVersionFrame, this, &MavlinkManager::newerVersionFrame);

    // НСУ регулярно сообщает борту свой адрес: без регистрации борт молчит
    m_registrationTimer.setInterval(1000);
    connect(&m_registrationTimer, &QTimer::timeout, this, &MavlinkManager::sendRegistration);
}

bool MavlinkManager::start(quint16 listenPort, const QHostAddress &vehicleHost, quint16 vehiclePort)
{
    stop();
    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, listenPort)) {
        emit networkError(tr("Не удалось открыть UDP-порт %1: %2").arg(listenPort).arg(m_socket->errorString()));
        delete m_socket;
        m_socket = nullptr;
        return false;
    }
    m_listenPort = listenPort;
    m_vehicleHost = vehicleHost;
    m_vehiclePort = vehiclePort;
    connect(m_socket, &QUdpSocket::readyRead, this, &MavlinkManager::readPendingDatagrams);
    sendRegistration();
    m_registrationTimer.start();
    return true;
}

void MavlinkManager::stop()
{
    m_registrationTimer.stop();
    if (!m_socket)
        return;
    m_socket->close();
    m_socket->deleteLater();
    m_socket = nullptr;
}

void MavlinkManager::readPendingDatagrams()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_socket->receiveDatagram();
        // Windows: ICMP «порт недоступен» (борт ещё не запущен) приходит пустой датаграммой —
        // это не пакет протокола, отбраковывать его как ошибку формата нельзя
        if (!dg.isValid() || dg.data().isEmpty())
            continue;
        m_parser->parseDatagram(dg.data());
    }
}

void MavlinkManager::handleFrame(const Frame &frame)
{
    const quint8 sysid = frame.header.sysid;
    emit packetReceived(sysid);

    switch (frame.header.msgid) {
    case MSG_HEARTBEAT: {
        Heartbeat hb;
        if (unpack(frame.payload, hb))
            emit heartbeatReceived(sysid, hb);
        break;
    }
    case MSG_TELEMETRY: {
        Telemetry t;
        if (unpack(frame.payload, t))
            emit telemetryReceived(sysid, t, frame.header.version);
        else
            emit formatError(tr("Телеметрия: короткая нагрузка %1 байт").arg(frame.payload.size()));
        break;
    }
    case MSG_COMMAND_ACK: {
        CommandAck ack;
        if (!unpack(frame.payload, ack))
            break;
        if (ack.command == CMD_REGISTRATION)
            emit registrationConfirmed(sysid);
        else
            emit commandAckReceived(sysid, ack.command, ack.result);
        break;
    }
    default:
        break;   // неизвестный тип — молча пропускаем (совместимость с будущими версиями)
    }
}

void MavlinkManager::sendFrame(quint8 msgid, const QByteArray &payload)
{
    if (!m_socket)
        return;
    const QByteArray frame = encodeFrame(VERSION_1, m_txSeq++, GCS_SYSID, msgid, payload);
    m_socket->writeDatagram(frame, m_vehicleHost, m_vehiclePort);
}

bool MavlinkManager::sendCommand(quint8 sysid, quint16 command, float param, int attempt)
{
    if (!m_socket)
        return false;
    CommandMsg c;
    c.command = command;
    c.param = param;
    c.targetSysid = sysid;
    c.attempt = quint8(attempt);
    sendFrame(MSG_COMMAND, packCommand(c));
    return true;
}

void MavlinkManager::sendRegistration()
{
    Registration r;
    r.ipv4 = QHostAddress(QHostAddress::LocalHost).toIPv4Address();
    r.port = m_listenPort;
    sendFrame(MSG_REGISTRATION, packRegistration(r));
}
