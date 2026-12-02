// Эмулятор БПЛА для практики 6.
//   uav_emulator [--sysid 1] [--port 14600] [--autostart]

#include "emulatorwindow.h"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption sysidOpt({"s", "sysid"}, "System ID борта.", "sysid", "1");
    QCommandLineOption portOpt({"p", "port"}, "UDP-порт борта (сюда НСУ шлёт регистрацию и команды).", "port", "14600");
    QCommandLineOption autoOpt({"a", "autostart"}, "Запустить передачу сразу.");
    parser.addOptions({sysidOpt, portOpt, autoOpt});
    parser.process(app);

    EmulatorWindow w(quint8(qBound(1, parser.value(sysidOpt).toInt(), 250)),
                     quint16(parser.value(portOpt).toUInt()), parser.isSet(autoOpt));
    w.show();
    return app.exec();
}
