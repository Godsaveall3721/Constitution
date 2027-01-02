#pragma once

#include "map_geometry.h"

#include <QImage>
#include <QPointF>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>
#include <optional>

class QPainter;
class QWidget;
struct MapTileScene;

class MapGlobe {
public:
    explicit MapGlobe(QWidget& widget);
    ~MapGlobe();

    void setScene(std::shared_ptr<const MapTileScene> scene);
    void reset();
    void centerOn(MapPoint reference);
    void fit(const QRectF& bounds);
    void rotate(QPointF delta);
    void zoomAt(double factor, QPointF pixel);
    std::optional<QPointF> project(MapPoint reference) const;
    std::optional<MapPoint> unproject(QPointF pixel) const;
    double radius() const;
    void paint(QPainter& painter);

private:
    QPointF midpoint() const;
    void requestTexture();
    QImage renderFrame(QSize size) const;

    QWidget& widget_;
    QThreadPool worker_;
    std::shared_ptr<const MapTileScene> scene_;
    std::shared_ptr<std::atomic_bool> obsolete_;
    QVector<QImage> textures_;
    QImage frame_;
    QPointF center_;
    double zoom_ = 1.0;
    QPointF paintedCenter_;
    double paintedRadius_ = 0;
};
