#ifndef EMULATORWINDOW_H
#define EMULATORWINDOW_H

#include <QMainWindow>

QT_BEGIN_NAMESPACE
namespace Ui { class EmulatorWindow; }
QT_END_NAMESPACE

class UavSimulator;

// Панель эмулятора: запуск/остановка борта и кнопки имитации отказов.
class EmulatorWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit EmulatorWindow(quint8 sysid, quint16 port, bool autostart, QWidget *parent = nullptr);
    ~EmulatorWindow() override;

private slots:
    void startSim();
    void stopSim();
    void appendLog(const QString &text);
    void onTick(double alt, double lat, double lon);

private:
    void updateControls();

    Ui::EmulatorWindow *ui;
    UavSimulator *m_sim;
};

#endif // EMULATORWINDOW_H
