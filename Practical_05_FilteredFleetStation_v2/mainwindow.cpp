#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include "fleetregistry.h"
#include "mapprovider.h"
#include "mapscene.h"
#include "mavlinkmanager.h"
#include "mavlinkmessageparser.h"
#include "telemetryhub.h"
#include "uavsimulator.h"

#include <QButtonGroup>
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
#include <QStyle>
#include <QValueAxis>
#include <cmath>
#include <limits>

namespace {
constexpr double CHART_WINDOW_S = 30.0;
constexpr int MAX_LOG_ROWS = 300;

enum FleetColumn { ColSysid, ColLastPacket, ColLat, ColLon, ColAlt, ColStatus, ColMode, ColReceived, ColLost };
enum LogColumn { LogTime, LogLevel, LogSource, LogMessage };

// палитра тёмной темы
const QColor C_CARD("#131c26"), C_GRID("#1f2c3b"), C_AXIS("#7f8ea1"), C_TEXT("#d6dee8");
const QColor C_RAW("#64748b"), C_EXP("#22d3ee"), C_KALMAN("#f87171"), C_TRUE("#4ade80");
const QColor C_GYRO("#fbbf24"), C_COMP("#c084fc");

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

    // Виджеты первой страницы QStackedWidget полируются раньше, чем QSS успевает
    // учесть динамические свойства role/tone — переприменяем стиль один раз ко всем.
    const auto widgets = findChildren<QWidget *>();
    for (QWidget *w : widgets) {
        w->style()->unpolish(w);
        w->style()->polish(w);
    }

    QHeaderView *fh = ui->tableFleet->horizontalHeader();
    fh->setSectionResizeMode(QHeaderView::ResizeToContents);
    fh->setStretchLastSection(true);
    ui->tableFleet->verticalHeader()->setDefaultSectionSize(28);
    QHeaderView *lh = ui->tableLog->horizontalHeader();
    lh->setSectionResizeMode(QHeaderView::ResizeToContents);
    lh->setSectionResizeMode(LogMessage, QHeaderView::Stretch);
    ui->tableLog->verticalHeader()->setDefaultSectionSize(26);

    m_model->setAlpha(ui->doubleSpinAlpha->value());
    m_model->setKalmanParams(ui->doubleSpinKalmanQ->value(), ui->doubleSpinKalmanR->value());
    m_model->setComplementaryAlpha(ui->doubleSpinCompAlpha->value());
    m_model->setActiveFilter(static_cast<TelemetryModel::FilterType>(ui->comboFilter->currentIndex()));
    m_publisher->setTarget(QHostAddress::LocalHost, quint16(ui->spinPublishPort->value()));

    setupNavigation();
    setupCharts();
    setupMap();
    setupConnections();

    for (const LogRecord &r : m_logger->allRecords())
        onLogRecord(r);

    m_mavlink->startListening(quint16(ui->spinListenPort->value()));
    onActiveFilterChanged(m_model->activeFilter());
    updateLinkStatus();
    updateSimList();
    updateKpis();
}

MainWindow::~MainWindow()
{
    for (UavSimulator *sim : std::as_const(m_simulators))
        sim->stop();
    if (m_mapScene)
        m_mapScene->setProvider(nullptr);
    delete ui;
}

void MainWindow::setTone(QWidget *w, const QString &tone)
{
    if (w->property("tone").toString() == tone)
        return;
    w->setProperty("tone", tone);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

// ============================================================================
// Настройка
// ============================================================================

void MainWindow::setupNavigation()
{
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    const QList<QPushButton *> nav = {ui->btnNavOverview, ui->btnNavFilter, ui->btnNavRoll, ui->btnNavLog};
    for (int i = 0; i < nav.size(); ++i)
        group->addButton(nav[i], i);
    connect(group, &QButtonGroup::idClicked, ui->stackedPages, &QStackedWidget::setCurrentIndex);
    connect(ui->stackedPages, &QStackedWidget::currentChanged, this, [this](int) { refreshMap(); });
}

QChart *MainWindow::makeChart(const QString &yTitle, QValueAxis *&axisX, QValueAxis *&axisY)
{
    auto *chart = new QChart;
    chart->setBackgroundBrush(C_CARD);
    chart->setBackgroundPen(Qt::NoPen);
    chart->setPlotAreaBackgroundVisible(false);
    chart->setMargins(QMargins(2, 2, 2, 2));
    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignTop);
    chart->legend()->setLabelColor(C_TEXT);

    axisX = new QValueAxis;
    axisY = new QValueAxis;
    axisX->setTitleText(QObject::tr("t, с"));
    axisY->setTitleText(yTitle);
    axisX->setRange(0, CHART_WINDOW_S);
    for (QValueAxis *a : {axisX, axisY}) {
        a->setLabelsColor(C_AXIS);
        a->setTitleBrush(C_AXIS);
        a->setGridLineColor(C_GRID);
        a->setLinePenColor(C_GRID);
        a->setMinorGridLineVisible(false);
        a->setLabelFormat("%.0f");
    }
    chart->addAxis(axisX, Qt::AlignBottom);
    chart->addAxis(axisY, Qt::AlignLeft);
    return chart;
}

void MainWindow::setupCharts()
{
    m_altChart = makeChart(tr("Высота, м"), m_altAxisX, m_altAxisY);
    m_altAxisY->setRange(0, 60);
    m_seriesRaw = makeSeries(tr("Высота сырая"), C_RAW, 1.2);
    m_seriesTrue = makeSeries(tr("Истинная"), C_TRUE, 1.2, Qt::DashLine);
    m_seriesExp = makeSeries(tr("Высота отфильтрованная (эксп.)"), C_EXP, 2.5);
    m_seriesKalman = makeSeries(tr("Калман"), C_KALMAN, 2.5);
    for (QLineSeries *s : {m_seriesRaw, m_seriesTrue, m_seriesExp, m_seriesKalman}) {
        m_altChart->addSeries(s);
        s->attachAxis(m_altAxisX);
        s->attachAxis(m_altAxisY);
    }
    ui->chartAltitude->setChart(m_altChart);
    ui->chartAltitude->setRenderHint(QPainter::Antialiasing);
    ui->chartAltitude->setBackgroundBrush(C_CARD);

    m_rollChart = makeChart(tr("Крен, °"), m_rollAxisX, m_rollAxisY);
    m_rollAxisY->setRange(-25, 25);
    m_seriesAccel = makeSeries(tr("Акселерометр"), C_RAW, 1.2);
    m_seriesRollTrue = makeSeries(tr("Истинный"), C_TRUE, 1.2, Qt::DashLine);
    m_seriesGyro = makeSeries(tr("Только гироскоп (дрейф)"), C_GYRO, 2.0);
    m_seriesComp = makeSeries(tr("Комплементарный"), C_COMP, 2.5);
    for (QLineSeries *s : {m_seriesAccel, m_seriesRollTrue, m_seriesGyro, m_seriesComp}) {
        m_rollChart->addSeries(s);
        s->attachAxis(m_rollAxisX);
        s->attachAxis(m_rollAxisY);
    }
    ui->chartRoll->setChart(m_rollChart);
    ui->chartRoll->setRenderHint(QPainter::Antialiasing);
    ui->chartRoll->setBackgroundBrush(C_CARD);
}

void MainWindow::setupMap()
{
    m_mapScene = new MapScene(this);
    ui->mapView->setScene(m_mapScene);
    ui->mapView->setRenderHint(QPainter::Antialiasing);
    ui->mapView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->mapView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_providers.push_back(std::make_unique<NetworkTileProvider>());
    m_providers.push_back(std::make_unique<OfflineTileProvider>());
    for (const auto &p : m_providers)
        ui->comboMapProvider->addItem(p->name());

    m_mapScene->setProvider(m_providers.front().get());
    ui->labelZoom->setText(QStringLiteral("z%1").arg(m_mapScene->zoom()));
    ui->mapView->centerOn(m_mapScene->toScene(55.7535, 37.6230));

    m_mapTimer.setInterval(400);
    connect(&m_mapTimer, &QTimer::timeout, this, &MainWindow::refreshMap);
    m_mapTimer.start();
    connect(ui->mapView->horizontalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::refreshMap);
    connect(ui->mapView->verticalScrollBar(), &QScrollBar::valueChanged, this, &MainWindow::refreshMap);
}

void MainWindow::setupConnections()
{
    // цепочка: сеть -> модель (фильтры) -> реестр
    connect(m_mavlink, &MavlinkManager::telemetryReceived, m_model, &TelemetryModel::onRawTelemetry);
    connect(m_mavlink, &MavlinkManager::attitudeReceived, m_model, &TelemetryModel::onAttitude);
    connect(m_mavlink, &MavlinkManager::heartbeatReceived, m_model, &TelemetryModel::onHeartbeat);
    connect(m_mavlink, &MavlinkManager::packetReceived, m_registry, &FleetRegistry::onPacket);
    connect(m_model, &TelemetryModel::telemetryFiltered, m_registry, &FleetRegistry::onTelemetry);

    // один источник — много приёмников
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

    // публикация
    connect(m_hub, &TelemetryHub::broadcast, m_publisher, &UdpTelemetryPublisher::onBroadcast);
    connect(m_publisher, &UdpTelemetryPublisher::messageSent, this, [this](const QString &, quint64 total) {
        m_published = total;
        ui->labelPublishCount->setText(tr("отправлено: %1").arg(total));
    });
    connect(ui->checkPublish, &QCheckBox::toggled, this, [this](bool on) {
        m_publisher->setEnabled(on);
        setTone(ui->labelPublishCount, on ? "blue" : "dim");
    });
    connect(ui->spinPublishPort, &QSpinBox::valueChanged, this, [this](int port) {
        m_publisher->setTarget(QHostAddress::LocalHost, quint16(port));
    });
    setTone(ui->labelPublishCount, "blue");

    // команды и ошибки
    connect(m_mavlink, &MavlinkManager::commandAckReceived, m_logger,
            [this](quint8 sysid, quint16 command, quint8 result) {
                m_logger->onCommand(sysid, command, Mavlink::resultName(result) + " (" + Mavlink::commandName(command) + ")");
            });
    connect(m_mavlink, &MavlinkManager::errorOccurred, m_logger, [this](const QString &msg) { m_logger->onWarning(0, msg); });
    connect(m_mavlink, &MavlinkManager::listeningChanged, this, &MainWindow::updateLinkStatus);

    // журнал
    connect(m_logger, &FlightLogger::recordAdded, this, &MainWindow::onLogRecord);
    connect(ui->comboLogFilter, &QComboBox::currentIndexChanged, this, &MainWindow::applyLogFilter);
    connect(ui->btnExportCsv, &QPushButton::clicked, this, &MainWindow::exportLog);

    // фильтры — через публичные методы модели
    connect(ui->comboFilter, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_model->setActiveFilter(static_cast<TelemetryModel::FilterType>(i));
    });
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

    // связь, эмуляторы, команды
    connect(ui->btnListen, &QPushButton::clicked, this, &MainWindow::onListenToggled);
    connect(ui->btnSimStart, &QPushButton::clicked, this, &MainWindow::startSimulator);
    connect(ui->btnSimStop, &QPushButton::clicked, this, &MainWindow::stopSimulator);
    connect(ui->btnArm, &QPushButton::clicked, this, [this] { sendCommand(Mavlink::CMD_COMPONENT_ARM_DISARM, 1.0f, "ARM"); });
    connect(ui->btnDisarm, &QPushButton::clicked, this, [this] { sendCommand(Mavlink::CMD_COMPONENT_ARM_DISARM, 0.0f, "DISARM"); });
    connect(ui->btnRtl, &QPushButton::clicked, this, [this] { sendCommand(Mavlink::CMD_NAV_RETURN_TO_LAUNCH, 0.0f, "RTL"); });

    // карта
    connect(ui->comboMapProvider, &QComboBox::currentIndexChanged, this, &MainWindow::onMapProviderChanged);
    connect(ui->btnZoomIn, &QPushButton::clicked, this, [this] { changeZoom(+1); });
    connect(ui->btnZoomOut, &QPushButton::clicked, this, [this] { changeZoom(-1); });
    connect(ui->btnCenter, &QPushButton::clicked, this, &MainWindow::centerOnFleet);
}

// ============================================================================
// Графики
// ============================================================================

void MainWindow::appendLimited(QLineSeries *series, double t, double v)
{
    series->append(t, v);
    const int extra = series->count() - int(CHART_WINDOW_S * 10 * 1.2);
    if (extra > 0)
        series->removePoints(0, extra);
}

void MainWindow::fitAxes(QValueAxis *axisX, QValueAxis *axisY, const QList<QLineSeries *> &series, double t)
{
    const double x1 = qMax(CHART_WINDOW_S, t);
    axisX->setRange(x1 - CHART_WINDOW_S, x1);
    double lo = std::numeric_limits<double>::max(), hi = std::numeric_limits<double>::lowest();
    for (QLineSeries *s : series) {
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

bool MainWindow::isChartVehicle(quint8 sysid) const
{
    const QVariant v = ui->comboChartVehicle->currentData();
    return v.isValid() && quint8(v.toUInt()) == sysid;
}

void MainWindow::onRawAltitude(quint8 sysid, double t, double alt)
{
    if (isChartVehicle(sysid))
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
    ui->valRmsRaw->setText(QString::number(rmsRaw, 'f', 3));
    ui->valRmsExp->setText(QString::number(rmsExp, 'f', 3));
    ui->valRmsKalman->setText(QString::number(rmsKalman, 'f', 3));
    ui->capRmsExp->setText(tr("СКО экспоненциального (α=%1), м").arg(m_model->alpha(), 0, 'f', 2));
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
    ui->valRmsGyro->setText(QString::number(rmsGyro, 'f', 2));
    ui->valRmsAccel->setText(QString::number(rmsAccel, 'f', 2));
    ui->valRmsComp->setText(QString::number(rmsComp, 'f', 2));
}

void MainWindow::onActiveFilterChanged(TelemetryModel::FilterType type)
{
    auto style = [](QLineSeries *s, QColor c, bool active) {
        if (!active)
            c.setAlpha(110);
        s->setPen(QPen(c, active ? 3.0 : 1.3));
    };
    style(m_seriesRaw, C_RAW, type == TelemetryModel::FilterType::None);
    style(m_seriesExp, C_EXP, type == TelemetryModel::FilterType::Exponential);
    style(m_seriesKalman, C_KALMAN, type == TelemetryModel::FilterType::Kalman);
    ui->cardAltChartTitle->setText(tr("ВЫСОТА · АКТИВНЫЙ ФИЛЬТР: %1").arg(TelemetryModel::filterName(type).toUpper()));
    statusBar()->showMessage(tr("Активный фильтр: %1 (модель не пересоздаётся)").arg(TelemetryModel::filterName(type)), 4000);
}

void MainWindow::clearChartSeries()
{
    for (QLineSeries *s : {m_seriesRaw, m_seriesExp, m_seriesKalman, m_seriesTrue,
                           m_seriesGyro, m_seriesAccel, m_seriesComp, m_seriesRollTrue})
        s->clear();
}

void MainWindow::onChartVehicleChanged(int)
{
    clearChartSeries();
    for (QLabel *l : {ui->valRmsRaw, ui->valRmsExp, ui->valRmsKalman, ui->valRmsGyro, ui->valRmsAccel, ui->valRmsComp})
        l->setText(QStringLiteral("—"));
}

// ============================================================================
// Парк
// ============================================================================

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
    row = 0;
    while (row < ui->tableFleet->rowCount() && ui->tableFleet->item(row, ColSysid)->data(Qt::UserRole).toUInt() < sysid)
        ++row;
    ui->tableFleet->insertRow(row);
    for (int c = 0; c < ui->tableFleet->columnCount(); ++c) {
        auto *item = new QTableWidgetItem;
        item->setTextAlignment(Qt::AlignCenter);
        ui->tableFleet->setItem(row, c, item);
    }
    auto *id = ui->tableFleet->item(row, ColSysid);
    id->setText(QStringLiteral("UAV %1").arg(sysid));
    id->setData(Qt::UserRole, sysid);
    QFont f = id->font();
    f.setBold(true);
    id->setFont(f);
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
    if (ui->tableFleet->item(row, ColStatus)->text() == tr("● Offline"))
        --m_offline;
    setCell(row, ColStatus, tr("● Online"));
    ui->tableFleet->item(row, ColStatus)->setForeground(QColor("#4ade80"));
    setCell(row, ColMode, m_modes.value(sysid, QStringLiteral("—")));

    if (ui->comboChartVehicle->findData(sysid) < 0) {
        int pos = 0;
        while (pos < ui->comboChartVehicle->count() && ui->comboChartVehicle->itemData(pos).toUInt() < sysid)
            ++pos;
        ui->comboChartVehicle->insertItem(pos, tr("UAV %1").arg(sysid), sysid);
        if (ui->comboChartVehicle->count() == 1)
            ui->comboChartVehicle->setCurrentIndex(0);
    }
    updateLinkStatus();
    updateKpis();
}

void MainWindow::onVehicleUpdated(quint8 sysid, double lat, double lon, double alt)
{
    const int row = ensureRow(sysid);
    setCell(row, ColLastPacket, QTime::currentTime().toString("HH:mm:ss.zzz"));
    setCell(row, ColLat, QString::number(lat, 'f', 6));
    setCell(row, ColLon, QString::number(lon, 'f', 6));
    setCell(row, ColAlt, tr("%1 м").arg(alt, 0, 'f', 1));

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
        setCell(row, ColStatus, tr("● Offline"));
        ui->tableFleet->item(row, ColStatus)->setForeground(QColor("#f87171"));
        ++m_offline;
    }
    m_modes.remove(sysid);
    m_mapScene->markVehicleLost(sysid);
    updateLinkStatus();
    updateKpis();
}

void MainWindow::onLinkStatsUpdated(quint8 sysid, quint32 received, quint32 lost)
{
    m_stats[sysid] = qMakePair(received, lost);
    const int row = rowForSysid(sysid);
    if (row >= 0) {
        setCell(row, ColReceived, QString::number(received));
        setCell(row, ColLost, QString::number(lost));
        ui->tableFleet->item(row, ColLost)->setForeground(lost ? QColor("#fbbf24") : QColor("#d6dee8"));
    }
    updateKpis();
}

void MainWindow::onFlightModeChanged(quint8 sysid, const QString &mode)
{
    m_modes[sysid] = mode;
    const int row = rowForSysid(sysid);
    if (row >= 0)
        setCell(row, ColMode, mode);
}

void MainWindow::updateKpis()
{
    quint64 received = 0, lost = 0;
    for (const auto &p : std::as_const(m_stats)) {
        received += p.first;
        lost += p.second;
    }
    ui->valOnline->setText(QString::number(m_registry->vehicleCount()));
    ui->valOffline->setText(QString::number(m_offline));
    ui->valPackets->setText(QString::number(received));
    ui->valLost->setText(QString::number(lost));
    ui->valPublished->setText(QString::number(m_published));
    setTone(ui->valOffline, m_offline ? "red" : "");
    setTone(ui->valLost, lost ? "amber" : "");
}

void MainWindow::updateLinkStatus()
{
    if (!m_mavlink->isListening()) {
        ui->labelLinkStatus->setText(tr("Приём остановлен"));
        setTone(ui->labelLinkStatus, "grey");
        ui->btnListen->setText(tr("Начать приём"));
        return;
    }
    ui->btnListen->setText(tr("Остановить приём"));
    const int n = m_registry->vehicleCount();
    ui->labelLinkStatus->setText(n ? tr("Связь есть · БПЛА: %1").arg(n) : tr("Связь отсутствует"));
    setTone(ui->labelLinkStatus, n ? "green" : "red");
}

// ============================================================================
// Журнал
// ============================================================================

void MainWindow::onLogRecord(const LogRecord &record)
{
    const int row = ui->tableLog->rowCount();
    ui->tableLog->insertRow(row);
    auto *time = new QTableWidgetItem(record.timestamp.toString("HH:mm:ss"));
    auto *level = new QTableWidgetItem(record.severity.toUpper());
    auto *source = new QTableWidgetItem(record.sysid == 0 ? tr("НСУ") : tr("UAV %1").arg(record.sysid));
    auto *msg = new QTableWidgetItem(record.message);
    msg->setToolTip(record.message);
    QColor color("#5ccfe6");
    if (record.severity == "critical") color = QColor("#f87171");
    else if (record.severity == "warning") color = QColor("#fbbf24");
    level->setForeground(color);
    QFont f = level->font();
    f.setBold(true);
    level->setFont(f);
    level->setData(Qt::UserRole, record.severity);
    if (record.severity == "critical")
        msg->setForeground(QColor("#fca5a5"));
    time->setForeground(QColor("#7f8ea1"));
    ui->tableLog->setItem(row, LogTime, time);
    ui->tableLog->setItem(row, LogLevel, level);
    ui->tableLog->setItem(row, LogSource, source);
    ui->tableLog->setItem(row, LogMessage, msg);

    while (ui->tableLog->rowCount() > MAX_LOG_ROWS)
        ui->tableLog->removeRow(0);
    applyLogFilter();
    ui->tableLog->scrollToBottom();

    if (record.severity == "critical")
        statusBar()->showMessage(tr("CRITICAL · %1").arg(record.message), 8000);
}

void MainWindow::applyLogFilter()
{
    // фильтрация — обязанность представления: модель отдаёт полный поток
    const int mode = ui->comboLogFilter->currentIndex();
    for (int r = 0; r < ui->tableLog->rowCount(); ++r) {
        const QString sev = ui->tableLog->item(r, LogLevel)->data(Qt::UserRole).toString();
        ui->tableLog->setRowHidden(r, (mode == 1 && sev != "critical") || (mode == 2 && sev == "info"));
    }
}

void MainWindow::exportLog()
{
    const QString def = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                        + QStringLiteral("/flight_log_%1.csv").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    const QString path = QFileDialog::getSaveFileName(this, tr("Экспорт журнала"), def, tr("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    if (m_logger->saveToFile(path))
        statusBar()->showMessage(tr("Журнал сохранён: %1").arg(path), 6000);
    else
        QMessageBox::warning(this, tr("Экспорт журнала"), tr("Не удалось записать файл:\n%1").arg(path));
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
        ids << QStringLiteral("UAV %1 (:%2)").arg(it.key()).arg(it.value()->localPort());
    ui->labelSimList->setText(ids.isEmpty() ? tr("Запущенных эмуляторов нет") : tr("Запущены: %1").arg(ids.join(", ")));
}

quint8 MainWindow::selectedSysid() const
{
    const QList<QTableWidgetItem *> sel = ui->tableFleet->selectedItems();
    if (!sel.isEmpty())
        return quint8(ui->tableFleet->item(sel.first()->row(), ColSysid)->data(Qt::UserRole).toUInt());
    return quint8(ui->comboChartVehicle->currentData().toUInt());
}

void MainWindow::sendCommand(quint16 command, float param, const QString &title)
{
    const quint8 sysid = selectedSysid();
    if (sysid == 0) {
        statusBar()->showMessage(tr("Выберите аппарат в таблице парка"), 4000);
        return;
    }
    if (m_mavlink->sendCommand(sysid, command, param))
        m_logger->onInfo(sysid, tr("Отправлена команда %1").arg(title));
}

// ============================================================================
// Карта
// ============================================================================

void MainWindow::onMapProviderChanged(int index)
{
    if (index < 0 || index >= int(m_providers.size()))
        return;
    m_mapScene->setProvider(m_providers[std::size_t(index)].get());   // полиморфизм вместо if
    refreshMap();
}

void MainWindow::changeZoom(int delta)
{
    const QPointF centerScene = ui->mapView->mapToScene(ui->mapView->viewport()->rect().center());
    const QPointF centerGeo = MapProvider::pixelToLatLon(centerScene, m_mapScene->zoom());
    m_mapScene->setZoom(m_mapScene->zoom() + delta);
    ui->labelZoom->setText(QStringLiteral("z%1").arg(m_mapScene->zoom()));
    ui->mapView->centerOn(m_mapScene->toScene(centerGeo.y(), centerGeo.x()));
    refreshMap();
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
    ui->valPublished->setText(QString::number(m_published));
}
