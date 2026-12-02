#include "telemetrymodel.h"

#include <QtMath>

namespace {
constexpr std::size_t RMS_WINDOW = 100; // 10 с при 10 Гц
}

// ---------------- RmsWindow ----------------
void TelemetryModel::RmsWindow::add(double err)
{
    const double sq = err * err;
    m_sq.push_back(sq);
    m_sum += sq;
    if (m_sq.size() > RMS_WINDOW) {
        m_sum -= m_sq.front();
        m_sq.pop_front();
    }
}

double TelemetryModel::RmsWindow::value() const
{
    return m_sq.empty() ? 0.0 : std::sqrt(qMax(0.0, m_sum) / m_sq.size());
}

void TelemetryModel::RmsWindow::clear()
{
    m_sq.clear();
    m_sum = 0.0;
}

// ---------------- TelemetryModel ----------------
TelemetryModel::TelemetryModel(QObject *parent)
    : QObject(parent)
{
    m_clock.start();
}

double TelemetryModel::now() const
{
    return m_clock.elapsed() / 1000.0;
}

TelemetryModel::VehicleFilters &TelemetryModel::filtersFor(quint8 sysid)
{
    auto it = m_vehicles.find(sysid);
    if (it == m_vehicles.end()) {
        VehicleFilters f;
        f.exp.setAlpha(m_alpha);
        f.kalman.setParams(m_kalmanQ, m_kalmanR);
        f.comp.setAlpha(m_compAlpha);
        it = m_vehicles.insert(sysid, f);
    }
    return it.value();
}

void TelemetryModel::setActiveFilter(FilterType type)
{
    if (m_activeFilter == type)
        return;
    m_activeFilter = type;           // фильтры не пересоздаются — меняется только выход
    emit activeFilterChanged(type);
}

void TelemetryModel::setAlpha(double alpha)
{
    m_alpha = alpha;
    for (auto &f : m_vehicles)
        f.exp.setAlpha(alpha);
    resetMetrics();
}

void TelemetryModel::setKalmanParams(double processVar, double measVar)
{
    m_kalmanQ = processVar;
    m_kalmanR = measVar;
    for (auto &f : m_vehicles)
        f.kalman.setParams(processVar, measVar);
    resetMetrics();
}

void TelemetryModel::setComplementaryAlpha(double alpha)
{
    m_compAlpha = alpha;
    for (auto &f : m_vehicles)
        f.comp.setAlpha(alpha);
    resetMetrics();
}

void TelemetryModel::resetMetrics()
{
    for (auto &f : m_vehicles) {
        f.rmsRaw.clear(); f.rmsExp.clear(); f.rmsKalman.clear();
        f.rmsGyro.clear(); f.rmsAccel.clear(); f.rmsComp.clear();
    }
}

void TelemetryModel::onRawTelemetry(quint8 sysid, double lat, double lon, double alt, double trueAlt)
{
    VehicleFilters &f = filtersFor(sysid);
    const double t = now();
    const qint64 ms = m_clock.elapsed();
    const double dt = f.lastAltMs < 0 ? 0.1 : (ms - f.lastAltMs) / 1000.0;
    f.lastAltMs = ms;

    // все фильтры обновляются всегда — переключатель выбирает только выход
    const double expAlt = f.exp.update(alt);
    const double kalAlt = f.kalman.update(alt, dt);

    f.rmsRaw.add(alt - trueAlt);
    f.rmsExp.add(expAlt - trueAlt);
    f.rmsKalman.add(kalAlt - trueAlt);

    double active = alt;
    switch (m_activeFilter) {
    case FilterType::None: active = alt; break;
    case FilterType::Exponential: active = expAlt; break;
    case FilterType::Kalman: active = kalAlt; break;
    }

    emit rawAltitude(sysid, t, alt);
    emit filteredAltitudes(sysid, t, expAlt, kalAlt, trueAlt);
    emit altitudeMetrics(sysid, f.rmsRaw.value(), f.rmsExp.value(), f.rmsKalman.value());
    emit telemetryFiltered(sysid, lat, lon, active);
}

void TelemetryModel::onAttitude(quint8 sysid, double gyroRate, double accelRoll, double trueRoll,
                                quint32 timeBootMs)
{
    VehicleFilters &f = filtersFor(sysid);
    double dt = 0.1;
    if (f.attInit && timeBootMs > f.lastAttMs)
        dt = (timeBootMs - f.lastAttMs) / 1000.0;
    f.lastAttMs = timeBootMs;
    f.attInit = true;

    // интегрирование одного гироскопа — для наглядности дрейфа
    if (!f.gyroInit) {
        f.gyroOnlyAngle = accelRoll;
        f.gyroInit = true;
    } else {
        f.gyroOnlyAngle += gyroRate * dt;
    }
    const double comp = f.comp.update(gyroRate, accelRoll, dt);

    f.rmsGyro.add(f.gyroOnlyAngle - trueRoll);
    f.rmsAccel.add(accelRoll - trueRoll);
    f.rmsComp.add(comp - trueRoll);

    emit rollSample(sysid, now(), qRadiansToDegrees(f.gyroOnlyAngle), qRadiansToDegrees(accelRoll),
                    qRadiansToDegrees(comp), qRadiansToDegrees(trueRoll));
    emit rollMetrics(sysid, qRadiansToDegrees(f.rmsGyro.value()), qRadiansToDegrees(f.rmsAccel.value()),
                     qRadiansToDegrees(f.rmsComp.value()));
}

void TelemetryModel::onHeartbeat(quint8 sysid, quint8 compid, quint32 customMode, quint8 baseMode)
{
    Q_UNUSED(compid);
    VehicleFilters &f = filtersFor(sysid);

    const QString mode = flightModeName(customMode);
    if (mode != f.mode) {
        f.mode = mode;
        emit flightModeChanged(sysid, mode); // только при изменении
    }
    const int armed = (baseMode & 0x80) ? 1 : 0;
    if (armed != f.armed) {
        f.armed = armed;
        emit armedChanged(sysid, armed == 1);
    }
}

void TelemetryModel::forgetVehicle(quint8 sysid)
{
    m_vehicles.remove(sysid);
}

QString TelemetryModel::flightModeName(quint32 customMode)
{
    switch (customMode) {
    case 0: return QStringLiteral("STABILIZE");
    case 2: return QStringLiteral("ALT_HOLD");
    case 3: return QStringLiteral("AUTO");
    case 4: return QStringLiteral("GUIDED");
    case 5: return QStringLiteral("LOITER");
    case 6: return QStringLiteral("RTL");
    case 9: return QStringLiteral("LAND");
    default: return QStringLiteral("MODE %1").arg(customMode);
    }
}

QString TelemetryModel::filterName(FilterType type)
{
    switch (type) {
    case FilterType::None: return tr("Без фильтра");
    case FilterType::Exponential: return tr("Экспоненциальный");
    case FilterType::Kalman: return tr("Калман");
    }
    return {};
}
