#ifndef COMPLEMENTARYFILTER_H
#define COMPLEMENTARYFILTER_H

// Комплементарный фильтр угла крена:
// theta_k = a * (theta_(k-1) + omega_k * dt) + (1 - a) * theta_accel.
// Быстрый, но дрейфующий гироскоп + шумный, но не дрейфующий акселерометр.
class ComplementaryFilter
{
public:
    explicit ComplementaryFilter(double alpha = 0.95);

    double update(double gyroRate, double accelAngle, double dt);
    void reset();

    void setAlpha(double alpha);
    double alpha() const { return m_alpha; }
    double angle() const { return m_angle; }

private:
    double m_alpha;
    double m_angle = 0.0;
    bool m_initialized = false;
};

#endif // COMPLEMENTARYFILTER_H
