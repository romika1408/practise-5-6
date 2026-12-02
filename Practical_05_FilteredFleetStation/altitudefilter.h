#ifndef ALTITUDEFILTER_H
#define ALTITUDEFILTER_H

// Экспоненциальный фильтр: x^_k = a * x_k + (1 - a) * x^_(k-1), 0 < a <= 1.
// Класс модели: ничего не знает ни о GUI, ни о MavlinkManager.
class AltitudeFilter
{
public:
    explicit AltitudeFilter(double alpha = 0.2);

    double update(double measurement);
    void reset();

    void setAlpha(double alpha);
    double alpha() const { return m_alpha; }
    double estimate() const { return m_estimate; }

private:
    double m_alpha;
    double m_estimate = 0.0;
    bool m_initialized = false;   // первое измерение берём как начальную оценку
};

#endif // ALTITUDEFILTER_H
