#include "mainwindow.h"
#include "./ui_mainwindow.h"

#include <QDateTime>
#include <QFileDialog>
#include <QHeaderView>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStyle>

namespace {
constexpr int MAX_LOG_ROWS = 400;
enum LogColumn { ColTime, ColLevel, ColSource, ColMessage };
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_station(new GroundStation(this))
{
    ui->setupUi(this);

    m_modeChips = {{FlightMode::Idle, ui->chipModeIdle},       {FlightMode::Armed, ui->chipModeArmed},
                   {FlightMode::Takeoff, ui->chipModeTakeoff}, {FlightMode::Cruise, ui->chipModeCruise},
                   {FlightMode::Return, ui->chipModeReturn},   {FlightMode::Land, ui->chipModeLand},
                   {FlightMode::Fault, ui->chipModeFault}};
    m_linkChips = {{LinkState::Normal, ui->chipLinkNormal}, {LinkState::Degraded, ui->chipLinkDegraded},
                   {LinkState::Lost, ui->chipLinkLost},     {LinkState::Recovering, ui->chipLinkRecovering}};

    QHeaderView *hh = ui->tableLog->horizontalHeader();
    hh->setSectionResizeMode(ColTime, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColLevel, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColSource, QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(ColMessage, QHeaderView::Stretch);
    ui->tableLog->verticalHeader()->setDefaultSectionSize(26);

    FlightStateMachine *fsm = m_station->stateMachine();
    TelemetryModel *model = m_station->model();

    // ---------- режим: цвет ленты меняется по сигналу modeChanged ----------
    connect(fsm, &FlightStateMachine::modeChanged, this, &MainWindow::onModeChanged);
    connect(m_station, &GroundStation::operatorRejected, this, &MainWindow::onRejected);
    connect(m_station, &GroundStation::operatorInfo, this, &MainWindow::onInfo);

    // ---------- связь ----------
    connect(m_station->linkMonitor(), &LinkMonitor::linkStateChanged, this, &MainWindow::onLinkStateChanged);
    connect(m_station, &GroundStation::commandsEnabledChanged, this, &MainWindow::onCommandsEnabled);
    connect(m_station, &GroundStation::firstLinkLossAlarm, this, &MainWindow::onLinkLossAlarm);
    connect(m_station, &GroundStation::registrationChanged, this, [this](bool reg) {
        setChip(ui->chipRegistration, reg ? tr("подтверждена") : tr("нет"), reg ? "green" : "dim");
    });
    connect(m_station, &GroundStation::pendingCommandsChanged, ui->labelPending, &QLabel::setText);
    connect(ui->btnResetAlarm, &QPushButton::clicked, m_station, &GroundStation::resetLinkAlarm);

    // ---------- телеметрия и качество ----------
    connect(model, &TelemetryModel::telemetryUpdated, this, &MainWindow::onTelemetry);
    connect(model, &TelemetryModel::qualityChanged, this, &MainWindow::onQuality);
    connect(model, &TelemetryModel::freshnessChanged, this, [this](quint8, bool fresh) {
        setChip(ui->chipFresh, fresh ? tr("актуальны") : tr("устарели > 2 с"), fresh ? "green" : "red");
    });
    connect(model, &TelemetryModel::quarantineStarted, this, [this](quint8, int seconds, const QString &) {
        setChip(ui->chipTrust, tr("карантин %1 с").arg(seconds), "red");
    });
    connect(model, &TelemetryModel::quarantineEnded, this, [this](quint8) {
        setChip(ui->chipTrust, tr("доверенный"), "green");
    });
    connect(model, &TelemetryModel::consistencyChanged, this, [this](quint8, bool ok, const QString &) {
        setChip(ui->chipConsistency, ok ? tr("баро = GNSS") : tr("баро ≠ GNSS"), ok ? "green" : "amber");
    });
    connect(model, &TelemetryModel::vehicleStateChanged, this, [this](quint8, quint8 state) {
        ui->valVehicleState->setText(MyProtocol::vehicleStateName(state));
    });

    // ---------- журнал ----------
    connect(m_station->logger(), &FlightLogger::recordAdded, this, &MainWindow::onLogRecord);
    connect(ui->comboLogFilter, &QComboBox::currentIndexChanged, this, &MainWindow::applyLogFilter);
    connect(ui->btnExportCsv, &QPushButton::clicked, this, &MainWindow::exportLog);
    for (const LogRecord &r : m_station->logger()->allRecords())
        onLogRecord(r);

    // ---------- команды оператора: только GroundStation::request ----------
    connect(ui->btnArm, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Arm); });
    connect(ui->btnTakeoff, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Takeoff); });
    connect(ui->btnReturn, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Return); });
    connect(ui->btnLand, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Land); });
    connect(ui->btnStop, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::Stop); });
    connect(ui->btnParams, &QPushButton::clicked, this, [this] { trigger(GroundStation::Action::RequestParams); });

    m_uiTimer.setInterval(100);
    connect(&m_uiTimer, &QTimer::timeout, this, &MainWindow::updateSilence);
    m_uiTimer.start();

    onModeChanged(fsm->mode());
    onLinkStateChanged(m_station->linkMonitor()->state());
    onCommandsEnabled(m_station->commandsEnabled());

    m_station->start(14550, QHostAddress::LocalHost, 14600);
}

MainWindow::~MainWindow()
{
    delete ui;
}

// ---------------- оформление ----------------

void MainWindow::setTone(QWidget *w, const QString &tone)
{
    if (w->property("tone").toString() == tone)
        return;
    w->setProperty("tone", tone);
    w->style()->unpolish(w);   // перечитать QSS по новому значению свойства
    w->style()->polish(w);
}

void MainWindow::setChip(QLabel *chip, const QString &text, const QString &tone)
{
    chip->setText(text);
    setTone(chip, tone);
}

void MainWindow::setBanner(const QString &text, const QString &tone)
{
    ui->labelBanner->setText(text);
    setTone(ui->labelBanner, tone);
}

// ---------------- реакции на модель ----------------

void MainWindow::onModeChanged(FlightMode mode)
{
    const QList<FlightMode> allowed = m_station->stateMachine()->allowedTargets();
    for (auto it = m_modeChips.cbegin(); it != m_modeChips.cend(); ++it) {
        QString tone = "dim";
        if (it.key() == mode) {
            switch (mode) {
            case FlightMode::Idle: tone = "grey"; break;
            case FlightMode::Armed: tone = "amber"; break;
            case FlightMode::Fault: tone = "red"; break;
            default: tone = "green"; break;   // полётные режимы
            }
        } else if (allowed.contains(it.key())) {
            tone = "outline";
        }
        setTone(it.value(), tone);
    }
    // в Fault единственное разрешённое действие — посадка
    ui->btnLand->setProperty("kind", mode == FlightMode::Fault ? "danger" : "cmd");
    ui->btnLand->style()->unpolish(ui->btnLand);
    ui->btnLand->style()->polish(ui->btnLand);
}

void MainWindow::onLinkStateChanged(LinkState state)
{
    static const QHash<LinkState, QString> tones = {{LinkState::Normal, "green"}, {LinkState::Degraded, "amber"},
                                                    {LinkState::Lost, "red"}, {LinkState::Recovering, "blue"}};
    for (auto it = m_linkChips.cbegin(); it != m_linkChips.cend(); ++it)
        setTone(it.value(), it.key() == state ? tones.value(state) : QStringLiteral("dim"));

    QString text;
    switch (state) {
    case LinkState::Normal: text = tr("СВЯЗЬ В НОРМЕ"); break;
    case LinkState::Degraded: text = tr("КАНАЛ ДЕГРАДИРУЕТ"); break;
    case LinkState::Lost: text = tr("СВЯЗЬ ПОТЕРЯНА"); break;
    case LinkState::Recovering: text = tr("ВОССТАНОВЛЕНИЕ, ПРОВЕРКА ДАННЫХ"); break;
    }
    setChip(ui->chipLink, text, tones.value(state));
}

void MainWindow::onCommandsEnabled(bool enabled)
{
    for (QPushButton *b : {ui->btnArm, ui->btnTakeoff, ui->btnReturn, ui->btnLand, ui->btnStop, ui->btnParams}) {
        b->setEnabled(enabled);
        b->setToolTip(enabled ? QString() : tr("Заблокировано: нет связи с бортом"));
    }
    if (!enabled)
        setBanner(tr("Команды заблокированы: нет связи с бортом"), "red");
}

void MainWindow::onRejected(const QString &reason)
{
    setBanner(tr("✖  %1").arg(reason), "red");
    statusBar()->showMessage(reason, 10000);
}

void MainWindow::onInfo(const QString &text)
{
    setBanner(tr("✔  %1").arg(text), "green");
    statusBar()->showMessage(text, 5000);
}

void MainWindow::onLinkLossAlarm(const QString &text)
{
    if (!m_alarmBox) {
        m_alarmBox = new QMessageBox(QMessageBox::Warning, tr("Потеря связи"), text, QMessageBox::Ok, this);
        m_alarmBox->setModal(false);
    }
    m_alarmBox->setText(text);
    m_alarmBox->show();
}

void MainWindow::onTelemetry(quint8 sysid, const MyProtocol::Telemetry &t)
{
    setChip(ui->chipVehicle, tr("sysid %1").arg(sysid), "blue");
    ui->valAlt->setText(QString::number(t.altBaro, 'f', 1));
    ui->valAltGnss->setText(QString::number(t.altGnss, 'f', 1));
    ui->valSpeed->setText(QString::number(t.speed, 'f', 1));
    ui->valLat->setText(QString::number(t.lat, 'f', 6));
    ui->valLon->setText(QString::number(t.lon, 'f', 6));
}

void MainWindow::onQuality(const LinkQuality &q)
{
    ui->valAccepted->setText(QString::number(q.accepted));
    ui->valCrcErrors->setText(QString::number(q.crcErrors));
    ui->valRejected->setText(QString::number(q.rejected));
    ui->valInconsistent->setText(QString::number(q.inconsistent));
    ui->valQuarantined->setText(QString::number(q.quarantined));
    ui->valLost->setText(QString::number(q.lostBySeq));
    ui->valV2->setText(QString::number(q.newerVersion));
    ui->valRejectPct->setText(QStringLiteral("%1 %").arg(q.rejectPercent(), 0, 'f', 1));

    setTone(ui->valCrcErrors, q.crcErrors ? "red" : "");
    setTone(ui->valRejected, q.rejected ? "red" : "");
    setTone(ui->valInconsistent, q.inconsistent ? "amber" : "");
    setTone(ui->valQuarantined, q.quarantined ? "red" : "");
    setTone(ui->valLost, q.lostBySeq ? "amber" : "");
    setTone(ui->valRejectPct, q.rejectPercent() > 5.0 ? "red" : (q.rejectPercent() > 0.0 ? "amber" : "green"));

    ui->progressReject->setValue(qRound(q.rejectPercent()));
    ui->progressReject->setFormat(tr("%1 % отбраковано").arg(q.rejectPercent(), 0, 'f', 2));
}

void MainWindow::updateSilence()
{
    const qint64 ms = m_station->linkMonitor()->silenceMs();
    if (ms < 0) {
        ui->progressSilence->setValue(0);
        ui->progressSilence->setFormat(tr("пакетов ещё не было"));
        return;
    }
    ui->progressSilence->setValue(int(qMin<qint64>(ms, 3000)));
    ui->progressSilence->setFormat(tr("тишина %1 с").arg(ms / 1000.0, 0, 'f', 1));
    const QString role = ms > 1000 ? "danger" : "";
    if (ui->progressSilence->property("role").toString() != role) {
        ui->progressSilence->setProperty("role", role);
        ui->progressSilence->style()->unpolish(ui->progressSilence);
        ui->progressSilence->style()->polish(ui->progressSilence);
    }
}

// ---------------- журнал ----------------

void MainWindow::onLogRecord(const LogRecord &record)
{
    const int row = ui->tableLog->rowCount();
    ui->tableLog->insertRow(row);

    auto *time = new QTableWidgetItem(record.timestamp.toString("HH:mm:ss"));
    auto *level = new QTableWidgetItem(record.severity.toUpper());
    auto *source = new QTableWidgetItem(record.sysid == 0 ? tr("НСУ") : QString::number(record.sysid));
    auto *msg = new QTableWidgetItem(record.message);
    msg->setToolTip(record.message);

    QColor color("#5ccfe6");
    if (record.severity == "critical") color = QColor("#f87171");
    else if (record.severity == "warning") color = QColor("#fbbf24");
    level->setForeground(color);
    QFont f = level->font();
    f.setBold(true);
    level->setFont(f);
    if (record.severity == "critical")
        msg->setForeground(QColor("#fca5a5"));
    time->setForeground(QColor("#7f8ea1"));
    source->setForeground(QColor("#9fb0c3"));
    level->setData(Qt::UserRole, record.severity);

    ui->tableLog->setItem(row, ColTime, time);
    ui->tableLog->setItem(row, ColLevel, level);
    ui->tableLog->setItem(row, ColSource, source);
    ui->tableLog->setItem(row, ColMessage, msg);

    while (ui->tableLog->rowCount() > MAX_LOG_ROWS)
        ui->tableLog->removeRow(0);
    applyLogFilter();
    ui->tableLog->scrollToBottom();
}

void MainWindow::applyLogFilter()
{
    const int mode = ui->comboLogFilter->currentIndex();
    for (int r = 0; r < ui->tableLog->rowCount(); ++r) {
        const QString sev = ui->tableLog->item(r, ColLevel)->data(Qt::UserRole).toString();
        ui->tableLog->setRowHidden(r, (mode == 1 && sev != "critical") || (mode == 2 && sev == "info"));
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
        onInfo(tr("Журнал сохранён: %1").arg(path));
    else
        QMessageBox::warning(this, tr("Экспорт журнала"), tr("Не удалось записать файл:\n%1").arg(path));
}

// ---------------- действия оператора ----------------

void MainWindow::trigger(GroundStation::Action action)
{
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
