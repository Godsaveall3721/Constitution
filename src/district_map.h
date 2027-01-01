#pragma once

#include "map_geometry.h"

#include <QColor>
#include <QMap>
#include <QPainterPath>
#include <QVector>
#include <QWidget>

#include <functional>

struct DistrictMapPoint {
    enum class Kind { Member, FederalDistrict, Territory, Region, Province, City, Reference };

    QString id;
    QString name;
    QPointF position;
    Kind kind;
    QString parent;
};

struct DistrictBoundary {
    QVector<MapPoint> points;
    QVector<MapRing> rings;
    QPainterPath outline;
    QColor fill;
};

class DistrictMap : public QWidget {
public:
    enum class Layer { Federal, Regions, Local, Reference };
    using Select = std::function<void(const QString&)>;

    DistrictMap(const QPainterPath& land, QMap<QString, DistrictBoundary> boundaries,
                QVector<DistrictMapPoint> points, Select select);
    static Layer layerFor(DistrictMapPoint::Kind kind);
    void setLayer(Layer layer);
    void setSelected(const QString& id);
    void resetView();
    void fitSelected();
    void zoomIn();
    void zoomOut();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Marker {
        QPointF pixel;
        QVector<const DistrictMapPoint*> districts;
    };

    QRectF viewBounds() const;
    MapTransform mapTransform() const;
    bool onLayer(const DistrictMapPoint& point) const;
    QVector<Marker> visibleMarkers() const;
    Marker markerAt(const QPointF& pixel) const;
    const DistrictMapPoint* boundaryAt(const QPointF& pixel) const;
    void fitBounds(const QRectF& bounds);
    void zoomAt(double factor, const QPointF& pixel);
    void moveCenter(const QPointF& point);

    QPainterPath land_;
    QMap<QString, DistrictBoundary> boundaries_;
    QVector<DistrictMapPoint> points_;
    Select select_;
    Layer layer_ = Layer::Federal;
    QString selected_;
    QString hovered_;
    QString referenceParent_;
    QPointF center_;
    double zoom_ = 1.0;
    QPoint press_;
    QPoint previous_;
    bool dragging_ = false;
};

QPainterPath readDistrictBasemap();
QMap<QString, DistrictBoundary> readDistrictBoundaries();
