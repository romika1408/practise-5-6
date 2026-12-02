#ifndef MAVLINKMANAGER_H
#define MAVLINKMANAGER_H

#include <QHash>
#include <QHostAddress>
#include <QObject>

class QUdpSocket;
class MavlinkMessageParser;
namespace Mavlink { struct Message; }

// Сетевой слой: UDP-приём, разбор MAVLink и раздача декодированных значений
// сигналами. О фильтрах, реестре парка и GUI ничего не знает.
class MavlinkManager : public QObject
{
    Q_OBJECT
public:
    explicit MavlinkManager(QObject *parent = nullptr);

    bool startListening(quint16 port = 14550);
    void stopListening();
    bool isListening() const;
    quint16 port() const { return m_port; }

    quint64 crcErrors() const;

public slots:
    // COMMAND_LONG конкретному аппарату (адрес берётся из последнего пакета от sysid)
    bool sendCommand(quint8 sysid, quint16 command, float param1 = 0.0f);

signals:
    // сырая (нефильтрованная) телеметрия + «истинная» высота эмулятора
    void telemetryReceived(quint8 sysid, double lat, double lon, double alt, double trueAlt);
    void attitudeReceived(quint8 sysid, double gyroRate, double accelRoll, double trueRoll,
                          quint32 timeBootMs);
    void heartbeatReceived(quint8 sysid, quint8 compid, quint32 customMode, quint8 baseMode);
    void packetReceived(quint8 sysid, quint8 compid, quint8 seq);
    void commandAckReceived(quint8 sysid, quint16 command, quint8 result);
    void listeningChanged(bool listening, quint16 port);
    void errorOccurred(const QString &message);

private slots:
    void readPendingDatagrams();
    void handleMessage(const Mavlink::Message &msg);

private:
    QUdpSocket *m_socket = nullptr;
    MavlinkMessageParser *m_parser = nullptr;
    quint16 m_port = 14550;
    quint8 m_txSeq = 0;

    struct Endpoint { QHostAddress host; quint16 port = 0; };
    QHash<quint8, Endpoint> m_endpoints;   // sysid -> адрес отправителя
    Endpoint m_lastSender;                 // отправитель текущей датаграммы
};

#endif // MAVLINKMANAGER_H
