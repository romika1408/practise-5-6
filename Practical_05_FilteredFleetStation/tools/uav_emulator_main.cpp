// Консольный эмулятор БПЛА: можно запустить несколько экземпляров
// с разными sysid — у каждого будет свой порт-отправитель.
//
//   uav_emulator --sysid 2 [--host 127.0.0.1] [--port 14550] [--noise 1.0] [--loss 0]
//   uav_emulator 2          (короткая форма: только sysid)

#include "../uavsimulator.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QHostAddress>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("uav_emulator");

    QCommandLineParser parser;
    parser.setApplicationDescription("Эмулятор БПЛА (MAVLink v1 по UDP) для практики 5");
    parser.addHelpOption();
    QCommandLineOption sysidOpt({"s", "sysid"}, "System ID аппарата (1..250).", "sysid", "1");
    QCommandLineOption hostOpt({"H", "host"}, "Адрес НСУ.", "host", "127.0.0.1");
    QCommandLineOption portOpt({"p", "port"}, "UDP-порт НСУ.", "port", "14550");
    QCommandLineOption noiseOpt({"n", "noise"}, "Амплитуда шума высоты, м.", "meters", "1.0");
    QCommandLineOption lossOpt({"l", "loss"}, "Имитация потерь пакетов, %.", "percent", "0");
    parser.addOptions({sysidOpt, hostOpt, portOpt, noiseOpt, lossOpt});
    parser.addPositionalArgument("sysid", "Короткая форма задания sysid.", "[sysid]");
    parser.process(app);

    int sysid = parser.value(sysidOpt).toInt();
    if (!parser.isSet(sysidOpt) && !parser.positionalArguments().isEmpty())
        sysid = parser.positionalArguments().first().toInt();
    sysid = qBound(1, sysid, 250);

    QTextStream out(stdout);
    UavSimulator sim(static_cast<quint8>(sysid));
    sim.setNoiseAmplitude(parser.value(noiseOpt).toDouble());
    sim.setPacketLossPercent(parser.value(lossOpt).toInt());

    QObject::connect(&sim, &UavSimulator::commandHandled, [&out](quint8 id, quint16 cmd, quint8 res) {
        out << "sysid " << int(id) << ": команда " << cmd << " -> результат " << int(res) << Qt::endl;
    });

    const QHostAddress host(parser.value(hostOpt));
    const quint16 port = static_cast<quint16>(parser.value(portOpt).toUInt());
    if (!sim.start(host, port)) {
        out << "Не удалось открыть UDP-сокет" << Qt::endl;
        return 1;
    }
    out << "Эмулятор sysid " << sysid << " -> " << host.toString() << ":" << port
        << ", порт-отправитель " << sim.localPort() << ". Ctrl+C — остановка." << Qt::endl;
    return app.exec();
}
