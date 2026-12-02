#include "mapscene.h"

#include "mapprovider.h"

#include <QBrush>
#include <QFont>
#include <QGraphicsEllipseItem>
#include <QGraphicsPathItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsSimpleTextItem>
#include <QPainterPath>
#include <QPen>
#include <QPointer>
#include <cmath>

namespace {
constexpr double MARKER_R = 8.0;
constexpr int MAX_TILES = 300;
constexpr qreal Z_TILES = 0, Z_TRACKS = 10, Z_MARKERS = 20;
}

MapScene::MapScene(QObject *parent)
    : QGraphicsScene(parent)
{
    setBackgroundBrush(QColor(0xDD, 0xE1, 0xE6));
    setZoom(m_zoom);
}

QColor MapScene::colorFor(quint8 sysid)
{
    static const QColor palette[] = {
        QColor(0x1F, 0x77, 0xB4), QColor(0xD6, 0x27, 0x28), QColor(0x2C, 0xA0, 0x2C),
        QColor(0x94, 0x67, 0xBD), QColor(0xFF, 0x7F, 0x0E), QColor(0x17, 0xBE, 0xCF)};
    return palette[(sysid - 1 + 6) % 6];
}

QPointF MapScene::toScene(double lat, double lon) const
{
    return MapProvider::latLonToPixel(lat, lon, m_zoom);
}

void MapScene::setProvider(MapProvider *provider)
{
    if (m_provider == provider)
        return;
    if (m_provider)
        m_provider->setTileReadyHandler({});
    m_provider = provider;
    if (m_provider) {
        QPointer<MapScene> self(this);
        m_provider->setTileReadyHandler([self](int z, int x, int y) {
            if (self)
                self->onTileReady(z, x, y);
        });
    }
    clearTiles();
    if (!m_lastVisible.isNull())
        updateTiles(m_lastVisible);
}

void MapScene::setZoom(int zoom)
{
    m_zoom = qBound(MIN_ZOOM, zoom, MAX_ZOOM);
    const double worldSize = double(1 << m_zoom) * MapProvider::TILE_SIZE;
    setSceneRect(0, 0, worldSize, worldSize);
    clearTiles();
    // маркеры и треки пересчитываются из географических координат
    for (auto &m : m_markers) {
        placeMarker(m);
        rebuildTrack(m);
    }
}

void MapScene::clearTiles()
{
    for (QGraphicsPixmapItem *item : std::as_const(m_tiles)) {
        removeItem(item);
        delete item;
    }
    m_tiles.clear();
}

void MapScene::updateTiles(const QRectF &visibleRect)
{
    m_lastVisible = visibleRect;
    if (!m_provider)
        return;

    const int ts = MapProvider::TILE_SIZE;
    const int n = 1 << m_zoom;
    const int x0 = qMax(0, int(std::floor(visibleRect.left() / ts)) - 1);
    const int y0 = qMax(0, int(std::floor(visibleRect.top() / ts)) - 1);
    const int x1 = qMin(n - 1, int(std::floor(visibleRect.right() / ts)) + 1);
    const int y1 = qMin(n - 1, int(std::floor(visibleRect.bottom() / ts)) + 1);

    // убираем далёкие тайлы, чтобы не копить память
    if (m_tiles.size() > MAX_TILES) {
        for (auto it = m_tiles.begin(); it != m_tiles.end();) {
            const QPointF p = it.value()->pos();
            const int tx = int(p.x()) / ts, ty = int(p.y()) / ts;
            if (tx < x0 || tx > x1 || ty < y0 || ty > y1) {
                removeItem(it.value());
                delete it.value();
                it = m_tiles.erase(it);
            } else {
                ++it;
            }
        }
    }

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const QString key = QStringLiteral("%1/%2/%3").arg(m_zoom).arg(x).arg(y);
            if (m_tiles.contains(key))
                continue;
            auto *item = addPixmap(QPixmap::fromImage(m_provider->tile(m_zoom, x, y)));
            item->setPos(x * ts, y * ts);
            item->setZValue(Z_TILES);
            m_tiles.insert(key, item);
        }
    }
}

void MapScene::onTileReady(int zoom, int x, int y)
{
    if (zoom != m_zoom || !m_provider)
        return;
    const QString key = QStringLiteral("%1/%2/%3").arg(zoom).arg(x).arg(y);
    if (QGraphicsPixmapItem *item = m_tiles.value(key))
        item->setPixmap(QPixmap::fromImage(m_provider->tile(zoom, x, y)));
}

void MapScene::placeMarker(Marker &m)
{
    m.dot->setPos(toScene(m.lat, m.lon));   // перемещение через setPos, без пересоздания
}

void MapScene::rebuildTrack(Marker &m)
{
    QPainterPath path;
    bool first = true;
    for (const QPointF &p : std::as_const(m.track)) {
        const QPointF s = toScene(p.y(), p.x());
        if (first) {
            path.moveTo(s);
            first = false;
        } else {
            path.lineTo(s);
        }
    }
    m.trackItem->setPath(path);
}

void MapScene::updateVehicle(quint8 sysid, double lat, double lon, const QVector<QPointF> &track)
{
    auto it = m_markers.find(sysid);
    if (it == m_markers.end()) {
        Marker m;
        const QColor c = colorFor(sysid);

        m.trackItem = addPath(QPainterPath(), QPen(QColor(c.red(), c.green(), c.blue(), 170), 2.5));
        m.trackItem->setZValue(Z_TRACKS);

        m.dot = addEllipse(-MARKER_R, -MARKER_R, 2 * MARKER_R, 2 * MARKER_R, QPen(Qt::white, 2), QBrush(c));
        m.dot->setZValue(Z_MARKERS);
        m.label = new QGraphicsSimpleTextItem(QStringLiteral("UAV %1").arg(sysid), m.dot);
        QFont f = m.label->font();
        f.setBold(true);
        m.label->setFont(f);
        m.label->setBrush(QColor(0x20, 0x24, 0x2A));
        m.label->setPos(MARKER_R + 3, -MARKER_R - 4);
        it = m_markers.insert(sysid, m);
    }

    Marker &m = it.value();
    if (!m.online) {   // аппарат вернулся — снова цветной
        m.online = true;
        m.dot->setBrush(colorFor(sysid));
        const QColor c = colorFor(sysid);
        m.trackItem->setPen(QPen(QColor(c.red(), c.green(), c.blue(), 170), 2.5));
    }
    m.lat = lat;
    m.lon = lon;
    m.track = track;
    placeMarker(m);
    rebuildTrack(m);
}

void MapScene::markVehicleLost(quint8 sysid)
{
    auto it = m_markers.find(sysid);
    if (it == m_markers.end())
        return;
    it->online = false;
    it->dot->setBrush(QColor(0x9A, 0x9A, 0x9A));         // перекрашиваем в серый
    it->trackItem->setPen(QPen(QColor(0x9A, 0x9A, 0x9A, 150), 2.0, Qt::DashLine));
}

void MapScene::clearVehicles()
{
    for (auto &m : m_markers) {
        removeItem(m.trackItem);
        delete m.trackItem;
        removeItem(m.dot);
        delete m.dot;   // label — дочерний элемент
    }
    m_markers.clear();
}
