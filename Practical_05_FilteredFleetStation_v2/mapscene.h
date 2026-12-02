#ifndef MAPSCENE_H
#define MAPSCENE_H

#include <QGraphicsScene>
#include <QHash>
#include <QMap>
#include <QPointF>
#include <QVector>

class MapProvider;
class QGraphicsEllipseItem;
class QGraphicsPathItem;
class QGraphicsPixmapItem;
class QGraphicsSimpleTextItem;

// Сцена карты (слой представления): тайлы провайдера внизу, треки и маркеры
// аппаратов сверху. Маркеры привязаны к координатам (lat/lon), поэтому при
// смене zoom пересчитываются, а не «съезжают».
class MapScene : public QGraphicsScene
{
    Q_OBJECT
public:
    explicit MapScene(QObject *parent = nullptr);

    void setProvider(MapProvider *provider);   // любой наследник MapProvider
    MapProvider *provider() const { return m_provider; }

    void setZoom(int zoom);
    int zoom() const { return m_zoom; }
    static constexpr int MIN_ZOOM = 3;
    static constexpr int MAX_ZOOM = 18;

    QPointF toScene(double lat, double lon) const;

    // загрузить тайлы, покрывающие видимую область
    void updateTiles(const QRectF &visibleRect);

public slots:
    void updateVehicle(quint8 sysid, double lat, double lon, const QVector<QPointF> &track);
    void markVehicleLost(quint8 sysid);
    void clearVehicles();

private:
    struct Marker {
        QGraphicsEllipseItem *dot = nullptr;
        QGraphicsSimpleTextItem *label = nullptr;
        QGraphicsPathItem *trackItem = nullptr;
        double lat = 0.0, lon = 0.0;
        QVector<QPointF> track;   // x = lon, y = lat
        bool online = true;
    };

    void clearTiles();
    void placeMarker(Marker &m);
    void rebuildTrack(Marker &m);
    void onTileReady(int zoom, int x, int y);
    static QColor colorFor(quint8 sysid);

    MapProvider *m_provider = nullptr;
    int m_zoom = 15;
    QRectF m_lastVisible;
    QHash<QString, QGraphicsPixmapItem *> m_tiles;   // "z/x/y" -> элемент
    QMap<quint8, Marker> m_markers;                  // sysid -> маркер (не пересоздаётся)
};

#endif // MAPSCENE_H
