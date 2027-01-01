#pragma once

#include "map_geometry.h"

#include <QColor>
#include <QMap>
#include <QPainterPath>
#include <QVector>
#include <QWidget>

#include <functional>
#include <memory>

class MapTileCache;

struct DistrictMapArea {
    enum class Kind { FederalGroup, Member, FederalDistrict, Territory, Region, Province, City, Reference };

    QString id;
    QString name;
    QPointF center;
    Kind kind;
    QString parent;
};

struct DistrictBoundary {
    QVector<MapPoint> points;
    QVector<MapRing> rings;
    QPainterPath outline;
    QColor fill;
    QString reference;
};

struct DistrictBasemapPart {
    QVector<QPainterPath> land;
    QPainterPath subdivisions;
    QPainterPath borders;
};

using DistrictBasemap = QMap<QString, DistrictBasemapPart>;

struct DistrictHierarchyEntry {
    QString parent;
    QString kind;
};

class DistrictMap : public QWidget {
public:
    enum class Layer { Federal, Regions, Local, Reference };
    using Select = std::function<void(const QString&)>;

    DistrictMap(DistrictBasemap basemap, QMap<QString, DistrictBoundary> boundaries,
                QVector<DistrictMapArea> areas, Select select);
    ~DistrictMap() override;
    static Layer layerFor(DistrictMapArea::Kind kind);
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
    void rebuildTileScene();
    QRectF viewBounds() const;
    MapTransform mapTransform() const;
    bool onLayer(const DistrictMapArea& area) const;
    const DistrictMapArea* boundaryAt(const QPointF& pixel) const;
    void fitBounds(const QRectF& bounds);
    void zoomAt(double factor, const QPointF& pixel);
    void moveCenter(const QPointF& point);

    DistrictBasemap basemap_;
    QMap<QString, DistrictBoundary> boundaries_;
    QVector<DistrictMapArea> areas_;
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
    bool tileSceneDirty_ = true;
    const DistrictMapArea* active_ = nullptr;
    std::unique_ptr<MapTileCache> tiles_;
};

bool readDistrictAtlas(DistrictBasemap& basemap, QMap<QString, DistrictBoundary>& boundaries,
                       QMap<QString, DistrictHierarchyEntry>& hierarchy);
