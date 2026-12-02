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
class QChartView;
class QLabel;
class QPushButton;
class MavlinkManager;
class FleetRegistry;
class TelemetryHub;
class UdpTelemetryPublisher;
class MapProvider;
class MapScene;
class UavSimulator;

// Версия 2 интерфейса: боковая навигация по разделам (обзор / фильтрация /
// крен / журнал), плитки метрик, тёмные графики. Модель и сетевой слой — без изменений.
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onRawAltitude(quint8 sysid, double t, double alt);
    void onFilteredAltitudes(quint8 sysid, double t, double expAlt, double kalmanAlt, double trueAlt);
    void onAltitudeMetrics(quint8 sysid, double rmsRaw, double rmsExp, double rmsKalman);
    void onRollSample(quint8 sysid, double t, double gyroOnly, double accel, double comp, double trueRoll);
    void onRollMetrics(quint8 sysid, double rmsGyro, double rmsAccel, double rmsComp);
    void onActiveFilterChanged(TelemetryModel::FilterType type);
    void onFlightModeChanged(quint8 sysid, const QString &mode);

    void onVehicleAppeared(quint8 sysid);
    void onVehicleUpdated(quint8 sysid, double lat, double lon, double alt);
    void onVehicleLost(quint8 sysid);
    void onLinkStatsUpdated(quint8 sysid, quint32 received, quint32 lost);
    void updateLinkStatus();
    void updateKpis();

    void onLogRecord(const LogRecord &record);
    void applyLogFilter();
    void exportLog();

    void onChartVehicleChanged(int index);
    void onListenToggled();
    void startSimulator();
    void stopSimulator();
    void sendCommand(quint16 command, float param, const QString &title);

    void onMapProviderChanged(int index);
    void changeZoom(int delta);
    void centerOnFleet();
    void refreshMap();

private:
    void setupNavigation();
    void setupCharts();
    void setupMap();
    void setupConnections();
    bool isChartVehicle(quint8 sysid) const;
    int rowForSysid(quint8 sysid) const;
    int ensureRow(quint8 sysid);
    void setCell(int row, int col, const QString &text);
    quint8 selectedSysid() const;
    void clearChartSeries();
    void updateSimList();
    static void setTone(QWidget *w, const QString &tone);
    static QChart *makeChart(const QString &yTitle, QValueAxis *&axisX, QValueAxis *&axisY);
    static void appendLimited(QLineSeries *series, double t, double v);
    static void fitAxes(QValueAxis *axisX, QValueAxis *axisY, const QList<QLineSeries *> &series, double t);

    Ui::MainWindow *ui;

    MavlinkManager *m_mavlink;
    TelemetryModel *m_model;
    FleetRegistry *m_registry;
    TelemetryHub *m_hub;
    UdpTelemetryPublisher *m_publisher;
    FlightLogger *m_logger;

    QMap<quint8, UavSimulator *> m_simulators;

    QChart *m_altChart = nullptr;
    QLineSeries *m_seriesRaw = nullptr, *m_seriesExp = nullptr, *m_seriesKalman = nullptr, *m_seriesTrue = nullptr;
    QValueAxis *m_altAxisX = nullptr, *m_altAxisY = nullptr;

    QChart *m_rollChart = nullptr;
    QLineSeries *m_seriesGyro = nullptr, *m_seriesAccel = nullptr, *m_seriesComp = nullptr, *m_seriesRollTrue = nullptr;
    QValueAxis *m_rollAxisX = nullptr, *m_rollAxisY = nullptr;

    MapScene *m_mapScene = nullptr;
    std::vector<std::unique_ptr<MapProvider>> m_providers;
    QTimer m_mapTimer;
    bool m_mapCentered = false;

    QMap<quint8, QString> m_modes;
    QMap<quint8, QPointF> m_lastPos;
    QMap<quint8, QPair<quint32, quint32>> m_stats;   // sysid -> (принято, потеряно)
    int m_offline = 0;
    quint64 m_published = 0;
};

#endif // MAINWINDOW_H
