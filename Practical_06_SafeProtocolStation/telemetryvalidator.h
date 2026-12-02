#ifndef TELEMETRYVALIDATOR_H
#define TELEMETRYVALIDATOR_H

#include <QDateTime>
#include <QString>

// Валидатор телеметрии: «не доверять одному пакету».
// Проверяет диапазоны, физически невозможные скачки высоты,
// согласованность барометра и GNSS и свежесть данных.
class TelemetryValidator
{
public:
    enum class Verdict { Ok, OutOfRange, ImpossibleJump };

    struct Result {
        Verdict verdict = Verdict::Ok;
        bool inconsistent = false;   // баро и GNSS расходятся (предупреждение, пакет принят)
        QString reason;
        bool ok() const { return verdict == Verdict::Ok; }
    };

    // Базовая проверка из методички: диапазоны + скачок высоты
    bool validate(double lat, double lon, double alt);
    // Полная проверка с причиной и согласованностью источников
    Result check(double lat, double lon, double altBaro, double altGnss);

    bool isFresh(const QDateTime &lastUpdate) const
    {
        return lastUpdate.isValid() && lastUpdate.msecsTo(QDateTime::currentDateTime()) <= m_freshMs;
    }

    void reset();   // после восстановления связи / карантина — заново «знакомимся» с данными

    double climbRateLimit() const { return maxClimbRate; }
    double maxSourceMismatch() const { return m_maxMismatch; }

private:
    double lastAlt = 0.0;
    double maxClimbRate = 15.0;  // м/с — предел для данного аппарата
    double intervalSec = 0.1;    // номинальный период телеметрии
    bool hasLast = false;
    QDateTime lastTime;

    double m_maxMismatch = 50.0; // м — допустимое расхождение баро/GNSS
    int m_freshMs = 2000;
};

#endif // TELEMETRYVALIDATOR_H
