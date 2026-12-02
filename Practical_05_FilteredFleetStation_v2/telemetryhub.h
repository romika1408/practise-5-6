#ifndef TELEMETRYHUB_H
#define TELEMETRYHUB_H

#include <QHostAddress>
#include <QObject>

class QUdpSocket;

// Издатель «публикация — подписка»: не знает своих получателей,
// каждый подписчик получает копию сигнала broadcast.
class TelemetryHub : public QObject
{
    Q_OBJECT
public:
    explicit TelemetryHub(QObject *parent = nullptr);

    quint64 publishedCount() const { return m_published; }

public slots:
    void publish(quint8 sysid, double lat, double lon, double alt);

signals:
    void broadcast(quint8 sysid, double lat, double lon, double alt);

private:
    quint64 m_published = 0;
};

// Учебный вариант MQTT-публикации на QUdpSocket (брокера в аудитории нет):
// датаграмма = "<топик> <JSON>", топик uav/<sysid>/telemetry.
// Это подписчик хаба — модель и сетевой слой о нём не знают.
class UdpTelemetryPublisher : public QObject
{
    Q_OBJECT
public:
    explicit UdpTelemetryPublisher(QObject *parent = nullptr);

    void setTarget(const QHostAddress &host, quint16 port);
    void setEnabled(bool enabled) { m_enabled = enabled; }
    bool isEnabled() const { return m_enabled; }
    quint64 sentCount() const { return m_sent; }

    static QString topicFor(quint8 sysid);

public slots:
    void onBroadcast(quint8 sysid, double lat, double lon, double alt);

signals:
    void messageSent(const QString &topic, quint64 total);

private:
    QUdpSocket *m_socket;
    QHostAddress m_host = QHostAddress::LocalHost;
    quint16 m_port = 14560;
    bool m_enabled = true;
    quint64 m_sent = 0;
};

#endif // TELEMETRYHUB_H
