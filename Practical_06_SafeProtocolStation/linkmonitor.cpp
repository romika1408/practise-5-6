#include "linkmonitor.h"

LinkMonitor::LinkMonitor(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<LinkState>();
    // Методичка: проверка раз в секунду. Берём 250 мс, чтобы переходы
    // Degraded/Lost фиксировались ближе к порогам 1 с и 3 с.
    m_checkTimer.setInterval(250);
    connect(&m_checkTimer, &QTimer::timeout, this, &LinkMonitor::check);
    m_checkTimer.start();
}

QString LinkMonitor::stateName(LinkState state)
{
    switch (state) {
    case LinkState::Normal: return QStringLiteral("Normal");
    case LinkState::Degraded: return QStringLiteral("Degraded");
    case LinkState::Lost: return QStringLiteral("Lost");
    case LinkState::Recovering: return QStringLiteral("Recovering");
    }
    return {};
}

void LinkMonitor::setState(LinkState next)
{
    if (next == m_state)
        return;
    m_state = next;
    emit linkStateChanged(m_state);
}

void LinkMonitor::onPacketReceived()
{
    silence.restart();
    if (m_state == LinkState::Lost || m_state == LinkState::Degraded)
        setState(LinkState::Recovering);   // данные проверяются на актуальность
    else if (m_state == LinkState::Recovering)
        setState(LinkState::Normal);
}

void LinkMonitor::check()
{
    if (!silence.isValid())
        return;   // пакетов ещё не было — остаёмся в Lost
    const qint64 ms = silence.elapsed();
    LinkState next = m_state;
    if (ms > 1000 && ms <= 3000)
        next = LinkState::Degraded;
    else if (ms > 3000)
        next = LinkState::Lost;
    setState(next);
}
