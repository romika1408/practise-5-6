#ifndef GROUNDSTATION_H
#define GROUNDSTATION_H

#include "commandtracker.h"
#include "flightlogger.h"
#include "flightstatemachine.h"
#include "linkmonitor.h"
#include "mavlinkmanager.h"
#include "telemetrymodel.h"

#include <QHash>
#include <QObject>

// Защищённый контур НСУ: связывает сетевой слой, валидатор/модель, монитор связи,
// машину состояний и трекер команд. Окно вызывает только request(...) и
// реагирует на сигналы — ни проверок диапазонов, ни CRC, ни таблиц переходов в нём нет.
class GroundStation : public QObject
{
    Q_OBJECT
public:
    enum class Action { Arm, Takeoff, Return, Land, Stop, RequestParams };
    Q_ENUM(Action)

    explicit GroundStation(QObject *parent = nullptr);

    bool start(quint16 listenPort, const QHostAddress &vehicleHost, quint16 vehiclePort);

    // Политика команд по состоянию связи
    bool commandsEnabled() const;                 // Lost/Recovering — всё заблокировано
    bool needsConfirmation(Action action) const;  // Degraded + критичная команда
    static QString actionName(Action action);

    quint8 vehicleSysid() const { return m_sysid; }

    FlightStateMachine *stateMachine() const { return m_fsm; }
    LinkMonitor *linkMonitor() const { return m_link; }
    TelemetryModel *model() const { return m_model; }
    CommandTracker *tracker() const { return m_tracker; }
    FlightLogger *logger() const { return m_logger; }
    MavlinkManager *network() const { return m_net; }

public slots:
    void request(GroundStation::Action action, double param = 0.0);
    void resetLinkAlarm();

signals:
    void operatorRejected(const QString &reason);     // отклонённая команда — красным в статус
    void operatorInfo(const QString &text);
    void commandsEnabledChanged(bool enabled);
    void firstLinkLossAlarm(const QString &text);     // вариант 1 задания 3
    void pendingCommandsChanged(const QString &text);
    void registrationChanged(bool registered);

private slots:
    void onLinkStateChanged(LinkState state);
    void onPacket(quint8 sysid);
    void onVehicleState(quint8 sysid, quint8 state);
    void onCommandSent(int cmd);
    void onResend(int cmd);
    void onTimedOut(int cmd, const QString &reason);
    void onAck(quint8 sysid, quint16 command, quint8 result);
    void updatePendingText();

private:
    static int commandFor(Action action, FlightMode current);
    static FlightMode targetFor(Action action, FlightMode current);
    void sendTracked(int cmd, double param);
    void rollback(int cmd, const QString &why);

    MavlinkManager *m_net;
    TelemetryModel *m_model;
    FlightStateMachine *m_fsm;
    LinkMonitor *m_link;
    CommandTracker *m_tracker;
    FlightLogger *m_logger;

    quint8 m_sysid = 1;
    bool m_everConnected = false;
    bool m_lossAlarmShown = false;      // «закрытый флаг» первой аварии за сессию
    bool m_registered = false;
    QHash<int, double> m_params;        // параметры ожидающих команд (для повторов)
    QHash<int, FlightMode> m_rollbackTo;
};

#endif // GROUNDSTATION_H
