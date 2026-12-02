#ifndef COMMANDTRACKER_H
#define COMMANDTRACKER_H

#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QTimer>

// Подтверждение критичных команд: отправка по UDP не означает выполнение.
// Ждём COMMAND_ACK 1 с; без ответа — повторная отправка; всего не более 3 попыток,
// затем commandTimedOut.
class CommandTracker : public QObject
{
    Q_OBJECT
public:
    explicit CommandTracker(QObject *parent = nullptr);

    static constexpr int MAX_ATTEMPTS = 3;
    static constexpr int ACK_TIMEOUT_MS = 1000;

    // Классификация команд (вариант 2 задания 3)
    static bool isCritical(int command);

    bool isPending(int cmd) const { return pendingCommands.contains(cmd); }
    int pendingCount() const { return int(pendingCommands.size()); }
    int attemptOf(int cmd) const { return retries.value(cmd, 0) + 1; }

signals:
    void commandSent(int cmd);
    void resendCommand(int cmd);                 // повторная отправка (attempt = 2, 3)
    void commandTimedOut(int cmd, const QString &reason);
    void commandConfirmed(int cmd);
    void pendingChanged();

public slots:
    void sendCommand(int cmd);
    void onAckReceived(int cmd);
    void cancelAll();
    void checkPending();

private:
    QMap<int, QElapsedTimer> pendingCommands;
    QMap<int, int> retries;
    QTimer m_timer;
};

#endif // COMMANDTRACKER_H
