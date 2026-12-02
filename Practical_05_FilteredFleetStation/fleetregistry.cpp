#include "fleetregistry.h"

namespace {
constexpr int MAX_TRACK_POINTS = 3000;
constexpr double MIN_TRACK_STEP_DEG = 2e-6; // ~0.2 м — не копим одинаковые точки
}

FleetRegistry::FleetRegistry(QObject *parent)
    : QObject(parent)
{
    // один таймер на весь парк, а не по таймеру на аппарат
    m_timeoutTimer.setInterval(1000);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &FleetRegistry::checkTimeouts);
    m_timeoutTimer.start();
}

int FleetRegistry::vehicleCount() const
{
    int n = 0;
    for (const auto &v : fleet)
        if (v.announced)
            ++n;
    return n;
}

QList<quint8> FleetRegistry::vehicles() const
{
    return fleet.keys();
}

QVector<QPointF> FleetRegistry::track(quint8 sysid) const
{
    const auto it = fleet.constFind(sysid);
    return it == fleet.constEnd() ? QVector<QPointF>() : it->track;
}

void FleetRegistry::onTelemetry(quint8 sysid, double lat, double lon, double alt)
{
    VehicleState &v = fleet[sysid];
    const bool firstTime = !v.announced;
    if (firstTime) {
        v.announced = true;
        emit vehicleAppeared(sysid);
        emit fleetSizeChanged(vehicleCount());
    }
    v.lastSeen.restart();
    v.lat = lat;
    v.lon = lon;
    v.alt = alt;

    const QPointF p(lon, lat);
    if (v.track.isEmpty()
        || qAbs(v.track.last().x() - p.x()) + qAbs(v.track.last().y() - p.y()) > MIN_TRACK_STEP_DEG) {
        v.track.append(p);
        if (v.track.size() > MAX_TRACK_POINTS)
            v.track.remove(0, v.track.size() - MAX_TRACK_POINTS);
    }

    emit vehicleUpdated(sysid, lat, lon, alt);
}

void FleetRegistry::onPacket(quint8 sysid, quint8 compid, quint8 seq)
{
    Q_UNUSED(compid);
    VehicleState &v = fleet[sysid];
    v.lastSeen.restart();   // любой пакет (в т.ч. HEARTBEAT) — признак живой связи

    if (v.seqInit) {
        const quint8 gap = static_cast<quint8>(seq - v.lastSeq - 1);
        if (gap > 0 && gap < 128)       // большой «разрыв» — перезапуск эмулятора, не потеря
            v.lost += gap;
    }
    v.seqInit = true;
    v.lastSeq = seq;
    ++v.received;

    if (v.announced && v.received % 10 == 0)   // не дёргаем GUI на каждый пакет
        emit linkStatsUpdated(sysid, v.received, v.lost);
}

void FleetRegistry::checkTimeouts()
{
    for (auto it = fleet.begin(); it != fleet.end();) {
        if (!it->lastSeen.isValid() || it->lastSeen.elapsed() > m_timeoutMs) {
            const quint8 sysid = it.key();
            const bool wasAnnounced = it->announced;
            it = fleet.erase(it);
            if (wasAnnounced) {
                emit vehicleLost(sysid);
                emit fleetSizeChanged(vehicleCount());
            }
        } else {
            ++it;
        }
    }
}
