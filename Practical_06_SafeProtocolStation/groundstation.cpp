#include "groundstation.h"

using namespace MyProtocol;

GroundStation::GroundStation(QObject *parent)
    : QObject(parent)
    , m_net(new MavlinkManager(this))
    , m_model(new TelemetryModel(this))
    , m_fsm(new FlightStateMachine(this))
    , m_link(new LinkMonitor(this))
    , m_tracker(new CommandTracker(this))
    , m_logger(new FlightLogger(this))
{
    // ---------- сеть -> валидатор/модель (невалидное до модели не доходит) ----------
    connect(m_net, &MavlinkManager::telemetryReceived, m_model, &TelemetryModel::onTelemetry);
    connect(m_net, &MavlinkManager::heartbeatReceived, m_model, &TelemetryModel::onHeartbeat);
    connect(m_net, &MavlinkManager::crcError, m_model, &TelemetryModel::onCrcError);
    connect(m_net, &MavlinkManager::formatError, m_model, &TelemetryModel::onFormatError);
    connect(m_net, &MavlinkManager::packetsLost, m_model, &TelemetryModel::onPacketsLost);
    connect(m_net, &MavlinkManager::newerVersionFrame, m_model, &TelemetryModel::onNewerVersion);

    // ---------- монитор связи ----------
    connect(m_net, &MavlinkManager::packetReceived, this, &GroundStation::onPacket);
    connect(m_link, &LinkMonitor::linkStateChanged, this, &GroundStation::onLinkStateChanged);

    // ---------- модель состояний ----------
    connect(m_model, &TelemetryModel::faultDetected, m_fsm, [this](quint8, const QString &reason) {
        m_fsm->raiseFault(reason);
    });
    connect(m_model, &TelemetryModel::vehicleStateChanged, this, &GroundStation::onVehicleState);
    connect(m_fsm, &FlightStateMachine::modeChanged, m_logger, [this](FlightMode mode) {
        m_logger->info(m_sysid, tr("Режим НСУ: %1").arg(FlightStateMachine::modeName(mode)));
    });
    connect(m_fsm, &FlightStateMachine::transitionRejected, this,
            [this](FlightMode, FlightMode, const QString &reason) {
                m_logger->warning(m_sysid, tr("Команда отклонена: %1").arg(reason));
                emit operatorRejected(reason);
            });
    connect(m_fsm, &FlightStateMachine::faultRaised, this, [this](const QString &reason) {
        m_logger->critical(m_sysid, tr("Переход в Fault: %1").arg(reason));
        emit operatorRejected(tr("FAULT: %1 — доступна только посадка").arg(reason));
    });

    // ---------- журнал событий модели ----------
    connect(m_model, &TelemetryModel::dataRejected, m_logger, [this](quint8 sysid, const QString &reason) {
        m_logger->warning(sysid, tr("Пакет отбракован валидатором (telemetry out of range): %1").arg(reason));
    });
    connect(m_model, &TelemetryModel::consistencyChanged, m_logger,
            [this](quint8 sysid, bool consistent, const QString &text) {
                if (consistent) m_logger->info(sysid, text);
                else m_logger->warning(sysid, text);
            });
    connect(m_model, &TelemetryModel::packetCorrupted, m_logger, [this](quint8 sysid, const QString &reason) {
        m_logger->warning(sysid, tr("Пакет отбракован: %1").arg(reason));
    });
    connect(m_model, &TelemetryModel::quarantineStarted, m_logger,
            [this](quint8 sysid, int seconds, const QString &reason) {
                m_logger->critical(sysid, tr("Источник на карантине %1 с: %2 — данные игнорируются").arg(seconds).arg(reason));
            });
    connect(m_model, &TelemetryModel::quarantineEnded, m_logger, [this](quint8 sysid) {
        m_logger->info(sysid, tr("Карантин источника снят"));
    });
    connect(m_model, &TelemetryModel::faultCleared, m_logger, [this](quint8 sysid) {
        m_logger->info(sysid, tr("Борт сообщает: отказ сенсора устранён"));
    });
    connect(m_model, &TelemetryModel::protocolNotice, m_logger, [this](quint8 sysid, const QString &text) {
        m_logger->info(sysid, text);
    });
    connect(m_net, &MavlinkManager::packetsLost, m_logger, [this](quint8 sysid, int count) {
        m_logger->warning(sysid, tr("Потеряно пакетов по seq: %1").arg(count));
    });
    connect(m_net, &MavlinkManager::networkError, m_logger, [this](const QString &reason) {
        m_logger->critical(0, reason);
    });
    connect(m_net, &MavlinkManager::registrationConfirmed, this, [this](quint8 sysid) {
        if (!m_registered) {
            m_registered = true;
            m_logger->info(sysid, tr("Борт подтвердил регистрацию НСУ (рукопожатие выполнено)"));
            emit registrationChanged(true);
        }
    });

    // ---------- подтверждение команд ----------
    connect(m_tracker, &CommandTracker::commandSent, this, &GroundStation::onCommandSent);
    connect(m_tracker, &CommandTracker::resendCommand, this, &GroundStation::onResend);
    connect(m_tracker, &CommandTracker::commandTimedOut, this, &GroundStation::onTimedOut);
    connect(m_tracker, &CommandTracker::pendingChanged, this, &GroundStation::updatePendingText);
    connect(m_net, &MavlinkManager::commandAckReceived, this, &GroundStation::onAck);

    m_logger->info(0, tr("НСУ запущена: режим Idle, связь Lost — команды заблокированы"));
}

bool GroundStation::start(quint16 listenPort, const QHostAddress &vehicleHost, quint16 vehiclePort)
{
    const bool ok = m_net->start(listenPort, vehicleHost, vehiclePort);
    if (ok)
        m_logger->info(0, tr("Приём на UDP %1, регистрация НСУ отправляется на %2:%3")
                              .arg(listenPort).arg(vehicleHost.toString()).arg(vehiclePort));
    return ok;
}

QString GroundStation::actionName(Action action)
{
    switch (action) {
    case Action::Arm: return tr("Взвести");
    case Action::Takeoff: return tr("Взлёт");
    case Action::Return: return tr("Возврат");
    case Action::Land: return tr("Посадка");
    case Action::Stop: return tr("Стоп");
    case Action::RequestParams: return tr("Запрос параметров");
    }
    return {};
}

bool GroundStation::commandsEnabled() const
{
    const LinkState s = m_link->state();
    return s == LinkState::Normal || s == LinkState::Degraded;
}

bool GroundStation::needsConfirmation(Action action) const
{
    return m_link->state() == LinkState::Degraded
           && CommandTracker::isCritical(commandFor(action, m_fsm->mode()));
}

int GroundStation::commandFor(Action action, FlightMode current)
{
    switch (action) {
    case Action::Arm: return CMD_ARM;
    case Action::Takeoff: return CMD_TAKEOFF;
    case Action::Return: return CMD_RTL;
    case Action::Land: return CMD_LAND;
    case Action::Stop: return current == FlightMode::Armed ? CMD_DISARM : CMD_RTL;
    case Action::RequestParams: return CMD_REQUEST_PARAMS;
    }
    return 0;
}

FlightMode GroundStation::targetFor(Action action, FlightMode current)
{
    switch (action) {
    case Action::Arm: return FlightMode::Armed;
    case Action::Takeoff: return FlightMode::Takeoff;
    case Action::Return: return FlightMode::Return;
    case Action::Land: return FlightMode::Land;
    case Action::Stop: return current == FlightMode::Armed ? FlightMode::Idle : FlightMode::Return;
    case Action::RequestParams: return current;
    }
    return current;
}

void GroundStation::request(Action action, double param)
{
    // 1. Связь: при Lost/Recovering команды заблокированы
    if (!commandsEnabled()) {
        const QString reason = tr("«%1»: связь %2 — команды заблокированы")
                                   .arg(actionName(action), LinkMonitor::stateName(m_link->state()));
        m_logger->warning(m_sysid, reason);
        emit operatorRejected(reason);
        return;
    }

    const FlightMode before = m_fsm->mode();
    const int cmd = commandFor(action, before);

    if (m_tracker->isPending(cmd)) {
        emit operatorRejected(tr("Команда %1 уже ожидает подтверждения").arg(commandName(quint16(cmd))));
        return;
    }

    // 2. Некритичная команда — без смены режима
    if (action == Action::RequestParams) {
        sendTracked(cmd, 0.0);
        return;
    }

    // 3. Модель состояний: предусловия связи и навигации (вариант 1)
    const bool linkOk = m_link->state() == LinkState::Normal;
    const bool navOk = m_model->navigationOk(m_sysid);
    if (!m_fsm->requestTransition(targetFor(action, before), linkOk, navOk))
        return;   // причина уже ушла в журнал и статус

    m_rollbackTo[cmd] = before;
    sendTracked(cmd, param);
}

void GroundStation::sendTracked(int cmd, double param)
{
    m_params[cmd] = param;
    m_tracker->sendCommand(cmd);   // -> commandSent -> отправка в сеть
}

void GroundStation::onCommandSent(int cmd)
{
    const double param = m_params.value(cmd);
    m_net->sendCommand(m_sysid, quint16(cmd), float(param), 1);
    m_logger->info(m_sysid, tr("Отправлена команда %1%2, ожидание подтверждения")
                                .arg(commandName(quint16(cmd)),
                                     cmd == CMD_TAKEOFF ? tr(" (высота %1 м)").arg(param, 0, 'f', 0) : QString()));
    emit operatorInfo(tr("Команда %1 отправлена").arg(commandName(quint16(cmd))));
}

void GroundStation::onResend(int cmd)
{
    const int attempt = m_tracker->attemptOf(cmd);
    m_net->sendCommand(m_sysid, quint16(cmd), float(m_params.value(cmd)), attempt);
    m_logger->warning(m_sysid, tr("Нет подтверждения %1 — повторная отправка (попытка %2 из %3)")
                                   .arg(commandName(quint16(cmd))).arg(attempt).arg(CommandTracker::MAX_ATTEMPTS));
}

void GroundStation::onTimedOut(int cmd, const QString &reason)
{
    m_logger->critical(m_sysid, tr("%1: %2 после %3 попыток").arg(commandName(quint16(cmd)), reason)
                                    .arg(CommandTracker::MAX_ATTEMPTS));
    emit operatorRejected(tr("%1: %2").arg(commandName(quint16(cmd)), reason));
    rollback(cmd, reason);
}

void GroundStation::onAck(quint8 sysid, quint16 command, quint8 result)
{
    if (!m_tracker->isPending(command))
        return;   // поздний/дублирующий ACK
    m_tracker->onAckReceived(command);
    if (result == RESULT_ACCEPTED) {
        m_rollbackTo.remove(command);
        m_logger->info(sysid, tr("Команда %1 подтверждена бортом (ACK)").arg(commandName(command)));
        emit operatorInfo(tr("%1 подтверждена").arg(commandName(command)));
    } else {
        const QString why = tr("борт отклонил команду: %1").arg(resultName(result));
        m_logger->warning(sysid, tr("%1: %2").arg(commandName(command), why));
        emit operatorRejected(tr("%1: %2").arg(commandName(command), why));
        rollback(command, why);
    }
}

void GroundStation::rollback(int cmd, const QString &why)
{
    if (!m_rollbackTo.contains(cmd))
        return;
    const FlightMode prev = m_rollbackTo.take(cmd);
    if (m_fsm->mode() == prev)
        return;
    if (FlightStateMachine::allowed(m_fsm->mode(), prev)) {
        m_fsm->requestTransition(prev);
        m_logger->warning(m_sysid, tr("Режим возвращён в %1 (%2)").arg(FlightStateMachine::modeName(prev), why));
    }
}

void GroundStation::updatePendingText()
{
    QStringList parts;
    for (int cmd : {int(CMD_ARM), int(CMD_DISARM), int(CMD_TAKEOFF), int(CMD_LAND), int(CMD_RTL), int(CMD_REQUEST_PARAMS)})
        if (m_tracker->isPending(cmd))
            parts << tr("%1 (попытка %2/%3)").arg(commandName(quint16(cmd))).arg(m_tracker->attemptOf(cmd))
                         .arg(CommandTracker::MAX_ATTEMPTS);
    emit pendingCommandsChanged(parts.isEmpty() ? tr("нет") : parts.join(", "));
}

void GroundStation::onPacket(quint8 sysid)
{
    if (sysid != GCS_SYSID)
        m_sysid = sysid;
    m_link->onPacketReceived();
}

void GroundStation::onVehicleState(quint8 sysid, quint8 state)
{
    m_logger->info(sysid, tr("Борт: состояние %1").arg(vehicleStateName(state)));
    // Автоматические переходы по фактическому состоянию борта — тоже через модель состояний
    const FlightMode m = m_fsm->mode();
    if (m == FlightMode::Takeoff && state == VS_CRUISE)
        m_fsm->requestTransition(FlightMode::Cruise);
    else if (m == FlightMode::Cruise && state == VS_RTL)
        m_fsm->requestTransition(FlightMode::Return);
    else if ((m == FlightMode::Return || m == FlightMode::Cruise) && state == VS_LAND)
        m_fsm->requestTransition(FlightMode::Land);
    else if (m == FlightMode::Land && state == VS_IDLE)
        m_fsm->requestTransition(FlightMode::Idle);
}

void GroundStation::onLinkStateChanged(LinkState state)
{
    switch (state) {
    case LinkState::Degraded:
        m_logger->warning(m_sysid, tr("Канал деградирует: нет пакетов более 1 с (критичные команды — с подтверждением)"));
        break;
    case LinkState::Lost:
        m_registered = false;
        emit registrationChanged(false);
        m_logger->critical(m_sysid, tr("Связь потеряна: нет пакетов более 3 с — команды заблокированы"));
        if (!m_lossAlarmShown) {
            m_lossAlarmShown = true;   // диалог — только при первой аварии за сессию
            emit firstLinkLossAlarm(tr("Связь с бортом %1 потеряна.\nКоманды заблокированы до восстановления канала.\n"
                                       "Безопасность борта обеспечивается бортовой логикой (возврат/посадка).")
                                        .arg(m_sysid));
        }
        break;
    case LinkState::Recovering:
        m_model->resetValidation();   // после паузы — заново проверяем актуальность данных
        m_logger->info(m_sysid, tr("Восстановление связи: проверка актуальности данных"));
        break;
    case LinkState::Normal:
        m_logger->info(m_sysid, m_everConnected ? tr("Связь восстановлена") : tr("Связь установлена"));
        m_everConnected = true;
        break;
    }
    emit commandsEnabledChanged(commandsEnabled());
}

void GroundStation::resetLinkAlarm()
{
    m_lossAlarmShown = false;
    m_logger->info(0, tr("Оператор сбросил флаг аварийного диалога"));
}
