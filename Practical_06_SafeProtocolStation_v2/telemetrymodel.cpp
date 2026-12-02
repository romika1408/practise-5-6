#include "telemetrymodel.h"

using namespace MyProtocol;

TelemetryModel::TelemetryModel(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LinkQuality>();
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &TelemetryModel::periodicCheck);
    m_timer.start();
}

bool TelemetryModel::hasTelemetry(quint8 sysid) const
{
    return m_sources.contains(sysid) && m_sources[sysid].hasLast;
}

Telemetry TelemetryModel::lastTelemetry(quint8 sysid) const
{
    return m_sources.value(sysid).last;
}

bool TelemetryModel::isFresh(quint8 sysid) const
{
    const auto it = m_sources.constFind(sysid);
    return it != m_sources.constEnd() && it->hasLast && it->validator.isFresh(it->lastUpdate);
}

bool TelemetryModel::isQuarantined(quint8 sysid) const
{
    const auto it = m_sources.constFind(sysid);
    return it != m_sources.constEnd() && it->quarantineUntil.isValid()
           && QDateTime::currentDateTime() < it->quarantineUntil;
}

bool TelemetryModel::navigationOk(quint8 sysid) const
{
    return isFresh(sysid) && !isQuarantined(sysid);
}

void TelemetryModel::onTelemetry(quint8 sysid, const Telemetry &t, quint8 version)
{
    Q_UNUSED(version);
    Source &s = m_sources[sysid];
    ++m_quality.received;

    // карантин: данные источника игнорируются полностью
    if (isQuarantined(sysid)) {
        ++m_quality.quarantined;
        emit qualityChanged(m_quality);
        return;
    }

    const TelemetryValidator::Result r = s.validator.check(t.lat, t.lon, t.altBaro, t.altGnss);
    if (!r.ok()) {
        ++m_quality.rejected;
        registerBad(sysid, s, r.reason);
        emit qualityChanged(m_quality);
        return;   // невалидный пакет НЕ обновляет модель
    }

    s.badInRow = 0;
    if (r.inconsistent)
        ++m_quality.inconsistent;
    if (r.inconsistent != s.inconsistent) {   // предупреждение — по смене состояния, а не на каждый пакет
        s.inconsistent = r.inconsistent;
        emit consistencyChanged(sysid, !r.inconsistent,
                                r.inconsistent ? tr("Пакет несогласован: %1").arg(r.reason)
                                               : tr("Барометр и GNSS снова согласованы"));
    }

    s.last = t;
    s.hasLast = true;
    s.lastUpdate = QDateTime::currentDateTime();
    ++m_quality.accepted;
    if (!s.fresh) {
        s.fresh = true;
        emit freshnessChanged(sysid, true);
    }
    emit telemetryUpdated(sysid, t);
    emit qualityChanged(m_quality);
}

void TelemetryModel::registerBad(quint8 sysid, Source &s, const QString &reason)
{
    emit dataRejected(sysid, reason);
    if (++s.badInRow >= BAD_IN_ROW_FOR_QUARANTINE) {
        s.badInRow = 0;
        s.quarantineUntil = QDateTime::currentDateTime().addMSecs(QUARANTINE_MS);
        s.validator.reset();
        emit quarantineStarted(sysid, QUARANTINE_MS / 1000,
                               tr("%1 некорректных пакета подряд").arg(BAD_IN_ROW_FOR_QUARANTINE));
    }
}

void TelemetryModel::onHeartbeat(quint8 sysid, const Heartbeat &hb)
{
    if (isQuarantined(sysid))
        return;   // недоверенный источник — игнорируем и служебные данные
    Source &s = m_sources[sysid];

    const bool fault = hb.flags & FLAG_SENSOR_FAULT;
    if (fault != s.sensorFault) {
        s.sensorFault = fault;
        if (fault)
            emit faultDetected(sysid, tr("Борт сообщает об отказе сенсора"));
        else
            emit faultCleared(sysid);
    }
    if (int(hb.state) != s.vehicleState) {
        s.vehicleState = hb.state;
        emit vehicleStateChanged(sysid, hb.state);
    }
}

void TelemetryModel::onCrcError(quint8 sysid, quint16 expected, quint16 received)
{
    ++m_quality.crcErrors;
    emit packetCorrupted(sysid, tr("Ошибка CRC: вычислено 0x%1, в пакете 0x%2")
                                    .arg(expected, 4, 16, QLatin1Char('0'))
                                    .arg(received, 4, 16, QLatin1Char('0')));
    emit qualityChanged(m_quality);
}

void TelemetryModel::onFormatError(const QString &reason)
{
    ++m_quality.crcErrors;
    emit packetCorrupted(0, tr("Ошибка формата: %1").arg(reason));
    emit qualityChanged(m_quality);
}

void TelemetryModel::onPacketsLost(quint8 sysid, int count)
{
    Q_UNUSED(sysid);
    m_quality.lostBySeq += quint64(count);
    emit qualityChanged(m_quality);
}

void TelemetryModel::onNewerVersion(quint8 sysid, quint8 version, int extraBytes)
{
    ++m_quality.newerVersion;
    Source &s = m_sources[sysid];
    if (!s.v2Noticed) {   // сообщаем один раз, а не на каждый пакет
        s.v2Noticed = true;
        emit protocolNotice(sysid, tr("Получены пакеты версии %1: известная часть разобрана, %2 доп. байт проигнорировано")
                                       .arg(version).arg(extraBytes));
    }
}

void TelemetryModel::resetValidation()
{
    for (Source &s : m_sources)
        s.validator.reset();
}

void TelemetryModel::periodicCheck()
{
    for (auto it = m_sources.begin(); it != m_sources.end(); ++it) {
        Source &s = it.value();
        const bool fresh = s.hasLast && s.validator.isFresh(s.lastUpdate);
        if (fresh != s.fresh) {
            s.fresh = fresh;
            emit freshnessChanged(it.key(), fresh);
        }
        if (s.quarantineUntil.isValid() && QDateTime::currentDateTime() >= s.quarantineUntil) {
            s.quarantineUntil = QDateTime();
            emit quarantineEnded(it.key());
        }
    }
}
