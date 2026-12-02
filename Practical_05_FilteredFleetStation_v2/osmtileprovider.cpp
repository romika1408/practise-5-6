#include "mapprovider.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QtMath>
#include <cmath>

// ---------------- MapProvider: пересчёт координат ----------------

QPoint MapProvider::latLonToTile(double lat, double lon, int zoom)
{
    const int n = 1 << zoom;
    const int x = static_cast<int>((lon + 180.0) / 360.0 * n);
    const double latRad = qDegreesToRadians(lat);
    const int y = static_cast<int>((1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / M_PI) / 2.0 * n);
    return {qBound(0, x, n - 1), qBound(0, y, n - 1)};
}

QPointF MapProvider::latLonToPixel(double lat, double lon, int zoom)
{
    const double n = double(1 << zoom) * TILE_SIZE;
    const double latRad = qDegreesToRadians(qBound(-85.05, lat, 85.05));
    const double x = (lon + 180.0) / 360.0 * n;
    const double y = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / M_PI) / 2.0 * n;
    return {x, y};
}

QPointF MapProvider::pixelToLatLon(const QPointF &pixel, int zoom)
{
    const double n = double(1 << zoom) * TILE_SIZE;
    const double lon = pixel.x() / n * 360.0 - 180.0;
    const double latRad = std::atan(std::sinh(M_PI * (1.0 - 2.0 * pixel.y() / n)));
    return {lon, qRadiansToDegrees(latRad)};
}

// ---------------- OfflineTileProvider ----------------

QImage OfflineTileProvider::tile(int zoom, int x, int y) const
{
    QImage grid(TILE_SIZE, TILE_SIZE, QImage::Format_RGB32);
    grid.fill(QColor(0x16, 0x20, 0x2B));   // v2: тёмная сетка под тему интерфейса
    QPainter p(&grid);
    // мелкая сетка
    p.setPen(QColor(0x1F, 0x2C, 0x3A));
    for (int i = 32; i < TILE_SIZE; i += 32) {
        p.drawLine(i, 0, i, TILE_SIZE);
        p.drawLine(0, i, TILE_SIZE, i);
    }
    // граница тайла — учебная сетка-заглушка
    p.setPen(QColor(0x2C, 0x3E, 0x52));
    p.drawRect(0, 0, TILE_SIZE - 1, TILE_SIZE - 1);
    p.setPen(QColor(0x4A, 0x5D, 0x73));
    p.drawText(QRect(6, 4, TILE_SIZE - 12, 20), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("z%1  x%2  y%3").arg(zoom).arg(x).arg(y));
    return grid;
}

// ---------------- NetworkTileProvider ----------------

NetworkTileProvider::NetworkTileProvider(QString urlTemplate)
    : m_urlTemplate(std::move(urlTemplate))
    , m_nam(new QNetworkAccessManager)
{
}

NetworkTileProvider::~NetworkTileProvider()
{
    delete m_nam;
}

QImage NetworkTileProvider::placeholder(int zoom, int x, int y, const QString &text) const
{
    Q_UNUSED(zoom); Q_UNUSED(x); Q_UNUSED(y);
    QImage img(TILE_SIZE, TILE_SIZE, QImage::Format_RGB32);
    img.fill(QColor(0xF2, 0xEF, 0xE9));
    QPainter p(&img);
    p.setPen(QColor(0xC8, 0xC4, 0xBC));
    p.drawRect(0, 0, TILE_SIZE - 1, TILE_SIZE - 1);
    p.setPen(QColor(0x90, 0x8A, 0x80));
    p.drawText(img.rect(), Qt::AlignCenter, text);
    return img;
}

QImage NetworkTileProvider::tile(int zoom, int x, int y) const
{
    // 1) сначала кэш — повторный запрос того же тайла не идёт в сеть
    const auto zIt = m_cache.constFind(zoom);
    if (zIt != m_cache.constEnd()) {
        const auto tIt = zIt->constFind(qMakePair(x, y));
        if (tIt != zIt->constEnd()) {
            ++m_cacheHits;
            return tIt.value();
        }
    }

    const QString key = QStringLiteral("%1/%2/%3").arg(zoom).arg(x).arg(y);
    if (m_failed.contains(key))
        return placeholder(zoom, x, y, QStringLiteral("нет сети"));
    if (m_pending.contains(key))
        return placeholder(zoom, x, y, QStringLiteral("загрузка…"));

    // 2) сетевой запрос
    m_pending.insert(key);
    ++m_networkRequests;
    QNetworkRequest req(QUrl(m_urlTemplate.arg(zoom).arg(x).arg(y)));
    // политика OSM требует осмысленный User-Agent
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("Practical05-FilteredFleetStation/1.0 (educational Qt app)"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_nam->get(req);

    QObject::connect(reply, &QNetworkReply::finished, reply, [this, reply, key, zoom, x, y]() {
        reply->deleteLater();
        m_pending.remove(key);
        QImage img;
        if (reply->error() == QNetworkReply::NoError)
            img.loadFromData(reply->readAll());
        if (img.isNull()) {
            m_failed.insert(key);
        } else {
            m_cache[zoom].insert(qMakePair(x, y), img.convertToFormat(QImage::Format_RGB32));
        }
        notifyTileReady(zoom, x, y);
    });

    return placeholder(zoom, x, y, QStringLiteral("загрузка…"));
}

QString NetworkTileProvider::statusText() const
{
    int cached = 0;
    for (const auto &z : m_cache)
        cached += z.size();
    return QStringLiteral("%1: в кэше %2, запросов к сети %3, из кэша %4%5")
        .arg(name()).arg(cached).arg(m_networkRequests).arg(m_cacheHits)
        .arg(m_failed.isEmpty() ? QString() : QStringLiteral(", ошибок %1").arg(m_failed.size()));
}
