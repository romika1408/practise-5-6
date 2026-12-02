#ifndef MAPPROVIDER_H
#define MAPPROVIDER_H

#include <QImage>
#include <QMap>
#include <QPair>
#include <QPoint>
#include <QPointF>
#include <QSet>
#include <QString>
#include <functional>

class QNetworkAccessManager;

// Абстрактный картографический провайдер. Окно и модель работают только
// через указатель на MapProvider — замена провайдера без if по типу.
class MapProvider
{
public:
    static constexpr int TILE_SIZE = 256;
    using TileReadyHandler = std::function<void(int zoom, int x, int y)>;

    virtual ~MapProvider() = default;
    virtual QImage tile(int zoom, int x, int y) const = 0;
    virtual QString name() const = 0;
    virtual QString statusText() const { return name(); }

    // асинхронный провайдер сообщает о догрузке тайла через этот обработчик
    void setTileReadyHandler(TileReadyHandler handler) { m_onTileReady = std::move(handler); }

    // Вариант 1 задания 4: пересчёт широты/долготы в номер тайла (Web Mercator)
    static QPoint latLonToTile(double lat, double lon, int zoom);
    // Пиксельные координаты «мира» на данном zoom (для сцены)
    static QPointF latLonToPixel(double lat, double lon, int zoom);
    static QPointF pixelToLatLon(const QPointF &pixel, int zoom);   // (x = lon, y = lat)

protected:
    void notifyTileReady(int zoom, int x, int y) const
    {
        if (m_onTileReady)
            m_onTileReady(zoom, x, y);
    }

private:
    TileReadyHandler m_onTileReady;
};

// Офлайн-заглушка: учебная сетка без сети.
class OfflineTileProvider : public MapProvider
{
public:
    QImage tile(int zoom, int x, int y) const override;
    QString name() const override { return QStringLiteral("Offline grid"); }
};

// Сетевой провайдер OpenStreetMap с кэшем: повторный запрос того же тайла
// в сеть не уходит.
class NetworkTileProvider : public MapProvider
{
public:
    explicit NetworkTileProvider(QString urlTemplate = QStringLiteral("https://tile.openstreetmap.org/%1/%2/%3.png"));
    ~NetworkTileProvider() override;

    QImage tile(int zoom, int x, int y) const override;
    QString name() const override { return QStringLiteral("OpenStreetMap"); }
    QString statusText() const override;

private:
    QImage placeholder(int zoom, int x, int y, const QString &text) const;

    QString m_urlTemplate;
    QNetworkAccessManager *m_nam;
    // кэш: zoom -> (x, y) -> тайл
    mutable QMap<int, QMap<QPair<int, int>, QImage>> m_cache;
    mutable QSet<QString> m_pending;
    mutable QSet<QString> m_failed;
    mutable int m_networkRequests = 0;
    mutable int m_cacheHits = 0;
};

#endif // MAPPROVIDER_H
