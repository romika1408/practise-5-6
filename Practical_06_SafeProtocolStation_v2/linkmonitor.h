#ifndef LINKMONITOR_H
#define LINKMONITOR_H

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

enum class LinkState { Normal, Degraded, Lost, Recovering };

// Монитор связи: обнаружение (тайм-аут) -> деградация -> потеря -> восстановление.
//   тишина > 1 с  — Degraded;  > 3 с — Lost;
//   первый пакет после Degraded/Lost — Recovering (данные проверяются на актуальность),
//   следующий пакет — Normal.
class LinkMonitor : public QObject
{
    Q_OBJECT
public:
    explicit LinkMonitor(QObject *parent = nullptr);

    LinkState state() const { return m_state; }
    qint64 silenceMs() const { return silence.isValid() ? silence.elapsed() : -1; }

    static QString stateName(LinkState state);

signals:
    void linkStateChanged(LinkState state);

public slots:
    void onPacketReceived();
    void check();          // вызывается таймером проверки

private:
    void setState(LinkState next);

    QElapsedTimer silence;
    LinkState m_state = LinkState::Lost;   // до первого пакета связи нет
    QTimer m_checkTimer;
};

Q_DECLARE_METATYPE(LinkState)

#endif // LINKMONITOR_H
