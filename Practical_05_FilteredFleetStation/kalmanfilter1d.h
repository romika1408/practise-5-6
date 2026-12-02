#ifndef KALMANFILTER1D_H
#define KALMANFILTER1D_H

// Одномерный фильтр Калмана: предсказание по модели движения + коррекция
// по измерению с коэффициентом k = P / (P + R).
class KalmanFilter1D
{
public:
    KalmanFilter1D(double processVar = 0.02, double measVar = 0.33);

    double update(double measurement, double dt);
    void reset();

    void setParams(double processVar, double measVar);
    double processVar() const { return m_processVar; }
    double measVar() const { return m_measVar; }
    double estimate() const { return m_estimate; }

private:
    double m_estimate = 0.0;
    double m_covariance = 1.0;
    double m_velocity = 0.0;
    double m_processVar;
    double m_measVar;
    bool m_initialized = false;
};

#endif // KALMANFILTER1D_H
