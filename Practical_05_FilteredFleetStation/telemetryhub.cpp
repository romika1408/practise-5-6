#include "telemetryhub.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUdpSocket>

TelemetryHub::TelemetryHub(QObject *parent)
    : QObject(parent)
{
}

void TelemetryHub::publish(quint8 sysid, double lat, double lon, double alt)
{
    ++m_published;
    emit broadcast(sysid, lat, lon, alt); // все подписчики получают копию
}

// ---------------------------------------------------------------------------

UdpTelemetryPublisher::UdpTelemetryPublisher(QObject *parent)
    : QObject(parent)
    , m_socket(new QUdpSocket(this))
{
}

void UdpTelemetryPublisher::setTarget(const QHostAddress &host, quint16 port)
{
    m_host = host;
    m_port = port;
}

QString UdpTelemetryPublisher::topicFor(quint8 sysid)
{
    return QStringLiteral("uav/%1/telemetry").arg(sysid);
}

void UdpTelemetryPublisher::onBroadcast(quint8 sysid, double lat, double lon, double alt)
{
    if (!m_enabled)
        return;

    const QJsonObject obj {
        {"sysid", sysid},
        {"lat", lat}, {"lon", lon}, {"alt", alt},
        {"ts", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}
    };
    const QString topic = topicFor(sysid);
    const QByteArray datagram = topic.toUtf8() + ' ' + QJsonDocument(obj).toJson(QJsonDocument::Compact);

    if (m_socket->writeDatagram(datagram, m_host, m_port) > 0) {
        ++m_sent;
        emit messageSent(topic, m_sent);
    }
}
