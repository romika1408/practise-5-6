#include "mavlinkmanager.h"

#include "mavlinkmessageparser.h"

#include <QNetworkDatagram>
#include <QUdpSocket>

namespace {
constexpr quint8 GCS_SYSID = 255;
constexpr quint8 GCS_COMPID = 190;
}

MavlinkManager::MavlinkManager(QObject *parent)
    : QObject(parent)
    , m_parser(new MavlinkMessageParser(this))
{
    connect(m_parser, &MavlinkMessageParser::messageParsed, this, &MavlinkManager::handleMessage);
}

bool MavlinkManager::startListening(quint16 port)
{
    stopListening();

    m_socket = new QUdpSocket(this);
    if (!m_socket->bind(QHostAddress::AnyIPv4, port)) {
        emit errorOccurred(tr("Не удалось открыть UDP-порт %1: %2").arg(port).arg(m_socket->errorString()));
        delete m_socket;
        m_socket = nullptr;
        emit listeningChanged(false, port);
        return false;
    }
    m_port = port;
    connect(m_socket, &QUdpSocket::readyRead, this, &MavlinkManager::readPendingDatagrams);
    emit listeningChanged(true, port);
    return true;
}

void MavlinkManager::stopListening()
{
    if (!m_socket)
        return;
    m_socket->close();
    m_socket->deleteLater();
    m_socket = nullptr;
    m_parser->reset();
    m_endpoints.clear();
    emit listeningChanged(false, m_port);
}

bool MavlinkManager::isListening() const
{
    return m_socket != nullptr;
}

quint64 MavlinkManager::crcErrors() const
{
    return m_parser->crcErrors();
}

void MavlinkManager::readPendingDatagrams()
{
    while (m_socket && m_socket->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_socket->receiveDatagram();
        m_lastSender = {dg.senderAddress(), static_cast<quint16>(dg.senderPort())};
        m_parser->feed(dg.data());
    }
}

void MavlinkManager::handleMessage(const Mavlink::Message &msg)
{
    m_endpoints[msg.sysid] = m_lastSender;
    emit packetReceived(msg.sysid, msg.compid, msg.seq);

    switch (msg.msgid) {
    case Mavlink::MSG_HEARTBEAT: {
        Mavlink::Heartbeat hb;
        if (Mavlink::unpack(msg.payload, hb))
            emit heartbeatReceived(msg.sysid, msg.compid, hb.customMode, hb.baseMode);
        break;
    }
    case Mavlink::MSG_GLOBAL_POSITION_INT: {
        Mavlink::GlobalPositionInt p;
        if (Mavlink::unpack(msg.payload, p))
            emit telemetryReceived(msg.sysid, p.lat / 1e7, p.lon / 1e7,
                                   p.alt / 1000.0, p.relativeAlt / 1000.0);
        break;
    }
    case Mavlink::MSG_ATTITUDE: {
        Mavlink::Attitude a;
        if (Mavlink::unpack(msg.payload, a))
            emit attitudeReceived(msg.sysid, a.rollspeed, a.roll, a.pitch, a.timeBootMs);
        break;
    }
    case Mavlink::MSG_COMMAND_ACK: {
        Mavlink::CommandAck ack;
        if (Mavlink::unpack(msg.payload, ack))
            emit commandAckReceived(msg.sysid, ack.command, ack.result);
        break;
    }
    default:
        break;
    }
}

bool MavlinkManager::sendCommand(quint8 sysid, quint16 command, float param1)
{
    if (!m_socket || !m_endpoints.contains(sysid)) {
        emit errorOccurred(tr("Аппарат %1 недоступен для команды").arg(sysid));
        return false;
    }

    Mavlink::CommandLong cmd;
    cmd.command = command;
    cmd.param[0] = param1;
    cmd.targetSystem = sysid;
    cmd.targetComponent = 1;

    Mavlink::Message msg;
    msg.seq = m_txSeq++;
    msg.sysid = GCS_SYSID;
    msg.compid = GCS_COMPID;
    msg.msgid = Mavlink::MSG_COMMAND_LONG;
    msg.payload = Mavlink::packCommandLong(cmd);

    const Endpoint ep = m_endpoints.value(sysid);
    return m_socket->writeDatagram(Mavlink::encode(msg), ep.host, ep.port) > 0;
}
