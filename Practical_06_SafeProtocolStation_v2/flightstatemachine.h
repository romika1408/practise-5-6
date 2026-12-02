#ifndef FLIGHTSTATEMACHINE_H
#define FLIGHTSTATEMACHINE_H

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

enum class FlightMode {
    Idle, Armed, Takeoff, Cruise, Return, Land, Fault
};

// Формальная модель состояний полёта: система всегда в одном режиме,
// события либо переводят её в разрешённое состояние, либо отклоняются
// с причиной. Все команды оператора проходят через requestTransition().
class FlightStateMachine : public QObject
{
    Q_OBJECT
public:
    explicit FlightStateMachine(QObject *parent = nullptr);

    FlightMode mode() const { return current; }

    static QString modeName(FlightMode mode);
    static bool allowed(FlightMode from, FlightMode to);
    QList<FlightMode> allowedTargets() const;

    // Вариант 2: максимальная длительность Takeoff
    void setTakeoffTimeoutMs(int ms) { m_takeoffTimer.setInterval(ms); }
    int takeoffTimeoutMs() const { return m_takeoffTimer.interval(); }

signals:
    void modeChanged(FlightMode mode);
    void transitionRejected(FlightMode from, FlightMode to, const QString &reason);
    void faultRaised(const QString &reason);

public slots:
    // Вариант 1: предусловия — переход в Takeoff только при исправной связи и навигации
    bool requestTransition(FlightMode next, bool linkOk = true, bool navOk = true);
    // Переход в Fault по событию модели (отказ сенсора, тайм-аут взлёта)
    bool raiseFault(const QString &reason);

private slots:
    void onTakeoffTimeout();

private:
    void enter(FlightMode next);

    FlightMode current = FlightMode::Idle;
    QTimer m_takeoffTimer;
};

Q_DECLARE_METATYPE(FlightMode)

#endif // FLIGHTSTATEMACHINE_H
