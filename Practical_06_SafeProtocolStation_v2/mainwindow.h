#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "flightlogger.h"
#include "flightstatemachine.h"
#include "groundstation.h"
#include "linkmonitor.h"
#include "telemetrymodel.h"

#include <QHash>
#include <QMainWindow>
#include <QTimer>

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class QLabel;
class QMessageBox;

// Версия 2 интерфейса: тёмная тема «центр управления», лента режимов
// с подсветкой разрешённых переходов, шаги состояния канала, плитки метрик
// и журнал-таблица. Логика по-прежнему только в модели (GroundStation и ниже).
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onModeChanged(FlightMode mode);
    void onLinkStateChanged(LinkState state);
    void onCommandsEnabled(bool enabled);
    void onRejected(const QString &reason);
    void onInfo(const QString &text);
    void onLinkLossAlarm(const QString &text);
    void onTelemetry(quint8 sysid, const MyProtocol::Telemetry &t);
    void onQuality(const LinkQuality &q);
    void onLogRecord(const LogRecord &record);
    void applyLogFilter();
    void exportLog();
    void updateSilence();

private:
    void trigger(GroundStation::Action action);
    static void setTone(QWidget *w, const QString &tone);
    static void setChip(QLabel *chip, const QString &text, const QString &tone);
    void setBanner(const QString &text, const QString &tone);

    Ui::MainWindow *ui;
    GroundStation *m_station;
    QTimer m_uiTimer;
    QMessageBox *m_alarmBox = nullptr;
    QHash<FlightMode, QLabel *> m_modeChips;
    QHash<LinkState, QLabel *> m_linkChips;
};

#endif // MAINWINDOW_H
