#include "district_map.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineF>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QToolTip>
#include <QTransform>
#include <QWheelEvent>

#include <cmath>
#include <utility>

namespace {

QColor markerColor(DistrictMapPoint::Kind kind)
{
    using Kind = DistrictMapPoint::Kind;
    switch (kind) {
    case Kind::FederalDistrict: return QColor("#9a6520");
    case Kind::Territory: return QColor("#1f746c");
    case Kind::Province: return QColor("#765986");
    case Kind::City: return QColor("#ad573c");
    default: return QColor("#245680");
    }
}

} // namespace

QPainterPath readDistrictBasemap()
{
    QFile file(":/constitution/data/map_land.json");
    QPainterPath land;
    if (!file.open(QIODevice::ReadOnly))
        return land;
    land.setFillRule(Qt::OddEvenFill);
    const auto rings = QJsonDocument::fromJson(file.readAll()).array();
    for (const auto& ring : rings) {
        QPolygonF coast;
        const auto coordinates = ring.toArray();
        for (const auto& value : coordinates) {
            const auto point = value.toArray();
            if (point.size() == 2 && point[0].isDouble() && point[1].isDouble())
                coast << QPointF(point[0].toDouble(), -point[1].toDouble());
        }
        if (coast.size() >= 4) {
            land.addPolygon(coast);
            land.closeSubpath();
        }
    }
    return land;
}

DistrictMap::DistrictMap(const QPainterPath& land, QVector<DistrictMapPoint> points, Select select)
    : land_(land), points_(std::move(points)), select_(std::move(select))
{
    setObjectName("districtMap");
    setAccessibleName(QStringLiteral("行政区划地图"));
    setMinimumHeight(165);
    setCursor(Qt::OpenHandCursor);
    resetView();
}

DistrictMap::Layer DistrictMap::layerFor(DistrictMapPoint::Kind kind)
{
    using Kind = DistrictMapPoint::Kind;
    if (kind == Kind::Region)
        return Layer::Regions;
    if (kind == Kind::Province || kind == Kind::City)
        return Layer::Local;
    return Layer::Federal;
}

void DistrictMap::setLayer(Layer layer)
{
    if (layer_ == layer)
        return;
    layer_ = layer;
    resetView();
}

QRectF DistrictMap::viewBounds() const
{
    return layer_ == Layer::Federal ? QRectF(-180, -84, 360, 147) : QRectF(-14, -72, 60, 39);
}

void DistrictMap::resetView()
{
    zoom_ = 1.0;
    center_ = viewBounds().center();
    update();
}

QTransform DistrictMap::mapTransform() const
{
    const auto bounds = viewBounds();
    const double scale = zoom_ * qMin(qMax(1.0, width() - 24.0) / bounds.width(),
                                      qMax(1.0, height() - 24.0) / bounds.height());
    QTransform transform;
    transform.translate(width() / 2.0, height() / 2.0);
    transform.scale(scale, scale);
    transform.translate(-center_.x(), -center_.y());
    return transform;
}

void DistrictMap::moveCenter(const QPointF& point)
{
    center_ = QPointF(qBound(-180.0, point.x(), 180.0), qBound(-85.0, point.y(), 85.0));
    update();
}

void DistrictMap::setSelected(const QString& id)
{
    selected_ = id;
    const auto transform = mapTransform();
    for (const auto& point : points_) {
        if (point.id == id && layerFor(point.kind) == layer_) {
            if (!QRectF(rect()).adjusted(20, 20, -20, -20).contains(transform.map(point.position)))
                moveCenter(point.position);
            break;
        }
    }
    update();
}

void DistrictMap::zoomAt(double factor, const QPointF& pixel)
{
    const auto anchor = mapTransform().inverted().map(pixel);
    zoom_ = qBound(0.8, zoom_ * factor, 64.0);
    moveCenter(center_ + anchor - mapTransform().inverted().map(pixel));
}

void DistrictMap::zoomIn() { zoomAt(1.3, QRectF(rect()).center()); }
void DistrictMap::zoomOut() { zoomAt(1.0 / 1.3, QRectF(rect()).center()); }

QVector<DistrictMap::Marker> DistrictMap::visibleMarkers() const
{
    QVector<Marker> result;
    const auto transform = mapTransform();
    for (const auto& point : points_) {
        if (layerFor(point.kind) != layer_)
            continue;
        const auto pixel = transform.map(point.position);
        if (!QRectF(rect()).contains(pixel))
            continue;
        bool grouped = false;
        for (auto& marker : result) {
            if (QLineF(marker.pixel, pixel).length() <= 19.0) {
                marker.districts.append(&point);
                grouped = true;
                break;
            }
        }
        if (!grouped)
            result.append(Marker{pixel, {&point}});
    }
    return result;
}

DistrictMap::Marker DistrictMap::markerAt(const QPointF& pixel) const
{
    double closest = 12.0;
    Marker found;
    for (const auto& marker : visibleMarkers()) {
        const auto distance = QLineF(pixel, marker.pixel).length();
        if (distance <= closest) {
            found = marker;
            closest = distance;
        }
    }
    return found;
}

void DistrictMap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor("#e0edf4"));
    const auto transform = mapTransform();
    painter.setPen(QPen(QColor("#c3d6df"), 1, Qt::DotLine));
    for (int longitude = -180; longitude <= 180; longitude += 15)
        painter.drawLine(transform.map(QPointF(longitude, -90)), transform.map(QPointF(longitude, 90)));
    for (int latitude = -75; latitude <= 75; latitude += 15)
        painter.drawLine(transform.map(QPointF(-180, latitude)), transform.map(QPointF(180, latitude)));
    painter.setPen(QPen(QColor("#acb9af"), 1));
    painter.setBrush(QColor("#f4f2e9"));
    painter.drawPath(transform.map(land_));

    QString activeLabel;
    QPointF activePixel;
    for (const auto& marker : visibleMarkers()) {
        const int count = static_cast<int>(marker.districts.size());
        bool selected = false;
        for (const auto* district : marker.districts) {
            if (district->id == selected_) {
                activeLabel = district->name;
                activePixel = marker.pixel;
                selected = true;
                break;
            }
        }
        const int radius = count > 1 ? 10 : 6;
        if (selected) {
            painter.setPen(QPen(QColor("#aa7828"), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(marker.pixel, radius + 3, radius + 3);
        }
        painter.setPen(QPen(Qt::white, 1.4));
        painter.setBrush(count > 1 ? QColor("#394961") : markerColor(marker.districts.front()->kind));
        painter.drawEllipse(marker.pixel, radius, radius);
        if (count > 1) {
            painter.setPen(Qt::white);
            painter.drawText(QRectF(marker.pixel.x() - 10, marker.pixel.y() - 10, 20, 20),
                             Qt::AlignCenter, QString::number(count));
        }
    }
    if (!activeLabel.isEmpty()) {
        const auto metrics = painter.fontMetrics();
        const int labelWidth = qMin(metrics.horizontalAdvance(activeLabel) + 14, qMax(1, width() - 8));
        const int labelHeight = metrics.height() + 6;
        const double rightOfMarker = activePixel.x() + 15;
        const double labelX = rightOfMarker + labelWidth <= width() - 4
            ? rightOfMarker : activePixel.x() - 15 - labelWidth;
        const QRectF box(qBound(4.0, labelX, qMax(4.0, width() - labelWidth - 4.0)),
                         qBound(4.0, activePixel.y() - labelHeight / 2.0, qMax(4.0, height() - labelHeight - 4.0)),
                         labelWidth, labelHeight);
        painter.setPen(QColor("#a38954"));
        painter.setBrush(QColor("#fff9eb"));
        painter.drawRoundedRect(box, 4, 4);
        painter.setPen(QColor("#182b3d"));
        painter.drawText(box.adjusted(7, 0, -7, 0), Qt::AlignVCenter,
                         metrics.elidedText(activeLabel, Qt::ElideRight, qMax(0, labelWidth - 14)));
    }
    painter.setPen(QColor("#a8b8c2"));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void DistrictMap::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(event);
    press_ = previous_ = event->pos();
    dragging_ = false;
    event->accept();
}

void DistrictMap::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return QWidget::mouseMoveEvent(event);
    if (dragging_ || (event->pos() - press_).manhattanLength() >= QApplication::startDragDistance()) {
        dragging_ = true;
        setCursor(Qt::ClosedHandCursor);
        const auto inverse = mapTransform().inverted();
        moveCenter(center_ + inverse.map(QPointF(previous_)) - inverse.map(QPointF(event->pos())));
        previous_ = event->pos();
    }
    event->accept();
}

void DistrictMap::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return QWidget::mouseReleaseEvent(event);
    event->accept();
    setCursor(Qt::OpenHandCursor);
    if (dragging_) {
        dragging_ = false;
        return;
    }
    const auto marker = markerAt(event->pos());
    if (marker.districts.size() == 1) {
        select_(marker.districts.front()->id);
    } else if (!marker.districts.isEmpty()) {
        QMenu choices(this);
        for (const auto* district : marker.districts) {
            auto* choice = choices.addAction(district->name);
            connect(choice, &QAction::triggered, this, [this, district] { select_(district->id); });
        }
        choices.exec(mapToGlobal(event->pos()));
    }
}

void DistrictMap::wheelEvent(QWheelEvent* event)
{
    zoomAt(std::pow(1.3, event->angleDelta().y() / 120.0), event->position());
    event->accept();
}

bool DistrictMap::event(QEvent* event)
{
    if (event->type() != QEvent::ToolTip)
        return QWidget::event(event);
    const auto* help = static_cast<QHelpEvent*>(event);
    const auto marker = markerAt(help->pos());
    if (marker.districts.size() == 1)
        QToolTip::showText(help->globalPos(), marker.districts.front()->name, this);
    else if (!marker.districts.isEmpty())
        QToolTip::showText(help->globalPos(), QStringLiteral("点击选择 %1 个区划").arg(marker.districts.size()), this);
    else
        return QWidget::event(event);
    return true;
}
