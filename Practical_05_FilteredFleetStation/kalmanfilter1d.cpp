#include "kalmanfilter1d.h"

KalmanFilter1D::KalmanFilter1D(double processVar, double measVar)
    : m_processVar(processVar), m_measVar(measVar)
{
}

double KalmanFilter1D::update(double measurement, double dt)
{
    if (!m_initialized) {
        m_estimate = measurement;
        m_initialized = true;
        return m_estimate;
    }
    if (dt <= 0.0)
        dt = 0.1;

    // фаза предсказания
    m_estimate += m_velocity * dt;
    m_covariance += m_processVar;

    // фаза коррекции
    const double k = m_covariance / (m_covariance + m_measVar);
    m_estimate += k * (measurement - m_estimate);
    m_covariance *= (1.0 - k);
    m_velocity = k * (measurement - m_estimate) / dt;
    return m_estimate;
}

void KalmanFilter1D::reset()
{
    m_estimate = 0.0;
    m_covariance = 1.0;
    m_velocity = 0.0;
    m_initialized = false;
}

void KalmanFilter1D::setParams(double processVar, double measVar)
{
    m_processVar = processVar > 0.0 ? processVar : 1e-6;
    m_measVar = measVar > 0.0 ? measVar : 1e-6;
}
