#pragma once

#include <QPainterPath>
#include <QVector>
#include <QWidget>

#include <functional>

struct DistrictMapPoint {
    enum class Kind { Member, FederalDistrict, Territory, Region, Province, City };

    QString id;
    QString name;
    QPointF position;
    Kind kind;
};

class DistrictMap : public QWidget {
public:
    enum class Layer { Federal, Regions, Local };
    using Select = std::function<void(const QString&)>;

    DistrictMap(const QPainterPath& land, QVector<DistrictMapPoint> points, Select select);
    static Layer layerFor(DistrictMapPoint::Kind kind);
    void setLayer(Layer layer);
    void setSelected(const QString& id);
    void resetView();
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
    QTransform mapTransform() const;
    QVector<Marker> visibleMarkers() const;
    Marker markerAt(const QPointF& pixel) const;
    void zoomAt(double factor, const QPointF& pixel);
    void moveCenter(const QPointF& point);

    QPainterPath land_;
    QVector<DistrictMapPoint> points_;
    Select select_;
    Layer layer_ = Layer::Federal;
    QString selected_;
    QPointF center_;
    double zoom_ = 1.0;
    QPoint press_;
    QPoint previous_;
    bool dragging_ = false;
};

QPainterPath readDistrictBasemap();
