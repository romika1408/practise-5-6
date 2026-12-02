#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "flightlogger.h"
#include "flightstatemachine.h"
#include "groundstation.h"
#include "linkmonitor.h"
#include "telemetrymodel.h"

#include <QMainWindow>
#include <QTimer>

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class QLabel;
class QMessageBox;

// Представление: только реакция на сигналы контура безопасности и передача
// действий оператора в GroundStation::request(). Проверок диапазонов, CRC
// и таблицы переходов здесь нет.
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
    static void setBadge(QLabel *label, const QString &text, const QString &bg, const QString &fg = "#ffffff");

    Ui::MainWindow *ui;
    GroundStation *m_station;
    QTimer m_uiTimer;
    QMessageBox *m_alarmBox = nullptr;
};

#endif // MAINWINDOW_H
