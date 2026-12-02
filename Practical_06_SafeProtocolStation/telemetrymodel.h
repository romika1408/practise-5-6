#ifndef TELEMETRYMODEL_H
#define TELEMETRYMODEL_H

#include "myprotocolparser.h"
#include "telemetryvalidator.h"

#include <QDateTime>
#include <QMap>
#include <QObject>
#include <QTimer>

// Счётчики качества канала (вариант 2 задания 2)
struct LinkQuality {
    quint64 received = 0;        // корректных кадров телеметрии
    quint64 accepted = 0;        // принято в модель
    quint64 crcErrors = 0;       // ошибочно (CRC / формат)
    quint64 rejected = 0;        // отклонено валидатором
    quint64 inconsistent = 0;    // приняты с предупреждением (баро ≠ GNSS)
    quint64 quarantined = 0;     // проигнорировано на карантине
    quint64 lostBySeq = 0;       // потеряно по seq
    quint64 newerVersion = 0;    // кадров версии 2 (хвост проигнорирован)
    double rejectPercent() const
    {
        const quint64 total = received + crcErrors;
        return total ? 100.0 * double(crcErrors + rejected + quarantined) / double(total) : 0.0;
    }
};
Q_DECLARE_METATYPE(LinkQuality)

// Модель телеметрии: принимает только то, что прошло валидатор.
// Невалидный пакет модель не обновляет; три некорректных пакета подряд
// от одного sysid — карантин источника на 10 с (вариант 3 задания 2).
class TelemetryModel : public QObject
{
    Q_OBJECT
public:
    explicit TelemetryModel(QObject *parent = nullptr);

    static constexpr int BAD_IN_ROW_FOR_QUARANTINE = 3;
    static constexpr int QUARANTINE_MS = 10000;

    bool hasTelemetry(quint8 sysid) const;
    MyProtocol::Telemetry lastTelemetry(quint8 sysid) const;
    bool isFresh(quint8 sysid) const;
    bool isQuarantined(quint8 sysid) const;
    bool navigationOk(quint8 sysid) const;   // свежие доверенные данные
    const LinkQuality &quality() const { return m_quality; }

public slots:
    void onTelemetry(quint8 sysid, const MyProtocol::Telemetry &t, quint8 version);
    void onHeartbeat(quint8 sysid, const MyProtocol::Heartbeat &hb);
    void onCrcError(quint8 sysid, quint16 expected, quint16 received);
    void onFormatError(const QString &reason);
    void onPacketsLost(quint8 sysid, int count);
    void onNewerVersion(quint8 sysid, quint8 version, int extraBytes);
    void resetValidation();   // при восстановлении связи — заново проверяем актуальность

signals:
    void telemetryUpdated(quint8 sysid, const MyProtocol::Telemetry &t);
    void dataRejected(quint8 sysid, const QString &reason);     // «telemetry out of range» и т.п.
    void consistencyChanged(quint8 sysid, bool consistent, const QString &text);
    void packetCorrupted(quint8 sysid, const QString &reason);
    void quarantineStarted(quint8 sysid, int seconds, const QString &reason);
    void quarantineEnded(quint8 sysid);
    void freshnessChanged(quint8 sysid, bool fresh);
    void qualityChanged(const LinkQuality &quality);
    void faultDetected(quint8 sysid, const QString &reason);   // отказ сенсора на борту
    void faultCleared(quint8 sysid);
    void vehicleStateChanged(quint8 sysid, quint8 state);
    void protocolNotice(quint8 sysid, const QString &text);

private slots:
    void periodicCheck();

private:
    struct Source {
        TelemetryValidator validator;
        MyProtocol::Telemetry last;
        bool hasLast = false;
        QDateTime lastUpdate;
        bool fresh = false;
        int badInRow = 0;
        QDateTime quarantineUntil;
        bool sensorFault = false;
        int vehicleState = -1;
        bool v2Noticed = false;
        bool inconsistent = false;
    };

    void registerBad(quint8 sysid, Source &s, const QString &reason);

    QMap<quint8, Source> m_sources;
    LinkQuality m_quality;
    QTimer m_timer;
};

#endif // TELEMETRYMODEL_H
