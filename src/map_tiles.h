#pragma once

#include "map_atlas.h"

#include <QImage>
#include <QMap>
#include <QPainterPath>
#include <QSet>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>
#include <optional>

class QPainter;
class QWidget;

inline constexpr QRgb atlasSea = 0xffe1edf4u;

struct MapTileScene {
    QVector<MapAtlasFeature> features;
    QVector<QPainterPath> paths;
    QVector<std::optional<QPainterPath>> exteriors;

    void add(const QPainterPath& path, MapAtlasRole role, MapAtlasFocus focus,
             QRgb tint = 0, bool reference = false, const std::optional<QPainterPath>& exterior = {});
};

void paintAtlasPath(QPainter& painter, const QPainterPath& path, MapAtlasStyle style,
                    const std::optional<QPainterPath>& exterior = {});

// The widget composites images. Pool workers rasterize independent images from the same scene.
void paintAtlasScene(QPainter& painter, const MapTileScene& scene, MapBounds viewport,
                     const std::atomic_bool& obsolete, double strokeScale = 1.0, bool landOnly = false);

class MapTileCache {
public:
    explicit MapTileCache(QWidget& widget);
    ~MapTileCache();

    void setScene(std::shared_ptr<const MapTileScene> scene, bool replaceLayer);
    bool waitingForTiles() const;
    void paint(QPainter& painter, const QRect& rect, MapTransform view, qreal pixelRatio);

private:
    using Tile = QPair<int, int>;

    struct Grid {
        double scale = 0;
        qreal pixelRatio = 1;
        QMap<Tile, QImage> images;
        bool complete = false;
    };

    void advanceGrid(double scale, qreal pixelRatio);
    void request(Tile tile);
    static void drawGrid(QPainter& painter, const QRect& rect, MapTransform view, const Grid& grid);
    static QImage rasterize(const MapTileScene& scene, Tile tile, double scale, qreal pixelRatio,
                            const std::atomic_bool& obsolete);

    QWidget& widget_;
    QThreadPool workers_;
    std::shared_ptr<const MapTileScene> scene_;
    std::shared_ptr<std::atomic_bool> obsolete_;
    Grid current_;
    Grid preview_;
    QSet<Tile> pending_;
};
