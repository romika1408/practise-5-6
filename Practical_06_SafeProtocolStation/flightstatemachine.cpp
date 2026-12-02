#include "flightstatemachine.h"

FlightStateMachine::FlightStateMachine(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<FlightMode>();
    // однократный таймер, взводится при входе в Takeoff
    m_takeoffTimer.setSingleShot(true);
    m_takeoffTimer.setInterval(30000);
    connect(&m_takeoffTimer, &QTimer::timeout, this, &FlightStateMachine::onTakeoffTimeout);
}

QString FlightStateMachine::modeName(FlightMode mode)
{
    switch (mode) {
    case FlightMode::Idle: return QStringLiteral("Idle");
    case FlightMode::Armed: return QStringLiteral("Armed");
    case FlightMode::Takeoff: return QStringLiteral("Takeoff");
    case FlightMode::Cruise: return QStringLiteral("Cruise");
    case FlightMode::Return: return QStringLiteral("Return");
    case FlightMode::Land: return QStringLiteral("Land");
    case FlightMode::Fault: return QStringLiteral("Fault");
    }
    return QStringLiteral("?");
}

// Явная таблица разрешённых переходов. Всё, чего нет в таблице, — запрещено.
// Дополнения к базовой таблице методички (обоснованы безопасностью):
//   Armed -> Idle      — разоружение («Стоп» на земле);
//   Takeoff -> Armed   — откат, если борт не подтвердил команду взлёта;
//   Idle/Return/Land -> Fault — отказ сенсора может произойти в любой момент.
bool FlightStateMachine::allowed(FlightMode from, FlightMode to)
{
    switch (from) {
    case FlightMode::Idle:
        return to == FlightMode::Armed || to == FlightMode::Fault;
    case FlightMode::Armed:
        return to == FlightMode::Takeoff || to == FlightMode::Idle || to == FlightMode::Fault;
    case FlightMode::Takeoff:
        return to == FlightMode::Cruise || to == FlightMode::Armed || to == FlightMode::Return
               || to == FlightMode::Fault;
    case FlightMode::Cruise:
        return to == FlightMode::Return || to == FlightMode::Land || to == FlightMode::Fault;
    case FlightMode::Return:
        return to == FlightMode::Land || to == FlightMode::Fault;
    case FlightMode::Land:
        return to == FlightMode::Idle || to == FlightMode::Fault;
    case FlightMode::Fault:
        return to == FlightMode::Land;   // из Fault — только посадка
    }
    return false;
}

QList<FlightMode> FlightStateMachine::allowedTargets() const
{
    QList<FlightMode> res;
    for (int m = int(FlightMode::Idle); m <= int(FlightMode::Fault); ++m)
        if (allowed(current, FlightMode(m)))
            res << FlightMode(m);
    return res;
}

bool FlightStateMachine::requestTransition(FlightMode next, bool linkOk, bool navOk)
{
    if (!allowed(current, next)) {
        emit transitionRejected(current, next, tr("Переход %1 → %2 запрещён моделью состояний")
                                                   .arg(modeName(current), modeName(next)));
        return false;
    }
    if (next == FlightMode::Takeoff && (!linkOk || !navOk)) {
        QStringList why;
        if (!linkOk) why << tr("нет устойчивой связи");
        if (!navOk) why << tr("навигация невалидна или устарела");
        emit transitionRejected(current, next, tr("Взлёт запрещён: %1").arg(why.join(", ")));
        return false;
    }
    enter(next);
    return true;
}

bool FlightStateMachine::raiseFault(const QString &reason)
{
    if (current == FlightMode::Fault)
        return false;
    if (!allowed(current, FlightMode::Fault)) {
        emit transitionRejected(current, FlightMode::Fault, reason);
        return false;
    }
    enter(FlightMode::Fault);
    emit faultRaised(reason);
    return true;
}

void FlightStateMachine::enter(FlightMode next)
{
    current = next;
    if (current == FlightMode::Takeoff)
        m_takeoffTimer.start();
    else
        m_takeoffTimer.stop();
    emit modeChanged(current);
}

void FlightStateMachine::onTakeoffTimeout()
{
    if (current != FlightMode::Takeoff)
        return;
    enter(FlightMode::Fault);
    emit faultRaised(tr("Взлёт не завершён за %1 с").arg(m_takeoffTimer.interval() / 1000));
}
