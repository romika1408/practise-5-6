#ifndef TELEMETRYMODEL_H
#define TELEMETRYMODEL_H

#include "altitudefilter.h"
#include "complementaryfilter.h"
#include "kalmanfilter1d.h"

#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <deque>

// Модель телеметрии — звено цепочки «парсер -> фильтр -> модель -> подписчики».
// Хранит фильтры по каждому sysid, считает метрики качества (СКО),
// отслеживает смену режима полёта. GUI не знает, о ui-> не обращается.
class TelemetryModel : public QObject
{
    Q_OBJECT
public:
    enum class FilterType { None = 0, Exponential = 1, Kalman = 2 };
    Q_ENUM(FilterType)

    explicit TelemetryModel(QObject *parent = nullptr);

    // Публичный интерфейс настройки (окно не пишет в поля напрямую)
    void setActiveFilter(FilterType type);
    FilterType activeFilter() const { return m_activeFilter; }
    void setAlpha(double alpha);
    double alpha() const { return m_alpha; }
    void setKalmanParams(double processVar, double measVar);
    double kalmanProcessVar() const { return m_kalmanQ; }
    double kalmanMeasVar() const { return m_kalmanR; }
    void setComplementaryAlpha(double alpha);
    double complementaryAlpha() const { return m_compAlpha; }
    void resetMetrics();

    static QString flightModeName(quint32 customMode);
    static QString filterName(FilterType type);

public slots:
    void onRawTelemetry(quint8 sysid, double lat, double lon, double alt, double trueAlt);
    void onAttitude(quint8 sysid, double gyroRate, double accelRoll, double trueRoll, quint32 timeBootMs);
    void onHeartbeat(quint8 sysid, quint8 compid, quint32 customMode, quint8 baseMode);
    void forgetVehicle(quint8 sysid);

signals:
    // Сырое значение — отдельным сигналом
    void rawAltitude(quint8 sysid, double t, double alt);
    // Выходы всех фильтров + «истина» (для графика сравнения)
    void filteredAltitudes(quint8 sysid, double t, double expAlt, double kalmanAlt, double trueAlt);
    // Телеметрия с высотой по активному фильтру — дальше в реестр парка
    void telemetryFiltered(quint8 sysid, double lat, double lon, double alt);
    // СКО от «истинной» высоты (м) по скользящему окну
    void altitudeMetrics(quint8 sysid, double rmsRaw, double rmsExp, double rmsKalman);
    // Крен, градусы: только гироскоп, только акселерометр, комплементарный, истина
    void rollSample(quint8 sysid, double t, double gyroOnly, double accel, double complementary, double trueRoll);
    void rollMetrics(quint8 sysid, double rmsGyro, double rmsAccel, double rmsComp);
    // Срабатывает только при изменении режима
    void flightModeChanged(quint8 sysid, const QString &mode);
    void armedChanged(quint8 sysid, bool armed);
    void activeFilterChanged(TelemetryModel::FilterType type);

private:
    class RmsWindow
    {
    public:
        void add(double err);
        double value() const;
        void clear();
    private:
        std::deque<double> m_sq;
        double m_sum = 0.0;
    };

    struct VehicleFilters {
        AltitudeFilter exp;
        KalmanFilter1D kalman;
        ComplementaryFilter comp;
        double gyroOnlyAngle = 0.0;
        bool gyroInit = false;
        qint64 lastAltMs = -1;
        quint32 lastAttMs = 0;
        bool attInit = false;
        RmsWindow rmsRaw, rmsExp, rmsKalman;
        RmsWindow rmsGyro, rmsAccel, rmsComp;
        QString mode;
        int armed = -1;
    };

    VehicleFilters &filtersFor(quint8 sysid);
    double now() const;

    QMap<quint8, VehicleFilters> m_vehicles;
    QElapsedTimer m_clock;
    FilterType m_activeFilter = FilterType::Exponential;
    double m_alpha = 0.2;
    double m_kalmanQ = 0.02;
    double m_kalmanR = 0.33;
    double m_compAlpha = 0.95;
};

#endif // TELEMETRYMODEL_H
