// Внешний подписчик телеметрии (учебная замена MQTT-клиента).
// Принимает датаграммы "uav/<sysid>/telemetry {json}" и печатает их.
//
//   telemetry_subscriber [--port 14560] [--topic uav/#]
// Фильтр топика поддерживает MQTT-маски '+' (один уровень) и '#' (остаток).

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QTextStream>
#include <QTime>
#include <QUdpSocket>

static bool topicMatches(const QString &filter, const QString &topic)
{
    const QStringList f = filter.split('/');
    const QStringList t = topic.split('/');
    for (int i = 0; i < f.size(); ++i) {
        if (f[i] == "#")
            return true;
        if (i >= t.size())
            return false;
        if (f[i] != "+" && f[i] != t[i])
            return false;
    }
    return f.size() == t.size();
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription("Подписчик телеметрии НСУ (UDP, топики uav/<sysid>/telemetry)");
    parser.addHelpOption();
    QCommandLineOption portOpt({"p", "port"}, "UDP-порт приёма.", "port", "14560");
    QCommandLineOption topicOpt({"t", "topic"}, "Фильтр топика (MQTT-маска).", "filter", "uav/#");
    parser.addOptions({portOpt, topicOpt});
    parser.process(app);

    const quint16 port = static_cast<quint16>(parser.value(portOpt).toUInt());
    const QString filter = parser.value(topicOpt);

    QTextStream out(stdout);
    QUdpSocket socket;
    if (!socket.bind(QHostAddress::AnyIPv4, port)) {
        out << "Не удалось открыть порт " << port << ": " << socket.errorString() << Qt::endl;
        return 1;
    }
    out << "Подписка на '" << filter << "', порт " << port << ". Ctrl+C — выход." << Qt::endl;

    QHash<QString, quint64> counters;
    QObject::connect(&socket, &QUdpSocket::readyRead, [&]() {
        while (socket.hasPendingDatagrams()) {
            const QByteArray data = socket.receiveDatagram().data();
            const int sp = data.indexOf(' ');
            if (sp <= 0)
                continue;
            const QString topic = QString::fromUtf8(data.left(sp));
            if (!topicMatches(filter, topic))
                continue;
            const QJsonObject obj = QJsonDocument::fromJson(data.mid(sp + 1)).object();
            const quint64 n = ++counters[topic];
            // печатаем каждое 10-е сообщение каждого топика, чтобы консоль не «летела»
            if (n % 10 == 1) {
                out << QTime::currentTime().toString("HH:mm:ss") << "  " << topic
                    << "  lat=" << QString::number(obj.value("lat").toDouble(), 'f', 6)
                    << " lon=" << QString::number(obj.value("lon").toDouble(), 'f', 6)
                    << " alt=" << QString::number(obj.value("alt").toDouble(), 'f', 1)
                    << "   (получено " << n << ")" << Qt::endl;
            }
        }
    });
    return app.exec();
}
