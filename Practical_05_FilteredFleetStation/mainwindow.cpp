#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include "fleetregistry.h"
#include "mapprovider.h"
#include "mapscene.h"
#include "mavlinkmanager.h"
#include "mavlinkmessageparser.h"
#include "telemetryhub.h"
#include "uavsimulator.h"

#include <QChart>
#include <QChartView>
#include <QDateTime>
#include <QFileDialog>
#include <QHeaderView>
#include <QLegend>
#include <QLineSeries>
#include <QMessageBox>
#include <QScrollBar>
#include <QStandardPaths>
#include <QValueAxis>
#include <cmath>
#include <limits>

namespace {
constexpr double CHART_WINDOW_S = 30.0;   // ширина окна графика
constexpr int MAX_LOG_ROWS = 200;         // панель журнала хранит 200 строк

enum FleetColumn { ColSysid, ColLastPacket, ColLat, ColLon, ColAlt, ColStatus, ColMode, ColReceived, ColLost };

QLineSeries *makeSeries(const QString &name, const QColor &color, qreal width, Qt::PenStyle style = Qt::SolidLine)
{
    auto *s = new QLineSeries;
    s->setName(name);
    QPen pen(color, width);
    pen.setStyle(style);
    s->setPen(pen);
    return s;
}
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_mavlink(new MavlinkManager(this))
    , m_model(new TelemetryModel(this))
    , m_registry(new FleetRegistry(this))
    , m_hub(new TelemetryHub(this))
    , m_publisher(new UdpTelemetryPublisher(this))
    , m_logger(new FlightLogger(this))
{
    ui->setupUi(this);

    ui->tableFleet->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ui->tableFleet->horizontalHeader()->setStretchLastSection(true);
    // слева: графики над таблицей парка; справа: карта над журналом
    ui->splitterMain->setStretchFactor(0, 3);
    ui->splitterMain->setStretchFactor(1, 2);
    ui->splitterLeft->setStretchFactor(0, 3);
    ui->splitterLeft->setStretchFactor(1, 2);
    ui->splitterRight->setStretchFactor(0, 3);
    ui->splitterRight->setStretchFactor(1, 2);

    // начальные параметры модели — из значений формы
    m_model->setAlpha(ui->doubleSpinAlpha->value());
    m_model->setKalmanParams(ui->doubleSpinKalmanQ->value(), ui->doubleSpinKalmanR->value());
    m_model->setComplementaryAlpha(ui->doubleSpinCompAlpha->value());
    m_model->setActiveFilter(static_cast<TelemetryModel::FilterType>(ui->comboFilter->currentIndex()));
    m_publisher->setTarget(QHostAddress::LocalHost, quint16(ui->spinPublishPort->value()));

    setupCharts();
    setupMap();
    setupConnections();

    // записи, сделанные журналом до подключения окна
    for (const LogRecord &r : m_logger->allRecords())
        onLogRecord(r);

    m_mavlink->startListening(quint16(ui->spinListenPort->value()));
    onActiveFilterChanged(m_model->activeFilter());
    updateLinkStatus();
    updateSimList();
}

MainWindow::~MainWindow()
{
    for (UavSimulator *sim : std::as_const(m_simulators))
        sim->stop();
    // сцена должна отпустить провайдер раньше, чем он будет удалён
    if (m_mapScene)
        m_mapScene->setProvider(nullptr);
    delete ui;
}

// ============================================================================
// Настройка
// ============================================================================

void MainWindow::setupCharts()
{
    // ---- высота: сырая, экспоненциальный, Калман, истинная ----
    m_altChart = new QChart;
    m_altChart->setTitle(tr("Высота: сырые и отфильтрованные данные"));
    m_seriesRaw = makeSeries(tr("Высота сырая"), QColor(0xB0, 0xB6, 0xC0), 1.2);
    m_seriesExp = makeSeries(tr("Высота отфильтрованная (эксп.)"), QColor(0x1F, 0x77, 0xB4), 2.5);
    m_seriesKalman = makeSeries(tr("Калман"), QColor(0xD6, 0x27, 0x28), 2.5);
    m_seriesTrue = makeSeries(tr("Истинная"), QColor(0x2C, 0xA0, 0x2C), 1.2, Qt::DashLine);
    for (QLineSeries *s : {m_seriesRaw, m_seriesTrue, m_seriesExp, m_seriesKalman})
        m_altChart->addSeries(s);

    m_altAxisX = new QValueAxis;
    m_altAxisX->setTitleText(tr("t, с"));
    m_altAxisX->setRange(0, CHART_WINDOW_S);
    m_altAxisY = new QValueAxis;
    m_altAxisY->setTitleText(tr("Высота, м"));
    m_altAxisY->setRange(0, 60);
    m_altChart->addAxis(m_altAxisX, Qt::AlignBottom);
    m_altChart->addAxis(m_altAxisY, Qt::AlignLeft);
    for (QLineSeries *s : {m_seriesRaw, m_seriesTrue, m_seriesExp, m_seriesKalman}) {
        s->attachAxis(m_altAxisX);
        s->attachAxis(m_altAxisY);
    }
    m_altChart->legend()->setVisible(true);
    m_altChart->legend()->setAlignment(Qt::AlignBottom);
    m_altChart->setMargins(QMargins(4, 4, 4, 4));
    ui->chartAltitude->setChart(m_altChart);
    ui->chartAltitude->setRenderHint(QPainter::Antialiasing);

    // ---- крен: гироскоп (дрейф), акселерометр (шум), комплементарный ----
    m_rollChart = new QChart;
    m_rollChart->setTitle(tr("Крен: сенсорное слияние гироскопа и акселерометра"));
    m_seriesAccel = makeSeries(tr("Акселерометр"), QColor(0xB0, 0xB6, 0xC0), 1.2);
    m_seriesGyro = makeSeries(tr("Только гироскоп (дрейф)"), QColor(0xFF, 0x7F, 0x0E), 2.0);
    m_seriesComp = makeSeries(tr("Комплементарный"), QColor(0x94, 0x67, 0xBD), 2.5);
    m_seriesRollTrue = makeSeries(tr("Истинный"), QColor(0x2C, 0xA0, 0x2C), 1.2, Qt::DashLine);
    for (QLineSeries *s : {m_seriesAccel, m_seriesRollTrue, m_seriesGyro, m_seriesComp})
        m_rollChart->addSeries(s);

    m_rollAxisX = new QValueAxis;
    m_rollAxisX->setTitleText(tr("t, с"));
    m_rollAxisX->setRange(0, CHART_WINDOW_S);
    m_rollAxisY = new QValueAxis;
    m_rollAxisY->setTitleText(tr("Крен, °"));
    m_rollAxisY->setRange(-25, 25);
    m_rollChart->addAxis(m_rollAxisX, Qt::AlignBottom);
    m_rollChart->addAxis(m_rollAxisY, Qt::AlignLeft);
    for (QLineSeries *s : {m_seriesAccel, m_seriesRollTrue, m_seriesGyro, m_seriesComp}) {
        s->attachAxis(m_rollAxisX);
        s->attachAxis(m_rollAxisY);
    }
    m_rollChart->legend()->setVisible(true);
    m_rollChart->legend()->setAlignment(Qt::AlignBottom);
    m_rollChart->setMargins(QMargins(4, 4, 4, 4));
    ui->chartRoll->setChart(m_rollChart);
    ui->chartRoll->setRenderHint(QPainter::Antialiasing);
}

void MainWindow::setupMap()
{
    m_mapScene = new MapScene(this);
    ui->mapView->setScene(m_mapScene);
    ui->mapView->setRenderHint(QPainter::Antialiasing);
    ui->mapView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->mapView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // провайдеры — через указатель на абстрактный MapProvider
    m_providers.push_back(std::make_unique<NetworkTileProvider>());
    m_providers.push_back(std::make_unique<OfflineTileProvider>());
    for (const auto &p : m_providers)
        ui->comboMapProvider->addItem(p->name());

    m_mapScene->setProvider(m_providers.front().get());
    ui->labelZoom->setText(tr("zoom %1").arg(m_mapScene->zoom()));
    ui->mapView->centerOn(m_mapScene->toScene(55.7535, 37.6230));

    m_mapTimer.setInterval(400);
    connect(&m_mapTimer, &QTimer::timeout, this, &MainWindow::refreshMap);
    m_mapTimer.start();
    connect(ui->mapView->horizontalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::refreshMap);
    connect(ui->mapView->verticalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::refreshMap);
}

void MainWindow::setupConnections()
{
    // ---------- цепочка: сеть -> модель (фильтры) -> реестр ----------
    connect(m_mavlink, &MavlinkManager::telemetryReceived, m_model, &TelemetryModel::onRawTelemetry);
    connect(m_mavlink, &MavlinkManager::attitudeReceived, m_model, &TelemetryModel::onAttitude);
    connect(m_mavlink, &MavlinkManager::heartbeatReceived, m_model, &TelemetryModel::onHeartbeat);
    connect(m_mavlink, &MavlinkManager::packetReceived, m_registry, &FleetRegistry::onPacket);
    connect(m_model, &TelemetryModel::telemetryFiltered, m_registry, &FleetRegistry::onTelemetry);

    // ---------- один источник — много приёмников ----------
    // vehicleUpdated: хаб публикации, журнал и окно — равноправные подписчики
    connect(m_registry, &FleetRegistry::vehicleUpdated, m_hub, &TelemetryHub::publish);
    connect(m_registry, &FleetRegistry::vehicleUpdated, m_logger, &FlightLogger::onTelemetry);
    connect(m_registry, &FleetRegistry::vehicleUpdated, this, &MainWindow::onVehicleUpdated);

    connect(m_registry, &FleetRegistry::vehicleAppeared, m_logger, &FlightLogger::onVehicleAppeared);
    connect(m_registry, &FleetRegistry::vehicleAppeared, this, &MainWindow::onVehicleAppeared);
    connect(m_registry, &FleetRegistry::vehicleLost, m_logger, &FlightLogger::onVehicleLost);
    connect(m_registry, &FleetRegistry::vehicleLost, m_model, &TelemetryModel::forgetVehicle);
    connect(m_registry, &FleetRegistry::vehicleLost, this, &MainWindow::onVehicleLost);
    connect(m_registry, &FleetRegistry::linkStatsUpdated, this, &MainWindow::onLinkStatsUpdated);
    connect(m_registry, &FleetRegistry::fleetSizeChanged, this, &MainWindow::updateLinkStatus);

    connect(m_model, &TelemetryModel::flightModeChanged, m_logger, &FlightLogger::onFlightModeChanged);
    connect(m_model, &TelemetryModel::flightModeChanged, this, &MainWindow::onFlightModeChanged);
    connect(m_model, &TelemetryModel::armedChanged, m_logger, &FlightLogger::onArmedChanged);

    connect(m_model, &TelemetryModel::rawAltitude, this, &MainWindow::onRawAltitude);
    connect(m_model, &TelemetryModel::filteredAltitudes, this, &MainWindow::onFilteredAltitudes);
    connect(m_model, &TelemetryModel::altitudeMetrics, this, &MainWindow::onAltitudeMetrics);
    connect(m_model, &TelemetryModel::rollSample, this, &MainWindow::onRollSample);
    connect(m_model, &TelemetryModel::rollMetrics, this, &MainWindow::onRollMetrics);
    connect(m_model, &TelemetryModel::activeFilterChanged, this, &MainWindow::onActiveFilterChanged);

    // ---------- публикация ----------
    connect(m_hub, &TelemetryHub::broadcast, m_publisher, &UdpTelemetryPublisher::onBroadcast);
    connect(m_publisher, &UdpTelemetryPublisher::messageSent, this, [this](const QString &, quint64 total) {
        ui->labelPublishCount->setText(tr("отправлено: %1").arg(total));
    });
    connect(ui->checkPublish, &QCheckBox::toggled, m_publisher, &UdpTelemetryPublisher::setEnabled);
    connect(ui->spinPublishPort, &QSpinBox::valueChanged, this, [this](int port) {
        m_publisher->setTarget(QHostAddress::LocalHost, quint16(port));
    });

    // ---------- команды и ошибки ----------
    connect(m_mavlink, &MavlinkManager::commandAckReceived, m_logger,
            [this](quint8 sysid, quint16 command, quint8 result) {
                m_logger->onCommand(sysid, command, Mavlink::resultName(result) + " (" + Mavlink::commandName(command) + ")");
            });
    connect(m_mavlink, &MavlinkManager::errorOccurred, m_logger, [this](const QString &msg) {
        m_logger->onWarning(0, msg);
    });
    connect(m_mavlink, &MavlinkManager::listeningChanged, this, &MainWindow::updateLinkStatus);

    // ---------- журнал ----------
    connect(m_logger, &FlightLogger::recordAdded, this, &MainWindow::onLogRecord);
    connect(ui->comboLogFilter, &QComboBox::currentIndexChanged, this, &MainWindow::applyLogFilter);
    connect(ui->btnExportCsv, &QPushButton::clicked, this, &MainWindow::exportLog);

    // ---------- управление фильтрами (через публичные методы модели) ----------
    connect(ui->comboFilter, &QComboBox::currentIndexChanged, this, &MainWindow::onFilterComboChanged);
    connect(ui->doubleSpinAlpha, &QDoubleSpinBox::valueChanged, m_model, &TelemetryModel::setAlpha);
    connect(ui->doubleSpinKalmanQ, &QDoubleSpinBox::valueChanged, this, [this](double q) {
        m_model->setKalmanParams(q, ui->doubleSpinKalmanR->value());
    });
    connect(ui->doubleSpinKalmanR, &QDoubleSpinBox::valueChanged, this, [this](double r) {
        m_model->setKalmanParams(ui->doubleSpinKalmanQ->value(), r);
    });
    connect(ui->doubleSpinCompAlpha, &QDoubleSpinBox::valueChanged, m_model, &TelemetryModel::setComplementaryAlpha);
    connect(ui->btnResetMetrics, &QPushButton::clicked, m_model, &TelemetryModel::resetMetrics);
    connect(ui->comboChartVehicle, &QComboBox::currentIndexChanged, this, &MainWindow::onChartVehicleChanged);

    // ---------- связь и эмуляторы ----------
    connect(ui->btnListen, &QPushButton::clicked, this, &MainWindow::onListenToggled);
    connect(ui->btnSimStart, &QPushButton::clicked, this, &MainWindow::startSimulator);
    connect(ui->btnSimStop, &QPushButton::clicked, this, &MainWindow::stopSimulator);
    connect(ui->btnArm, &QPushButton::clicked, this, &MainWindow::sendArm);
    connect(ui->btnDisarm, &QPushButton::clicked, this, &MainWindow::sendDisarm);
    connect(ui->btnRtl, &QPushButton::clicked, this, &MainWindow::sendRtl);

    // ---------- карта ----------
    connect(ui->comboMapProvider, &QComboBox::currentIndexChanged, this, &MainWindow::onMapProviderChanged);
    connect(ui->btnZoomIn, &QPushButton::clicked, this, &MainWindow::zoomIn);
    connect(ui->btnZoomOut, &QPushButton::clicked, this, &MainWindow::zoomOut);
    connect(ui->btnCenter, &QPushButton::clicked, this, &MainWindow::centerOnFleet);
}

// ============================================================================
// Графики
// ============================================================================

void MainWindow::appendLimited(QLineSeries *series, double t, double v)
{
    series->append(t, v);
    // храним только видимое окно (+ запас)
    const int extra = series->count() - int(CHART_WINDOW_S * 10 * 1.2);
    if (extra > 0)
        series->removePoints(0, extra);
}

void MainWindow::fitAxes(QValueAxis *axisX, QValueAxis *axisY, const QList<QLineSeries *> &series, double t)
{
    const double x1 = qMax(CHART_WINDOW_S, t);
    axisX->setRange(x1 - CHART_WINDOW_S, x1);

    double lo = std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::lowest();
    for (QLineSeries *s : series) {
        if (!s->isVisible())
            continue;
        const auto pts = s->points();
        for (const QPointF &p : pts) {
            if (p.x() < x1 - CHART_WINDOW_S)
                continue;
            lo = qMin(lo, p.y());
            hi = qMax(hi, p.y());
        }
    }
    if (lo > hi)
        return;
    const double pad = qMax(1.0, (hi - lo) * 0.1);
    axisY->setRange(std::floor(lo - pad), std::ceil(hi + pad));
}

void MainWindow::onRawAltitude(quint8 sysid, double t, double alt)
{
    if (!isChartVehicle(sysid))
        return;
    appendLimited(m_seriesRaw, t, alt);
}

void MainWindow::onFilteredAltitudes(quint8 sysid, double t, double expAlt, double kalmanAlt, double trueAlt)
{
    if (!isChartVehicle(sysid))
        return;
    appendLimited(m_seriesExp, t, expAlt);
    appendLimited(m_seriesKalman, t, kalmanAlt);
    appendLimited(m_seriesTrue, t, trueAlt);
    fitAxes(m_altAxisX, m_altAxisY, {m_seriesRaw, m_seriesExp, m_seriesKalman, m_seriesTrue}, t);
}

void MainWindow::onAltitudeMetrics(quint8 sysid, double rmsRaw, double rmsExp, double rmsKalman)
{
    if (!isChartVehicle(sysid))
        return;
    ui->labelRmsRaw->setText(tr("СКО сырой: %1 м").arg(rmsRaw, 0, 'f', 3));
    ui->labelRmsExp->setText(tr("СКО эксп. (α=%1): %2 м").arg(m_model->alpha(), 0, 'f', 2).arg(rmsExp, 0, 'f', 3));
    ui->labelRmsKalman->setText(tr("СКО Калмана: %1 м").arg(rmsKalman, 0, 'f', 3));
}

void MainWindow::onRollSample(quint8 sysid, double t, double gyroOnly, double accel, double comp, double trueRoll)
{
    if (!isChartVehicle(sysid))
        return;
    appendLimited(m_seriesGyro, t, gyroOnly);
    appendLimited(m_seriesAccel, t, accel);
    appendLimited(m_seriesComp, t, comp);
    appendLimited(m_seriesRollTrue, t, trueRoll);
    fitAxes(m_rollAxisX, m_rollAxisY, {m_seriesGyro, m_seriesAccel, m_seriesComp, m_seriesRollTrue}, t);
}

void MainWindow::onRollMetrics(quint8 sysid, double rmsGyro, double rmsAccel, double rmsComp)
{
    if (!isChartVehicle(sysid))
        return;
    ui->labelRmsGyro->setText(tr("СКО гироскопа: %1°").arg(rmsGyro, 0, 'f', 2));
    ui->labelRmsAccel->setText(tr("СКО акселерометра: %1°").arg(rmsAccel, 0, 'f', 2));
    ui->labelRmsComp->setText(tr("СКО комплементарного: %1°").arg(rmsComp, 0, 'f', 2));
}

void MainWindow::onActiveFilterChanged(TelemetryModel::FilterType type)
{
    // активная линия — толще, остальные — тоньше и полупрозрачные
    auto style = [](QLineSeries *s, QColor c, bool active) {
        if (!active)
            c.setAlpha(110);
        QPen pen(c, active ? 3.0 : 1.3);
        s->setPen(pen);
    };
    style(m_seriesRaw, QColor(0x90, 0x98, 0xA4), type == TelemetryModel::FilterType::None);
    style(m_seriesExp, QColor(0x1F, 0x77, 0xB4), type == TelemetryModel::FilterType::Exponential);
    style(m_seriesKalman, QColor(0xD6, 0x27, 0x28), type == TelemetryModel::FilterType::Kalman);

    m_altChart->setTitle(tr("Высота — активный фильтр: %1").arg(TelemetryModel::filterName(type)));
    statusBar()->showMessage(tr("Активный фильтр: %1 (модель не пересоздаётся)").arg(TelemetryModel::filterName(type)), 4000);
}

void MainWindow::onFilterComboChanged(int index)
{
    m_model->setActiveFilter(static_cast<TelemetryModel::FilterType>(index));
}

void MainWindow::clearChartSeries()
{
    for (QLineSeries *s : {m_seriesRaw, m_seriesExp, m_seriesKalman, m_seriesTrue,
                           m_seriesGyro, m_seriesAccel, m_seriesComp, m_seriesRollTrue})
        s->clear();
}

void MainWindow::onChartVehicleChanged(int index)
{
    Q_UNUSED(index);
    clearChartSeries();
    ui->labelRmsRaw->setText(tr("СКО сырой: —"));
    ui->labelRmsExp->setText(tr("СКО эксп.: —"));
    ui->labelRmsKalman->setText(tr("СКО Калмана: —"));
}

// ============================================================================
// Таблица парка
// ============================================================================

bool MainWindow::isChartVehicle(quint8 sysid) const
{
    const QVariant v = ui->comboChartVehicle->currentData();
    return v.isValid() && quint8(v.toUInt()) == sysid;
}

int MainWindow::rowForSysid(quint8 sysid) const
{
    for (int r = 0; r < ui->tableFleet->rowCount(); ++r) {
        const QTableWidgetItem *it = ui->tableFleet->item(r, ColSysid);
        if (it && it->data(Qt::UserRole).toUInt() == sysid)
            return r;
    }
    return -1;
}

int MainWindow::ensureRow(quint8 sysid)
{
    int row = rowForSysid(sysid);
    if (row >= 0)
        return row;

    // строки упорядочены по sysid
    row = 0;
    while (row < ui->tableFleet->rowCount()
           && ui->tableFleet->item(row, ColSysid)->data(Qt::UserRole).toUInt() < sysid)
        ++row;
    ui->tableFleet->insertRow(row);
    for (int c = 0; c < ui->tableFleet->columnCount(); ++c) {
        auto *item = new QTableWidgetItem;
        item->setTextAlignment(Qt::AlignCenter);
        ui->tableFleet->setItem(row, c, item);
    }
    ui->tableFleet->item(row, ColSysid)->setText(QString::number(sysid));
    ui->tableFleet->item(row, ColSysid)->setData(Qt::UserRole, sysid);
    return row;
}

void MainWindow::setCell(int row, int col, const QString &text)
{
    if (QTableWidgetItem *it = ui->tableFleet->item(row, col))
        it->setText(text);
}

void MainWindow::onVehicleAppeared(quint8 sysid)
{
    const int row = ensureRow(sysid);
    setCell(row, ColStatus, tr("Online"));
    ui->tableFleet->item(row, ColStatus)->setForeground(QColor(0x1B, 0x7F, 0x2A));
    setCell(row, ColMode, m_modes.value(sysid, QStringLiteral("—")));

    if (ui->comboChartVehicle->findData(sysid) < 0) {
        // вставка по порядку sysid
        int pos = 0;
        while (pos < ui->comboChartVehicle->count() && ui->comboChartVehicle->itemData(pos).toUInt() < sysid)
            ++pos;
        ui->comboChartVehicle->insertItem(pos, tr("UAV %1").arg(sysid), sysid);
        if (ui->comboChartVehicle->count() == 1)
            ui->comboChartVehicle->setCurrentIndex(0);
    }
    updateLinkStatus();
}

void MainWindow::onVehicleUpdated(quint8 sysid, double lat, double lon, double alt)
{
    const int row = ensureRow(sysid);
    setCell(row, ColLastPacket, QTime::currentTime().toString("HH:mm:ss.zzz"));
    setCell(row, ColLat, QString::number(lat, 'f', 6));
    setCell(row, ColLon, QString::number(lon, 'f', 6));
    setCell(row, ColAlt, QString::number(alt, 'f', 1));
    if (ui->tableFleet->item(row, ColStatus)->text() != tr("Online")) {
        setCell(row, ColStatus, tr("Online"));
        ui->tableFleet->item(row, ColStatus)->setForeground(QColor(0x1B, 0x7F, 0x2A));
    }

    m_lastPos[sysid] = QPointF(lon, lat);
    m_mapScene->updateVehicle(sysid, lat, lon, m_registry->track(sysid));
    if (!m_mapCentered) {
        m_mapCentered = true;
        ui->mapView->centerOn(m_mapScene->toScene(lat, lon));
    }
}

void MainWindow::onVehicleLost(quint8 sysid)
{
    const int row = rowForSysid(sysid);
    if (row >= 0) {
        setCell(row, ColStatus, tr("Offline"));
        ui->tableFleet->item(row, ColStatus)->setForeground(QColor(0xC6, 0x28, 0x28));
    }
    m_modes.remove(sysid);
    m_mapScene->markVehicleLost(sysid);   // маркер — серый
    updateLinkStatus();
}

void MainWindow::onLinkStatsUpdated(quint8 sysid, quint32 received, quint32 lost)
{
    const int row = rowForSysid(sysid);
    if (row < 0)
        return;
    setCell(row, ColReceived, QString::number(received));
    setCell(row, ColLost, QString::number(lost));
}

void MainWindow::onFlightModeChanged(quint8 sysid, const QString &mode)
{
    m_modes[sysid] = mode;
    const int row = rowForSysid(sysid);
    if (row >= 0)
        setCell(row, ColMode, mode);
}

void MainWindow::updateLinkStatus()
{
    QString text;
    QString color;
    if (!m_mavlink->isListening()) {
        text = tr("Приём остановлен");
        color = "#8a8f98";
        ui->btnListen->setText(tr("Начать приём"));
    } else {
        ui->btnListen->setText(tr("Остановить приём"));
        const int n = m_registry->vehicleCount();
        if (n == 0) {
            text = tr("Связь отсутствует");
            color = "#c62828";
        } else {
            text = tr("Связь есть (БПЛА: %1)").arg(n);
            color = "#1b7f2a";
        }
    }
    ui->labelLinkStatus->setText(QStringLiteral("<b style='color:%1'>●</b> %2").arg(color, text));
}

// ============================================================================
// Журнал
// ============================================================================

void MainWindow::onLogRecord(const LogRecord &record)
{
    const QString who = record.sysid == 0 ? tr("НСУ") : tr("UAV %1").arg(record.sysid);
    auto *item = new QListWidgetItem(QStringLiteral("%1  [%2]  %3: %4")
                                         .arg(record.timestamp.toString("HH:mm:ss"),
                                              record.severity.toUpper(), who, record.message));
    item->setData(Qt::UserRole, record.severity);
    if (record.severity == "critical") {
        item->setForeground(QColor(0xB7, 0x1C, 0x1C));
        QFont f = item->font();
        f.setBold(true);
        item->setFont(f);
    } else if (record.severity == "warning") {
        item->setForeground(QColor(0xB2, 0x6A, 0x00));
    }
    ui->listLog->addItem(item);

    // не более 200 строк: старые удаляются (в файл пишет журнал, а не панель)
    while (ui->listLog->count() > MAX_LOG_ROWS)
        delete ui->listLog->takeItem(0);

    applyLogFilter();
    ui->listLog->scrollToBottom();
}

void MainWindow::applyLogFilter()
{
    // фильтрация — обязанность представления: модель отдаёт полный поток
    const int mode = ui->comboLogFilter->currentIndex();
    for (int i = 0; i < ui->listLog->count(); ++i) {
        QListWidgetItem *it = ui->listLog->item(i);
        const QString sev = it->data(Qt::UserRole).toString();
        bool visible = true;
        if (mode == 1)
            visible = (sev == "critical");
        else if (mode == 2)
            visible = (sev != "info");
        it->setHidden(!visible);
    }
}

void MainWindow::exportLog()
{
    const QString defName = QStringLiteral("flight_log_%1.csv")
                                .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(this, tr("Экспорт журнала"), dir + "/" + defName,
                                                      tr("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    if (m_logger->saveToFile(path)) {
        statusBar()->showMessage(tr("Журнал сохранён: %1 (%2 записей)").arg(path).arg(m_logger->allRecords().size()), 6000);
    } else {
        QMessageBox::warning(this, tr("Экспорт журнала"), tr("Не удалось записать файл:\n%1").arg(path));
    }
}

// ============================================================================
// Связь, эмуляторы, команды
// ============================================================================

void MainWindow::onListenToggled()
{
    if (m_mavlink->isListening())
        m_mavlink->stopListening();
    else
        m_mavlink->startListening(quint16(ui->spinListenPort->value()));
    updateLinkStatus();
}

void MainWindow::startSimulator()
{
    const quint8 sysid = quint8(ui->spinSimSysid->value());
    if (m_simulators.contains(sysid)) {
        statusBar()->showMessage(tr("Эмулятор sysid %1 уже запущен").arg(sysid), 4000);
        return;
    }
    auto *sim = new UavSimulator(sysid, this);
    sim->setPacketLossPercent(ui->checkSimLoss->isChecked() ? 5 : 0);
    if (!sim->start(QHostAddress::LocalHost, quint16(ui->spinListenPort->value()))) {
        delete sim;
        QMessageBox::warning(this, tr("Эмулятор"), tr("Не удалось запустить эмулятор sysid %1").arg(sysid));
        return;
    }
    m_simulators.insert(sysid, sim);
    statusBar()->showMessage(tr("Эмулятор sysid %1 запущен, порт-отправитель %2").arg(sysid).arg(sim->localPort()), 5000);
    ui->spinSimSysid->setValue(qMin(250, sysid + 1));
    updateSimList();
}

void MainWindow::stopSimulator()
{
    quint8 sysid = quint8(ui->spinSimSysid->value());
    if (!m_simulators.contains(sysid)) {
        // удобство: если на спинбоксе «следующий» sysid — останавливаем последний запущенный
        if (m_simulators.isEmpty())
            return;
        sysid = m_simulators.lastKey();
    }
    UavSimulator *sim = m_simulators.take(sysid);
    sim->stop();
    sim->deleteLater();
    statusBar()->showMessage(tr("Эмулятор sysid %1 остановлен — через 3 с аппарат станет Offline").arg(sysid), 5000);
    ui->spinSimSysid->setValue(sysid);
    updateSimList();
}

void MainWindow::updateSimList()
{
    QStringList ids;
    for (auto it = m_simulators.cbegin(); it != m_simulators.cend(); ++it)
        ids << QStringLiteral("%1 (:%2)").arg(it.key()).arg(it.value()->localPort());
    ui->labelSimList->setText(tr("Запущены: %1").arg(ids.isEmpty() ? QStringLiteral("—") : ids.join(", ")));
}

quint8 MainWindow::selectedSysid() const
{
    const QList<QTableWidgetItem *> sel = ui->tableFleet->selectedItems();
    if (!sel.isEmpty()) {
        const int row = sel.first()->row();
        return quint8(ui->tableFleet->item(row, ColSysid)->data(Qt::UserRole).toUInt());
    }
    return quint8(ui->comboChartVehicle->currentData().toUInt());
}

void MainWindow::sendCommandToSelected(quint16 command, float param1, const QString &title)
{
    const quint8 sysid = selectedSysid();
    if (sysid == 0) {
        statusBar()->showMessage(tr("Выберите аппарат в таблице парка"), 4000);
        return;
    }
    if (m_mavlink->sendCommand(sysid, command, param1))
        m_logger->onInfo(sysid, tr("Отправлена команда %1").arg(title));
}

void MainWindow::sendArm()
{
    sendCommandToSelected(Mavlink::CMD_COMPONENT_ARM_DISARM, 1.0f, QStringLiteral("ARM"));
}

void MainWindow::sendDisarm()
{
    sendCommandToSelected(Mavlink::CMD_COMPONENT_ARM_DISARM, 0.0f, QStringLiteral("DISARM"));
}

void MainWindow::sendRtl()
{
    sendCommandToSelected(Mavlink::CMD_NAV_RETURN_TO_LAUNCH, 0.0f, QStringLiteral("RTL"));
}

// ============================================================================
// Карта
// ============================================================================

void MainWindow::onMapProviderChanged(int index)
{
    if (index < 0 || index >= int(m_providers.size()))
        return;
    // полиморфизм вместо if: окно просто передаёт указатель на MapProvider
    m_mapScene->setProvider(m_providers[std::size_t(index)].get());
    refreshMap();
}

void MainWindow::changeZoom(int delta)
{
    // центр карты сохраняем в географических координатах
    const QPointF centerScene = ui->mapView->mapToScene(ui->mapView->viewport()->rect().center());
    const QPointF centerGeo = MapProvider::pixelToLatLon(centerScene, m_mapScene->zoom());
    m_mapScene->setZoom(m_mapScene->zoom() + delta);
    ui->labelZoom->setText(tr("zoom %1").arg(m_mapScene->zoom()));
    ui->mapView->centerOn(m_mapScene->toScene(centerGeo.y(), centerGeo.x()));
    refreshMap();
}

void MainWindow::zoomIn()
{
    changeZoom(+1);
}

void MainWindow::zoomOut()
{
    changeZoom(-1);
}

void MainWindow::centerOnFleet()
{
    if (m_lastPos.isEmpty())
        return;
    double lat = 0, lon = 0;
    for (const QPointF &p : std::as_const(m_lastPos)) {
        lon += p.x();
        lat += p.y();
    }
    ui->mapView->centerOn(m_mapScene->toScene(lat / m_lastPos.size(), lon / m_lastPos.size()));
    refreshMap();
}

void MainWindow::refreshMap()
{
    const QRectF visible = ui->mapView->mapToScene(ui->mapView->viewport()->rect()).boundingRect();
    m_mapScene->updateTiles(visible);
    if (MapProvider *p = m_mapScene->provider())
        ui->labelTileStats->setText(p->statusText());
}
