#include "commandtracker.h"

#include "protocolheader.h"

CommandTracker::CommandTracker(QObject *parent)
    : QObject(parent)
{
    m_timer.setInterval(100);
    connect(&m_timer, &QTimer::timeout, this, &CommandTracker::checkPending);
    m_timer.start();
}

bool CommandTracker::isCritical(int command)
{
    switch (command) {
    case MyProtocol::CMD_ARM:
    case MyProtocol::CMD_DISARM:
    case MyProtocol::CMD_TAKEOFF:
    case MyProtocol::CMD_LAND:
    case MyProtocol::CMD_RTL:
        return true;           // взлёт, посадка, смена режима
    default:
        return false;          // запрос параметров и т.п.
    }
}

void CommandTracker::sendCommand(int cmd)
{
    pendingCommands[cmd].restart();
    retries[cmd] = 0;
    emit commandSent(cmd);
    emit pendingChanged();
}

void CommandTracker::onAckReceived(int cmd)
{
    if (!pendingCommands.contains(cmd))
        return;   // дубликат ACK после повторной отправки — игнорируем
    pendingCommands.remove(cmd);
    retries.remove(cmd);
    emit commandConfirmed(cmd);
    emit pendingChanged();
}

void CommandTracker::cancelAll()
{
    pendingCommands.clear();
    retries.clear();
    emit pendingChanged();
}

void CommandTracker::checkPending()
{
    bool changed = false;
    for (auto it = pendingCommands.begin(); it != pendingCommands.end();) {
        if (it->elapsed() > ACK_TIMEOUT_MS) {
            const int cmd = it.key();
            if (++retries[cmd] < MAX_ATTEMPTS) {
                // В отличие от листинга методички запись не удаляется:
                // таймер перезапускается, и ожидание следующего ACK продолжается.
                it->restart();
                ++it;
                emit resendCommand(cmd);
            } else {
                it = pendingCommands.erase(it);
                retries.remove(cmd);
                emit commandTimedOut(cmd, tr("Подтверждение не получено"));
            }
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed)
        emit pendingChanged();
}
