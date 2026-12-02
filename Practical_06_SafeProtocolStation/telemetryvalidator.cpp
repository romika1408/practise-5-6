#include "telemetryvalidator.h"

#include <QtMath>
#include <cmath>

bool TelemetryValidator::validate(double lat, double lon, double alt)
{
    return check(lat, lon, alt, alt).ok();
}

TelemetryValidator::Result TelemetryValidator::check(double lat, double lon, double altBaro, double altGnss)
{
    Result r;

    // 1. Физические пределы (NaN тоже отсекается: сравнение с NaN ложно)
    if (!std::isfinite(lat) || !std::isfinite(lon) || qAbs(lat) > 90.0 || qAbs(lon) > 180.0) {
        r.verdict = Verdict::OutOfRange;
        r.reason = QStringLiteral("координаты вне физических пределов (lat=%1, lon=%2)")
                       .arg(lat, 0, 'f', 4).arg(lon, 0, 'f', 4);
        return r;
    }
    if (!std::isfinite(altBaro) || altBaro < 0.0 || altBaro > 5000.0) {
        r.verdict = Verdict::OutOfRange;
        r.reason = QStringLiteral("высота вне диапазона 0…5000 м (%1 м)").arg(altBaro, 0, 'f', 1);
        return r;
    }

    // 2. Физически невозможный скачок. Интервал берём фактический (но не меньше
    //    номинального), чтобы после паузы в связи не отбраковывать честные данные.
    const QDateTime now = QDateTime::currentDateTime();
    if (hasLast) {
        const double dt = qMax(intervalSec, lastTime.msecsTo(now) / 1000.0);
        const double dAlt = qAbs(altBaro - lastAlt);
        if (dAlt > maxClimbRate * dt) {
            r.verdict = Verdict::ImpossibleJump;
            r.reason = QStringLiteral("невозможный скачок высоты %1 → %2 м за %3 с (предел %4 м/с)")
                           .arg(lastAlt, 0, 'f', 1).arg(altBaro, 0, 'f', 1).arg(dt, 0, 'f', 2).arg(maxClimbRate, 0, 'f', 0);
            return r;
        }
    }

    // 3. Согласованность источников (вариант 1): пакет принят, но с предупреждением
    if (std::isfinite(altGnss) && qAbs(altBaro - altGnss) > m_maxMismatch) {
        r.inconsistent = true;
        r.reason = QStringLiteral("рассогласование барометра и GNSS: %1 м")
                       .arg(qAbs(altBaro - altGnss), 0, 'f', 1);
    }

    lastAlt = altBaro;
    lastTime = now;
    hasLast = true;
    return r;
}

void TelemetryValidator::reset()
{
    hasLast = false;
    lastAlt = 0.0;
    lastTime = QDateTime();
}
