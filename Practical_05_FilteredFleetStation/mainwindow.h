#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "flightlogger.h"
#include "telemetrymodel.h"

#include <QMainWindow>
#include <QMap>
#include <QTimer>
#include <memory>
#include <vector>

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class QChart;
class QLineSeries;
class QValueAxis;
class MavlinkManager;
class FleetRegistry;
class TelemetryHub;
class UdpTelemetryPublisher;
class MapProvider;
class MapScene;
class UavSimulator;

// Представление: только отображение и передача действий оператора в модель
// через её публичные методы. Модель, реестр, хаб и журнал о окне не знают.
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    // --- данные модели ---
    void onRawAltitude(quint8 sysid, double t, double alt);
    void onFilteredAltitudes(quint8 sysid, double t, double expAlt, double kalmanAlt, double trueAlt);
    void onAltitudeMetrics(quint8 sysid, double rmsRaw, double rmsExp, double rmsKalman);
    void onRollSample(quint8 sysid, double t, double gyroOnly, double accel, double comp, double trueRoll);
    void onRollMetrics(quint8 sysid, double rmsGyro, double rmsAccel, double rmsComp);
    void onActiveFilterChanged(TelemetryModel::FilterType type);
    void onFlightModeChanged(quint8 sysid, const QString &mode);

    // --- реестр парка ---
    void onVehicleAppeared(quint8 sysid);
    void onVehicleUpdated(quint8 sysid, double lat, double lon, double alt);
    void onVehicleLost(quint8 sysid);
    void onLinkStatsUpdated(quint8 sysid, quint32 received, quint32 lost);
    void updateLinkStatus();

    // --- журнал ---
    void onLogRecord(const LogRecord &record);
    void applyLogFilter();
    void exportLog();

    // --- действия оператора ---
    void onFilterComboChanged(int index);
    void onChartVehicleChanged(int index);
    void onListenToggled();
    void startSimulator();
    void stopSimulator();
    void sendArm();
    void sendDisarm();
    void sendRtl();

    // --- карта ---
    void onMapProviderChanged(int index);
    void zoomIn();
    void zoomOut();
    void centerOnFleet();
    void refreshMap();

private:
    void setupCharts();
    void setupMap();
    void setupConnections();
    bool isChartVehicle(quint8 sysid) const;
    int rowForSysid(quint8 sysid) const;
    int ensureRow(quint8 sysid);
    void setCell(int row, int col, const QString &text);
    quint8 selectedSysid() const;
    void sendCommandToSelected(quint16 command, float param1, const QString &title);
    void clearChartSeries();
    void updateSimList();
    void changeZoom(int delta);
    static void appendLimited(QLineSeries *series, double t, double v);
    static void fitAxes(QValueAxis *axisX, QValueAxis *axisY, const QList<QLineSeries *> &series, double t);

    Ui::MainWindow *ui;

    // модель и сетевой слой
    MavlinkManager *m_mavlink;
    TelemetryModel *m_model;
    FleetRegistry *m_registry;
    TelemetryHub *m_hub;
    UdpTelemetryPublisher *m_publisher;
    FlightLogger *m_logger;

    // эмуляторы, запущенные из окна
    QMap<quint8, UavSimulator *> m_simulators;

    // график высоты
    QChart *m_altChart = nullptr;
    QLineSeries *m_seriesRaw = nullptr;
    QLineSeries *m_seriesExp = nullptr;
    QLineSeries *m_seriesKalman = nullptr;
    QLineSeries *m_seriesTrue = nullptr;
    QValueAxis *m_altAxisX = nullptr;
    QValueAxis *m_altAxisY = nullptr;

    // график крена
    QChart *m_rollChart = nullptr;
    QLineSeries *m_seriesGyro = nullptr;
    QLineSeries *m_seriesAccel = nullptr;
    QLineSeries *m_seriesComp = nullptr;
    QLineSeries *m_seriesRollTrue = nullptr;
    QValueAxis *m_rollAxisX = nullptr;
    QValueAxis *m_rollAxisY = nullptr;

    // карта
    MapScene *m_mapScene = nullptr;
    std::vector<std::unique_ptr<MapProvider>> m_providers;
    QTimer m_mapTimer;
    bool m_mapCentered = false;

    QMap<quint8, QString> m_modes;    // последний режим (heartbeat может прийти раньше телеметрии)
    QMap<quint8, QPointF> m_lastPos;  // для центрирования карты (x = lon, y = lat)
};

#endif // MAINWINDOW_H
