#ifndef MAVLINKMANAGER_H
#define MAVLINKMANAGER_H

#include "myprotocolparser.h"

#include <QHostAddress>
#include <QObject>
#include <QTimer>

class QUdpSocket;

// Сетевой слой НСУ (в методичке — MavlinkManager или MyProtocolManager).
// Работает по собственному протоколу MyProtocol: приём UDP, разбор/проверка CRC,
// отправка команд и периодическая регистрация НСУ на борту (CMD_REGISTRATION).
// О валидации, модели состояний и GUI ничего не знает.
class MavlinkManager : public QObject
{
    Q_OBJECT
public:
    explicit MavlinkManager(QObject *parent = nullptr);

    bool start(quint16 listenPort, const QHostAddress &vehicleHost, quint16 vehiclePort);
    void stop();
    bool isRunning() const { return m_socket != nullptr; }
    quint16 listenPort() const { return m_listenPort; }

    const MyProtocolParser *parser() const { return m_parser; }

public slots:
    bool sendCommand(quint8 sysid, quint16 command, float param, int attempt);
    void sendRegistration();

signals:
    void packetReceived(quint8 sysid);       // любой корректный кадр (для LinkMonitor)
    void heartbeatReceived(quint8 sysid, const MyProtocol::Heartbeat &hb);
    void telemetryReceived(quint8 sysid, const MyProtocol::Telemetry &t, quint8 version);
    void commandAckReceived(quint8 sysid, quint16 command, quint8 result);
    void registrationConfirmed(quint8 sysid);
    void crcError(quint8 sysid, quint16 expected, quint16 received);
    void formatError(const QString &reason);
    void packetsLost(quint8 sysid, int count);
    void newerVersionFrame(quint8 sysid, quint8 version, int extraBytes);
    void networkError(const QString &reason);

private slots:
    void readPendingDatagrams();
    void handleFrame(const MyProtocol::Frame &frame);

private:
    void sendFrame(quint8 msgid, const QByteArray &payload);

    QUdpSocket *m_socket = nullptr;
    MyProtocolParser *m_parser;
    QTimer m_registrationTimer;
    QHostAddress m_vehicleHost = QHostAddress::LocalHost;
    quint16 m_vehiclePort = 14600;
    quint16 m_listenPort = 14550;
    quint16 m_txSeq = 0;
};

#endif // MAVLINKMANAGER_H
