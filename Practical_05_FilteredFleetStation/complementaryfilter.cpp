#include "complementaryfilter.h"

#include <QtGlobal>

ComplementaryFilter::ComplementaryFilter(double alpha)
{
    setAlpha(alpha);
}

double ComplementaryFilter::update(double gyroRate, double accelAngle, double dt)
{
    if (!m_initialized) {
        m_angle = accelAngle;
        m_initialized = true;
        return m_angle;
    }
    const double gyroAngle = m_angle + gyroRate * dt;
    m_angle = m_alpha * gyroAngle + (1.0 - m_alpha) * accelAngle;
    return m_angle;
}

void ComplementaryFilter::reset()
{
    m_angle = 0.0;
    m_initialized = false;
}

void ComplementaryFilter::setAlpha(double alpha)
{
    m_alpha = qBound(0.0, alpha, 1.0);
}
