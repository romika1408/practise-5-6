#ifndef UAVSIMULATOR_H
#define UAVSIMULATOR_H

#include "myprotocolparser.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QObject>
#include <QTimer>

class QUdpSocket;

// Эмулятор БПЛА по протоколу MyProtocol.
//  * Полудуплексный канал (вариант 3 задания 4): эмулятор не знает адрес НСУ и
//    молчит, пока не получит CMD_REGISTRATION с адресом и портом станции.
//  * Отвечает на команды с настраиваемой надёжностью (всегда / 50 % / никогда).
//  * Имитация отказов: испорченные координаты, скачок высоты, повреждённый байт,
//    потеря пакетов, рассогласование баро/GNSS, отказ сенсора, версия протокола 2.
class UavSimulator : public QObject
{
    Q_OBJECT
public:
    enum class AckPolicy { Always, Half, Never };

    explicit UavSimulator(QObject *parent = nullptr);
    ~UavSimulator() override;

    bool start(quint16 listenPort);
    void stop();
    bool isRunning() const { return m_socket != nullptr; }
    bool isRegistered() const { return m_registered; }

    void setSysid(quint8 sysid) { m_sysid = sysid; }
    quint8 sysid() const { return m_sysid; }
    void setAckPolicy(AckPolicy p) { m_ackPolicy = p; }
    void setProtocolVersion(quint8 v) { m_version = v; }
    quint8 state() const { return m_state; }
    double altitude() const { return m_alt; }
    quint16 seq() const { return m_seq; }
    quint64 sentCount() const { return m_sent; }

public slots:
    void injectCorruptCoordinates(int packets);   // широта 999.0
    void injectAltitudeJump();                    // +800 м за один тик
    void corruptNextPacket();                     // инверсия байта нагрузки после CRC
    void dropNextPackets(int count);              // seq растёт, пакеты не уходят
    void injectSourceMismatch(int seconds);       // GNSS +80 м относительно баро
    void setSensorFault(bool fault);

signals:
    void logMessage(const QString &text);
    void registrationChanged(bool registered, const QString &gcsAddress);
    void stateChanged(quint8 state);
    void tick(double alt, double lat, double lon);

private slots:
    void onTimer();
    void readDatagrams();
    void handleFrame(const MyProtocol::Frame &frame);

private:
    void handleCommand(const MyProtocol::CommandMsg &cmd);
    void sendAck(quint16 command, quint8 result);
    void sendHeartbeat();
    void sendTelemetry();
    void sendFrame(quint8 msgid, const QByteArray &payload, quint8 version = MyProtocol::VERSION_1);
    void setState(quint8 s);

    QUdpSocket *m_socket = nullptr;
    MyProtocolParser *m_parser;
    QTimer m_timer;
    QElapsedTimer m_clock;

    quint8 m_sysid = 1;
    quint8 m_version = MyProtocol::VERSION_1;
    quint16 m_seq = 0;
    quint64 m_sent = 0;
    AckPolicy m_ackPolicy = AckPolicy::Always;

    bool m_registered = false;
    QHostAddress m_gcsHost;
    quint16 m_gcsPort = 0;

    // полёт (локальные координаты относительно точки старта, м)
    quint8 m_state = MyProtocol::VS_IDLE;
    double m_north = 0.0, m_east = 0.0, m_alt = 0.0, m_speed = 0.0;
    double m_targetAlt = 30.0;
    double m_orbitAngle = 0.0;
    int m_tick = 0;

    // имитация отказов
    int m_corruptCoords = 0;
    bool m_altJump = false;
    bool m_corruptNext = false;
    int m_dropNext = 0;
    int m_mismatchTicks = 0;
    bool m_sensorFault = false;
};

#endif // UAVSIMULATOR_H
