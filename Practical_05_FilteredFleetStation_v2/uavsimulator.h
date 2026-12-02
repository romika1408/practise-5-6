#ifndef UAVSIMULATOR_H
#define UAVSIMULATOR_H

#include <QElapsedTimer>
#include <QHostAddress>
#include <QObject>
#include <QTimer>

class QUdpSocket;
class MavlinkMessageParser;
namespace Mavlink { struct Message; }

// Эмулятор БПЛА: 10 Гц GLOBAL_POSITION_INT + ATTITUDE, 1 Гц HEARTBEAT.
// Высота зашумлена (±1 м), «истинная» высота передаётся в relative_alt.
// Гироскоп крена дрейфует (drift += 0.001 °/с за тик), акселерометр — шумный (±3°).
// Каждый экземпляр использует собственный UDP-порт отправителя.
class UavSimulator : public QObject
{
    Q_OBJECT
public:
    explicit UavSimulator(quint8 sysid, QObject *parent = nullptr);
    ~UavSimulator() override;

    bool start(const QHostAddress &gcsHost = QHostAddress::LocalHost, quint16 gcsPort = 14550);
    void stop();
    bool isRunning() const;

    quint8 sysid() const { return m_sysid; }
    quint16 localPort() const;

    void setNoiseAmplitude(double meters) { m_noise = meters; }
    void setPacketLossPercent(int percent) { m_lossPercent = percent; }

signals:
    void started(quint8 sysid, quint16 localPort);
    void stopped(quint8 sysid);
    void commandHandled(quint8 sysid, quint16 command, quint8 result);

private slots:
    void tick();
    void readCommands();

private:
    void sendHeartbeat();
    void sendTelemetry();
    void sendMessage(quint8 msgid, const QByteArray &payload);
    void handleMessage(const Mavlink::Message &msg);

    quint8 m_sysid;
    quint8 m_compid = 1;
    quint8 m_seq = 0;

    QUdpSocket *m_socket = nullptr;
    MavlinkMessageParser *m_parser = nullptr;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QHostAddress m_gcsHost;
    quint16 m_gcsPort = 14550;

    int m_tick = 0;
    double m_noise = 1.0;      // амплитуда шума высоты, м
    int m_lossPercent = 0;     // имитация потерь пакетов

    // состояние полёта
    double m_baseLat;
    double m_baseLon;
    double m_altitude = 0.0;       // измеренная высота (с шумом)
    double m_trueAltitude = 0.0;
    double m_gyroDrift = 0.0;      // рад/с
    bool m_armed = true;
    quint32 m_mode = 3;            // AUTO
    int m_modeTicks = 0;
};

#endif // UAVSIMULATOR_H
