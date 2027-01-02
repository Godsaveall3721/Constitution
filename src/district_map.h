#pragma once

#include "map_geometry.h"

#include <QElapsedTimer>
#include <QMap>
#include <QTimer>
#include <QPainterPath>
#include <QVector>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

class MapGlobe;
class MapGlobeSurface;
class MapTileCache;

struct DistrictMapArea {
    enum class Kind { FederalGroup, Member, FederalDistrict, Territory, Region, Province, City, Subdistrict, Commune, Reference };

    QString id;
    QString name;
    QPointF center;
    Kind kind;
    QString parent;
    quint32 color;
};

struct DistrictBoundary {
    QVector<MapPoint> points;
    QVector<MapRing> rings;
    QPainterPath outline;
    std::optional<QPainterPath> exterior;
    QString reference;
    bool schematic = false;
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
    QString name;
    unsigned depth = 0;
};

class DistrictMap : public QWidget {
public:
    enum class Layer { Federal, Regions, Local, Subdistricts, Communes, Reference };
    using Select = std::function<void(const QString&)>;

    DistrictMap(DistrictBasemap basemap, QMap<QString, DistrictBoundary> boundaries,
                QVector<DistrictMapArea> areas, Select select);
    ~DistrictMap() override;
    static Layer layerFor(DistrictMapArea::Kind kind);
    void setLayer(Layer layer);
    void setGlobeEnabled(bool enabled);
    void setBlackHoleSun(bool enabled);
    void setCampaignClock(int day, double fraction, int millisecondsPerDay);
    void setSelected(const QString& id);
    void showChildren(const QString& id, Layer layer);
    void resetView();
    void fitSelected();
    void zoomIn();
    void zoomOut();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;

private:
    void rebuildTileScene();
    void updateGlobePlayback();
    void updateMap();
    void paintMap(QPainter& painter, MapGlobeSurface* gpu);
    QRectF viewBounds() const;
    MapTransform mapTransform() const;
    std::optional<QPointF> viewPosition(const QPointF& point) const;
    bool onLayer(const DistrictMapArea& area) const;
    bool within(const QString& id, const QString& parent) const;
    const DistrictMapArea* boundaryAt(const QPointF& pixel) const;
    void fitBounds(const QRectF& bounds);
    void zoomAt(double factor, const QPointF& pixel);
    void moveCenter(const QPointF& point);

    DistrictBasemap basemap_;
    QMap<QString, DistrictBoundary> boundaries_;
    QVector<DistrictMapArea> areas_;
    QMap<QString, int> areaIndex_;
    Select select_;
    Layer layer_ = Layer::Federal;
    QString selected_;
    QString hovered_;
    QString scope_;
    QPointF center_;
    double zoom_ = 1.0;
    QPoint press_;
    QPoint previous_;
    bool dragging_ = false;
    bool tileSceneDirty_ = true;
    bool mapLayerDirty_ = true;
    bool blackHoleSun_ = false;
    const DistrictMapArea* active_ = nullptr;
    std::unique_ptr<MapTileCache> tiles_;
    std::unique_ptr<MapGlobe> globe_;
    QTimer globeTimer_;
    QElapsedTimer globeFrameTime_;
    QElapsedTimer campaignClockSync_;
    QElapsedTimer lastMapInteraction_;
    int campaignDay_ = 0;
    int campaignMillisecondsPerDay_ = 0;
    double campaignDayFraction_ = 0;
    double daylightContrast_ = 1;
};

bool readDistrictAtlas(DistrictBasemap& basemap, QMap<QString, DistrictBoundary>& boundaries,
                       QMap<QString, DistrictHierarchyEntry>& hierarchy);
