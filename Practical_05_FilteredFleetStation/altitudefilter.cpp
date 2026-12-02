#include "altitudefilter.h"

#include <QtGlobal>

AltitudeFilter::AltitudeFilter(double alpha)
{
    setAlpha(alpha);
}

double AltitudeFilter::update(double measurement)
{
    if (!m_initialized) {
        m_estimate = measurement;
        m_initialized = true;
        return m_estimate;
    }
    m_estimate = m_alpha * measurement + (1.0 - m_alpha) * m_estimate;
    return m_estimate;
}

void AltitudeFilter::reset()
{
    m_estimate = 0.0;
    m_initialized = false;
}

void AltitudeFilter::setAlpha(double alpha)
{
    m_alpha = qBound(0.01, alpha, 1.0);
}
