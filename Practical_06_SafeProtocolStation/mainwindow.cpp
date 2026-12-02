#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include <QDateTime>
#include <QFileDialog>
#include <QMessageBox>
#include <QStandardPaths>

namespace {
constexpr int MAX_LOG_ROWS = 300;
const char *GREEN = "#2e7d32";
const char *YELLOW = "#f9a825";
const char *RED = "#c62828";
const char *BLUE = "#1565c0";
const char *GREY = "#757575";
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_station(new GroundStation(this))
{
    ui->setupUi(this);

    QFont big = ui->labelMode->font();
    big.setPointSize(big.pointSize() + 8);
    big.setBold(true);
    ui->labelMode->setFont(big);
    ui->labelMode->setMinimumHeight(48);
    QFont mid = ui->labelLink->font();
    mid.setPointSize(mid.pointSize() + 3);
    mid.setBold(true);
    ui->labelLink->setFont(mid);
    ui->labelLink->setMinimumHeight(32);

    FlightStateMachine *fsm = m_station->stateMachine();
    TelemetryModel *model = m_station->model();

    // ---------- режим (вариант 3 задания 1: цвет по сигналу modeChanged) ----------
    connect(fsm, &FlightStateMachine::modeChanged, this, &MainWindow::onModeChanged);
    connect(m_station, &GroundStation::operatorRejected, this, &MainWindow::onRejected);
    connect(m_station, &GroundStation::operatorInfo, this, &MainWindow::onInfo);

    // ---------- связь ----------
    connect(m_station->linkMonitor(), &LinkMonitor::linkStateChanged, this, &MainWindow::onLinkStateChanged);
    connect(m_station, &GroundStation::commandsEnabledChanged, this, &MainWindow::onCommandsEnabled);
    connect(m_station, &GroundStation::firstLinkLossAlarm, this, &MainWindow::onLinkLossAlarm);
    connect(m_station, &GroundStation::registrationChanged, this, [this](bool reg) {
        ui->labelRegistration->setText(reg ? tr("подтверждена") : tr("нет"));
    });
    connect(m_station, &GroundStation::pendingCommandsChanged, ui->labelPending, &QLabel::setText);
    connect(ui->btnResetAlarm, &QPushButton::clicked, m_station, &GroundStation::resetLinkAlarm);

    // ---------- телеметрия и качество ----------
    connect(model, &TelemetryModel::telemetryUpdated, this, &MainWindow::onTelemetry);
    connect(model, &TelemetryModel::qualityChanged, this, &MainWindow::onQuality);
    connect(model, &TelemetryModel::freshnessChanged, this, [this](quint8, bool fresh) {
        setBadge(ui->labelFresh, fresh ? tr("актуальны") : tr("устарели (> 2 с)"), fresh ? GREEN : RED);
    });
    connect(model, &TelemetryModel::quarantineStarted, this, [this](quint8, int seconds, const QString &) {
        setBadge(ui->labelTrust, tr("Данные недоверенные (карантин %1 с)").arg(seconds), RED);
    });
    connect(model, &TelemetryModel::quarantineEnded, this, [this](quint8) {
        setBadge(ui->labelTrust, tr("доверенный"), GREEN);
    });
    connect(model, &TelemetryModel::consistencyChanged, this, [this](quint8, bool ok, const QString &) {
        setBadge(ui->labelConsistency, ok ? tr("согласованы") : tr("расхождение > 50 м"), ok ? GREEN : YELLOW, ok ? "#ffffff" : "#000000");
    });
    connect(model, &TelemetryModel::vehicleStateChanged, this, [this](quint8, quint8 state) {
        ui->labelVehicleState->setText(MyProtocol::vehicleStateName(state));
    });

    // ---------- журнал ----------
    connect(m_station->logger(), &FlightLogger::recordAdded, this, &MainWindow::onLogRecord);
    connect(ui->comboLogFilter, &QComboBox::currentIndexChanged, this, &MainWindow::applyLogFilter);
    connect(ui->btnExportCsv, &QPushButton::clicked, this, &MainWindow::exportLog);
    for (const LogRecord &r : m_station->logger()->allRecords())
        onLogRecord(r);

    // ---------- команды оператора: только через GroundStation::request ----------
    connect(ui->btnArm, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Arm); });
    connect(ui->btnTakeoff, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Takeoff); });
    connect(ui->btnReturn, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Return); });
    connect(ui->btnLand, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Land); });
    connect(ui->btnStop, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Stop); });
    connect(ui->btnParams, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::RequestParams); });

    m_uiTimer.setInterval(250);
    connect(&m_uiTimer, &QTimer::timeout, this, &MainWindow::updateSilence);
    m_uiTimer.start();

    // начальное отображение: Idle, связь Lost, команды заблокированы
    onModeChanged(fsm->mode());
    onLinkStateChanged(m_station->linkMonitor()->state());
    onCommandsEnabled(m_station->commandsEnabled());
    setBadge(ui->labelFresh, tr("нет данных"), GREY);
    setBadge(ui->labelTrust, tr("доверенный"), GREEN);
    setBadge(ui->labelConsistency, tr("—"), GREY);
    ui->labelReject->clear();

    m_station->start(14550, QHostAddress::LocalHost, 14600);
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::setBadge(QLabel *label, const QString &text, const QString &bg, const QString &fg)
{
    label->setText(text);
    label->setStyleSheet(QStringLiteral("QLabel { background:%1; color:%2; border-radius:4px; padding:2px 8px; }").arg(bg, fg));
}

void MainWindow::trigger(GroundStation::Action action)
{
    // при деградации канала критичные команды требуют явного подтверждения оператора
    if (m_station->needsConfirmation(action)) {
        const auto answer = QMessageBox::question(
            this, tr("Канал деградирует"),
            tr("Канал связи деградирует: пакеты приходят с перебоями.\nВсё равно отправить команду «%1»?")
                .arg(GroundStation::actionName(action)));
        if (answer != QMessageBox::Yes) {
            m_station->logger()->info(m_station->vehicleSysid(),
                                      tr("Оператор отменил команду «%1» при деградации канала").arg(GroundStation::actionName(action)));
            return;
        }
    }
    m_station->request(action, ui->spinTakeoffAlt->value());
}

void MainWindow::onModeChanged(FlightMode mode)
{
    QString bg;
    QString fg = "#ffffff";
    switch (mode) {
    case FlightMode::Idle: bg = GREY; break;
    case FlightMode::Armed: bg = YELLOW; fg = "#000000"; break;
    case FlightMode::Takeoff:
    case FlightMode::Cruise:
    case FlightMode::Return:
    case FlightMode::Land: bg = GREEN; break;
    case FlightMode::Fault: bg = RED; break;
    }
    setBadge(ui->labelMode, FlightStateMachine::modeName(mode), bg, fg);

    QStringList targets;
    for (FlightMode m : m_station->stateMachine()->allowedTargets())
        targets << FlightStateMachine::modeName(m);
    ui->labelAllowed->setText(tr("Разрешённые переходы: %1").arg(targets.join(", ")));

    // в Fault оператору подсказываем единственное допустимое действие
    ui->btnLand->setStyleSheet(mode == FlightMode::Fault
                                   ? QStringLiteral("QPushButton { background:%1; color:white; font-weight:bold; }").arg(RED)
                                   : QString());
}

void MainWindow::onLinkStateChanged(LinkState state)
{
    switch (state) {
    case LinkState::Normal: setBadge(ui->labelLink, tr("Связь в норме"), GREEN); break;
    case LinkState::Degraded: setBadge(ui->labelLink, tr("Канал деградирует"), YELLOW, "#000000"); break;
    case LinkState::Lost: setBadge(ui->labelLink, tr("Связь потеряна"), RED); break;
    case LinkState::Recovering: setBadge(ui->labelLink, tr("Восстановление, проверка данных"), BLUE); break;
    }
}

void MainWindow::onCommandsEnabled(bool enabled)
{
    // блокировка — следствие состояния связи, а не «молчаливое» игнорирование клика
    for (QPushButton *b : {ui->btnArm, ui->btnTakeoff, ui->btnReturn, ui->btnLand, ui->btnStop, ui->btnParams})
        b->setEnabled(enabled);
    ui->groupCommands->setToolTip(enabled ? QString() : tr("Команды заблокированы: нет связи с бортом"));
}

void MainWindow::onRejected(const QString &reason)
{
    ui->labelReject->setStyleSheet(QStringLiteral("QLabel { color:%1; font-weight:bold; }").arg(RED));
    ui->labelReject->setText(tr("✖ %1").arg(reason));
    statusBar()->setStyleSheet(QStringLiteral("QStatusBar { color:%1; font-weight:bold; }").arg(RED));
    statusBar()->showMessage(reason, 10000);
}

void MainWindow::onInfo(const QString &text)
{
    ui->labelReject->setStyleSheet(QStringLiteral("QLabel { color:%1; }").arg(GREEN));
    ui->labelReject->setText(tr("✔ %1").arg(text));
    statusBar()->setStyleSheet(QString());
    statusBar()->showMessage(text, 5000);
}

void MainWindow::onLinkLossAlarm(const QString &text)
{
    // Вариант 1 задания 3: диалог только при первой потере связи за сессию
    if (!m_alarmBox) {
        m_alarmBox = new QMessageBox(QMessageBox::Warning, tr("Потеря связи"), text, QMessageBox::Ok, this);
        m_alarmBox->setModal(false);
    }
    m_alarmBox->setText(text);
    m_alarmBox->show();
}

void MainWindow::onTelemetry(quint8 sysid, const MyProtocol::Telemetry &t)
{
    ui->labelVehicle->setText(QString::number(sysid));
    ui->labelLat->setText(QString::number(t.lat, 'f', 6));
    ui->labelLon->setText(QString::number(t.lon, 'f', 6));
    ui->labelAltBaro->setText(tr("%1 м").arg(t.altBaro, 0, 'f', 1));
    ui->labelAltGnss->setText(tr("%1 м").arg(t.altGnss, 0, 'f', 1));
    ui->labelSpeed->setText(tr("%1 м/с").arg(t.speed, 0, 'f', 1));
}

void MainWindow::onQuality(const LinkQuality &q)
{
    ui->labelAccepted->setText(QString::number(q.accepted));
    ui->labelCrcErrors->setText(QString::number(q.crcErrors));
    ui->labelRejected->setText(QString::number(q.rejected));
    ui->labelInconsistent->setText(QString::number(q.inconsistent));
    ui->labelQuarantined->setText(QString::number(q.quarantined));
    ui->labelLost->setText(QString::number(q.lostBySeq));
    ui->labelV2->setText(QString::number(q.newerVersion));
    ui->progressReject->setValue(qRound(q.rejectPercent()));
    ui->progressReject->setFormat(tr("%1 % отбраковано").arg(q.rejectPercent(), 0, 'f', 2));
}

void MainWindow::updateSilence()
{
    const qint64 ms = m_station->linkMonitor()->silenceMs();
    ui->labelSilence->setText(ms < 0 ? tr("пакетов не было") : tr("%1 с").arg(ms / 1000.0, 0, 'f', 1));
}

void MainWindow::onLogRecord(const LogRecord &record)
{
    const QString who = record.sysid == 0 ? tr("НСУ") : tr("sysid %1").arg(record.sysid);
    auto *item = new QListWidgetItem(QStringLiteral("%1  [%2]  %3: %4")
                                         .arg(record.timestamp.toString("HH:mm:ss.zzz"),
                                              record.severity.toUpper(), who, record.message));
    item->setData(Qt::UserRole, record.severity);
    if (record.severity == "critical") {
        item->setForeground(QColor(RED));
        QFont f = item->font();
        f.setBold(true);
        item->setFont(f);
    } else if (record.severity == "warning") {
        item->setForeground(QColor("#e65100"));
    }
    ui->listLog->addItem(item);
    while (ui->listLog->count() > MAX_LOG_ROWS)
        delete ui->listLog->takeItem(0);
    applyLogFilter();
    ui->listLog->scrollToBottom();
}

void MainWindow::applyLogFilter()
{
    const int mode = ui->comboLogFilter->currentIndex();
    for (int i = 0; i < ui->listLog->count(); ++i) {
        QListWidgetItem *it = ui->listLog->item(i);
        const QString sev = it->data(Qt::UserRole).toString();
        it->setHidden((mode == 1 && sev != "critical") || (mode == 2 && sev == "info"));
    }
}

void MainWindow::exportLog()
{
    const QString def = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                        + QStringLiteral("/safe_gcs_log_%1.csv").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    const QString path = QFileDialog::getSaveFileName(this, tr("Экспорт журнала"), def, tr("CSV (*.csv)"));
    if (path.isEmpty())
        return;
    if (m_station->logger()->saveToFile(path))
        statusBar()->showMessage(tr("Журнал сохранён: %1").arg(path), 6000);
    else
        QMessageBox::warning(this, tr("Экспорт журнала"), tr("Не удалось записать файл:\n%1").arg(path));
}
