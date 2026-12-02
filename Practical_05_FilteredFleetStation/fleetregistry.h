#ifndef FLEETREGISTRY_H
#define FLEETREGISTRY_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QPointF>
#include <QTimer>
#include <QVector>

// Реестр парка БПЛА. Аппараты различаются по sysid; один QTimer (1 Гц)
// обслуживает весь парк и определяет потерю связи (> 3 с без пакетов).
class FleetRegistry : public QObject
{
    Q_OBJECT
public:
    explicit FleetRegistry(QObject *parent = nullptr);

    int vehicleCount() const;
    QList<quint8> vehicles() const;
    QVector<QPointF> track(quint8 sysid) const;   // точки (x = lon, y = lat)

    void setTimeoutMs(int ms) { m_timeoutMs = ms; }
    int timeoutMs() const { return m_timeoutMs; }

signals:
    void vehicleAppeared(quint8 sysid);
    void vehicleUpdated(quint8 sysid, double lat, double lon, double alt);
    void vehicleLost(quint8 sysid);
    void linkStatsUpdated(quint8 sysid, quint32 received, quint32 lost);
    void fleetSizeChanged(int count);

public slots:
    void onTelemetry(quint8 sysid, double lat, double lon, double alt);
    void onPacket(quint8 sysid, quint8 compid, quint8 seq);   // счётчики seq per-sysid
    void checkTimeouts();                                    // вызывается QTimer'ом раз в секунду

private:
    struct VehicleState {
        QElapsedTimer lastSeen;
        bool announced = false;     // vehicleAppeared уже отправлен
        double lat = 0.0, lon = 0.0, alt = 0.0;
        // статистика канала
        bool seqInit = false;
        quint8 lastSeq = 0;
        quint32 received = 0;
        quint32 lost = 0;
        QVector<QPointF> track;
    };

    QMap<quint8, VehicleState> fleet;
    QTimer m_timeoutTimer;
    int m_timeoutMs = 3000;
};

#endif // FLEETREGISTRY_H
