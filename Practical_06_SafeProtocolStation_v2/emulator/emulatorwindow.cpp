#include "emulatorwindow.h"
#include "ui_emulatorwindow.h"

#include "uavsimulator.h"

#include <QStyle>
#include <QTime>

namespace {
// v2: цветовой «тон» элемента задаётся динамическим свойством и подхватывается QSS формы
void setTone(QWidget *w, const QString &tone)
{
    w->setProperty("tone", tone);
    w->style()->unpolish(w);
    w->style()->polish(w);
}
}

EmulatorWindow::EmulatorWindow(quint8 sysid, quint16 port, bool autostart, QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::EmulatorWindow)
    , m_sim(new UavSimulator(this))
{
    ui->setupUi(this);
    ui->spinSysid->setValue(sysid);
    ui->spinPort->setValue(port);

    connect(ui->btnStart, &QPushButton::clicked, this, &EmulatorWindow::startSim);
    connect(ui->btnStop, &QPushButton::clicked, this, &EmulatorWindow::stopSim);

    connect(ui->comboAckPolicy, &QComboBox::currentIndexChanged, this, [this](int i) {
        m_sim->setAckPolicy(static_cast<UavSimulator::AckPolicy>(i));
        appendLog(tr("Ответ на команды: %1").arg(ui->comboAckPolicy->currentText()));
    });
    connect(ui->checkV2, &QCheckBox::toggled, this, [this](bool on) {
        m_sim->setProtocolVersion(on ? 2 : 1);
        appendLog(on ? tr("Телеметрия отправляется в версии 2 (+4 байта)") : tr("Телеметрия в версии 1"));
    });

    connect(ui->btnCorruptCoords, &QPushButton::clicked, this, [this] {
        m_sim->injectCorruptCoordinates(ui->spinCorruptCount->value());
    });
    connect(ui->btnAltJump, &QPushButton::clicked, m_sim, &UavSimulator::injectAltitudeJump);
    connect(ui->btnCorruptPacket, &QPushButton::clicked, m_sim, &UavSimulator::corruptNextPacket);
    connect(ui->btnDropPackets, &QPushButton::clicked, this, [this] { m_sim->dropNextPackets(3); });
    connect(ui->btnMismatch, &QPushButton::clicked, this, [this] { m_sim->injectSourceMismatch(5); });
    connect(ui->checkSensorFault, &QCheckBox::toggled, m_sim, &UavSimulator::setSensorFault);

    connect(m_sim, &UavSimulator::logMessage, this, &EmulatorWindow::appendLog);
    connect(m_sim, &UavSimulator::tick, this, &EmulatorWindow::onTick);
    connect(m_sim, &UavSimulator::stateChanged, this, [this](quint8 s) {
        ui->labelState->setText(MyProtocol::vehicleStateName(s));
        setTone(ui->labelState, s == MyProtocol::VS_IDLE ? "grey" : (s == MyProtocol::VS_ARMED ? "amber" : "green"));
    });
    connect(m_sim, &UavSimulator::registrationChanged, this, [this](bool reg, const QString &addr) {
        if (!m_sim->isRunning()) {
            ui->labelRegistration->setText(tr("Остановлен"));
            setTone(ui->labelRegistration, "red");
        } else if (reg) {
            ui->labelRegistration->setText(tr("НСУ зарегистрирована: %1 — телеметрия передаётся").arg(addr));
            setTone(ui->labelRegistration, "green");
        } else {
            ui->labelRegistration->setText(tr("Ожидание CMD_REGISTRATION от НСУ — телеметрия не передаётся"));
            setTone(ui->labelRegistration, "");
        }
    });

    setWindowTitle(tr("Эмулятор БПЛА sysid %1 (MyProtocol)").arg(sysid));
    updateControls();
    if (autostart)
        startSim();
}

EmulatorWindow::~EmulatorWindow()
{
    delete ui;
}

void EmulatorWindow::startSim()
{
    m_sim->setSysid(quint8(ui->spinSysid->value()));
    m_sim->setAckPolicy(static_cast<UavSimulator::AckPolicy>(ui->comboAckPolicy->currentIndex()));
    m_sim->setProtocolVersion(ui->checkV2->isChecked() ? 2 : 1);
    m_sim->start(quint16(ui->spinPort->value()));
    setWindowTitle(tr("Эмулятор БПЛА sysid %1 (MyProtocol)").arg(ui->spinSysid->value()));
    updateControls();
}

void EmulatorWindow::stopSim()
{
    m_sim->stop();
    updateControls();
}

void EmulatorWindow::updateControls()
{
    const bool running = m_sim->isRunning();
    ui->btnStart->setEnabled(!running);
    ui->btnStop->setEnabled(running);
    ui->spinSysid->setEnabled(!running);
    ui->spinPort->setEnabled(!running);
}

void EmulatorWindow::appendLog(const QString &text)
{
    ui->listLog->addItem(QStringLiteral("%1  %2").arg(QTime::currentTime().toString("HH:mm:ss"), text));
    while (ui->listLog->count() > 300)
        delete ui->listLog->takeItem(0);
    ui->listLog->scrollToBottom();
}

void EmulatorWindow::onTick(double alt, double lat, double lon)
{
    ui->labelAlt->setText(tr("%1 м").arg(alt, 0, 'f', 1));
    ui->labelPos->setText(QStringLiteral("%1, %2").arg(lat, 0, 'f', 6).arg(lon, 0, 'f', 6));
    ui->labelSeq->setText(QStringLiteral("%1 / %2").arg(m_sim->sentCount()).arg(m_sim->seq()));
}
