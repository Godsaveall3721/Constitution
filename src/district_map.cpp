#include "district_map.h"
#include "map_svg.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QHelpEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QToolTip>
#include <QTransform>
#include <QWheelEvent>
#include <QXmlStreamReader>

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
    case Kind::Reference: return QColor("#305a8c");
    default: return QColor("#245680");
    }
}

MapPoint coordinates(const QPointF& point)
{
    return {point.x(), point.y()};
}

QPointF pixelPoint(MapPoint point)
{
    return QPointF(point.x, point.y);
}

void addRing(DistrictBoundary& shape, const MapPoint* points, size_t count)
{
    if (count < 3)
        return;
    QPolygonF polygon;
    const auto start = static_cast<size_t>(shape.points.size());
    for (size_t i = 0; i < count; ++i) {
        shape.points.append(points[i]);
        polygon.append(pixelPoint(points[i]));
    }
    shape.rings.append(MapRing{start, count});
    shape.outline.addPolygon(polygon);
    shape.outline.closeSubpath();
}

QMap<QString, DistrictBoundary> readRepublicRegionSvg()
{
    QFile file(":/constitution/data/republic_regions.svg");
    if (!file.open(QIODevice::ReadOnly))
        return {};

    QXmlStreamReader svg(&file);
    QMap<QString, DistrictBoundary> regions;
    while (!svg.atEnd()) {
        svg.readNext();
        if (!svg.isStartElement() || svg.name() != QLatin1String("path"))
            continue;
        const auto attrs = svg.attributes();
        const auto id = attrs.value(QLatin1String("id")).toString();
        const auto path = attrs.value(QLatin1String("d")).toLatin1();
        MapSvgShape decoded;
        if (id.isEmpty() || regions.contains(id) || !map_svg_read_path(path.constData(), &decoded)) {
            qWarning("Invalid Republic boundary SVG path: %s", qPrintable(id));
            return {};
        }
        DistrictBoundary shape;
        shape.outline.setFillRule(Qt::OddEvenFill);
        shape.fill = QColor(attrs.value(QLatin1String("fill")).toString());
        for (size_t i = 0; i < decoded.ring_count; ++i) {
            const auto ring = decoded.rings[i];
            addRing(shape, decoded.points + ring.first, ring.count);
        }
        map_svg_free_shape(&decoded);
        regions.insert(id, std::move(shape));
    }
    return svg.hasError() ? QMap<QString, DistrictBoundary>{} : regions;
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

QMap<QString, DistrictBoundary> readDistrictBoundaries()
{
    QFile file(":/constitution/data/district_map_boundaries.json");
    if (!file.open(QIODevice::ReadOnly))
        return {};

    auto boundaries = readRepublicRegionSvg();
    const auto shapes = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = shapes.constBegin(); it != shapes.constEnd(); ++it) {
        if (boundaries.contains(it.key()))
            continue;
        DistrictBoundary shape;
        shape.outline.setFillRule(Qt::OddEvenFill);
        for (const auto& ring : it.value().toArray()) {
            QVector<MapPoint> points;
            for (const auto& entry : ring.toArray()) {
                const auto point = entry.toArray();
                if (point.size() == 2 && point[0].isDouble() && point[1].isDouble()) {
                    const MapPoint location{point[0].toDouble(), -point[1].toDouble()};
                    points.append(location);
                }
            }
            if (points.size() >= 4)
                addRing(shape, points.constData(), static_cast<size_t>(points.size()));
        }
        if (!shape.outline.isEmpty())
            boundaries.insert(it.key(), std::move(shape));
    }
    return boundaries;
}

DistrictMap::DistrictMap(const QPainterPath& land, QMap<QString, DistrictBoundary> boundaries,
                         QVector<DistrictMapPoint> points, Select select)
    : land_(land), boundaries_(std::move(boundaries)), points_(std::move(points)), select_(std::move(select))
{
    setObjectName("districtMap");
    setAccessibleName(QStringLiteral("行政区划地图"));
    setMinimumHeight(165);
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);
    resetView();
}

DistrictMap::Layer DistrictMap::layerFor(DistrictMapPoint::Kind kind)
{
    using Kind = DistrictMapPoint::Kind;
    if (kind == Kind::Region)
        return Layer::Regions;
    if (kind == Kind::Province || kind == Kind::City)
        return Layer::Local;
    if (kind == Kind::Reference)
        return Layer::Reference;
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
    return layer_ == Layer::Federal || layer_ == Layer::Reference
        ? QRectF(-180, -84, 360, 147) : QRectF(-14, -72, 60, 39);
}

void DistrictMap::resetView()
{
    zoom_ = 1.0;
    center_ = viewBounds().center();
    referenceParent_.clear();
    hovered_.clear();
    update();
}

MapTransform DistrictMap::mapTransform() const
{
    const auto bounds = viewBounds();
    return map_transform(width(), height(), bounds.width(), bounds.height(), coordinates(center_), zoom_);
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
            if (layer_ == Layer::Reference && referenceParent_ != point.parent) {
                referenceParent_ = point.parent;
                const auto parent = boundaries_.constFind(point.parent);
                if (parent != boundaries_.cend() && parent->outline.boundingRect().contains(point.position))
                    fitBounds(parent->outline.boundingRect());
                else
                    fitSelected();
            } else if (!QRectF(rect()).adjusted(20, 20, -20, -20).contains(
                           pixelPoint(map_project(transform, coordinates(point.position))))) {
                moveCenter(point.position);
            }
            break;
        }
    }
    update();
}

bool DistrictMap::onLayer(const DistrictMapPoint& point) const
{
    return layerFor(point.kind) == layer_
        && (layer_ != Layer::Reference || referenceParent_.isEmpty() || referenceParent_ == point.parent);
}

void DistrictMap::fitBounds(const QRectF& bounds)
{
    const auto world = viewBounds();
    const auto fit = map_transform(width(), height(), qMax(0.025, bounds.width() * 1.24),
                                   qMax(0.025, bounds.height() * 1.24), {}, 1.0);
    const auto base = map_transform(width(), height(), world.width(), world.height(), {}, 1.0);
    zoom_ = qBound(0.8, fit.scale / base.scale, 2048.0);
    moveCenter(bounds.center());
}

void DistrictMap::fitSelected()
{
    for (const auto& point : points_) {
        if (point.id != selected_ || !onLayer(point))
            continue;
        const auto shape = boundaries_.constFind(point.id);
        const auto bounds = shape == boundaries_.cend()
            ? QRectF(point.position - QPointF(0.4, 0.3), QSizeF(0.8, 0.6))
            : shape->outline.boundingRect();
        fitBounds(bounds);
        return;
    }
}

void DistrictMap::zoomAt(double factor, const QPointF& pixel)
{
    const auto anchor = pixelPoint(map_unproject(mapTransform(), coordinates(pixel)));
    zoom_ = qBound(0.8, zoom_ * factor, 2048.0);
    moveCenter(center_ + anchor - pixelPoint(map_unproject(mapTransform(), coordinates(pixel))));
}

void DistrictMap::zoomIn() { zoomAt(1.3, QRectF(rect()).center()); }
void DistrictMap::zoomOut() { zoomAt(1.0 / 1.3, QRectF(rect()).center()); }

QVector<DistrictMap::Marker> DistrictMap::visibleMarkers() const
{
    QVector<Marker> result;
    const auto transform = mapTransform();
    for (const auto& point : points_) {
        if (!onLayer(point))
            continue;
        const auto pixel = pixelPoint(map_project(transform, coordinates(point.position)));
        if (!QRectF(rect()).contains(pixel))
            continue;
        bool grouped = false;
        for (auto& marker : result) {
            if (map_distance_squared(coordinates(marker.pixel), coordinates(pixel)) <= 19.0 * 19.0) {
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
    double closest = 12.0 * 12.0;
    Marker found;
    for (const auto& marker : visibleMarkers()) {
        const auto distance = map_distance_squared(coordinates(pixel), coordinates(marker.pixel));
        if (distance <= closest) {
            found = marker;
            closest = distance;
        }
    }
    return found;
}

const DistrictMapPoint* DistrictMap::boundaryAt(const QPointF& pixel) const
{
    const auto location = map_unproject(mapTransform(), coordinates(pixel));
    const DistrictMapPoint* found = nullptr;
    double smallest = 0;
    for (const auto& point : points_) {
        if (!onLayer(point))
            continue;
        const auto boundary = boundaries_.constFind(point.id);
        if (boundary == boundaries_.cend())
            continue;
        const auto bounds = boundary->outline.boundingRect();
        const double area = bounds.width() * bounds.height();
        if ((found && area >= smallest) || !bounds.contains(pixelPoint(location)))
            continue;
        if (map_area_contains(boundary->points.constData(), boundary->rings.constData(),
                              static_cast<size_t>(boundary->rings.size()), location)) {
            found = &point;
            smallest = area;
        }
    }
    return found;
}

void DistrictMap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor("#e0edf4"));
    const auto map = mapTransform();
    const QTransform transform(map.scale, 0, 0, map.scale, map.offset_x, map.offset_y);
    painter.setPen(QPen(QColor("#c3d6df"), 1, Qt::DotLine));
    for (int longitude = -180; longitude <= 180; longitude += 15)
        painter.drawLine(transform.map(QPointF(longitude, -90)), transform.map(QPointF(longitude, 90)));
    for (int latitude = -75; latitude <= 75; latitude += 15)
        painter.drawLine(transform.map(QPointF(-180, latitude)), transform.map(QPointF(180, latitude)));
    if (layer_ == Layer::Regions)
        painter.setPen(Qt::NoPen);
    else
        painter.setPen(QPen(QColor("#acb9af"), 1));
    painter.setBrush(QColor("#f4f2e9"));
    painter.drawPath(transform.map(land_));

    if (layer_ == Layer::Reference) {
        for (const auto& point : points_) {
            if (!onLayer(point))
                continue;
            const auto boundary = boundaries_.constFind(point.id);
            if (boundary != boundaries_.cend() && transform.mapRect(boundary->outline.boundingRect()).intersects(rect()))
                painter.fillPath(transform.map(boundary->outline), QColor("#f4f2e9"));
        }
    }
    const auto drawBoundary = [&](const DistrictMapPoint& point, bool emphasized) {
        if (!onLayer(point))
            return;
        const auto boundary = boundaries_.constFind(point.id);
        if (boundary == boundaries_.cend())
            return;
        const auto pixels = transform.mapRect(boundary->outline.boundingRect());
        const bool active = point.id == selected_;
        if (!pixels.intersects(rect()) || (!emphasized && !boundary->fill.isValid()
                                           && pixels.width() < 8 && pixels.height() < 8))
            return;

        if (emphasized) {
            const auto color = active ? QColor("#9b651b") : QColor("#254d76");
            painter.setPen(QPen(color, active ? 2.3 : 1.5, Qt::DashLine));
            const auto tint = active ? QColor(236, 179, 70, 48) : QColor(69, 123, 174, 33);
            painter.setBrush(tint);
        } else {
            painter.setPen(QPen(QColor("#687f83"), 1.0,
                                boundary->fill.isValid() ? Qt::SolidLine : Qt::DashLine));
            painter.setBrush(boundary->fill.isValid() ? QBrush(boundary->fill) : QBrush(Qt::NoBrush));
        }
        painter.drawPath(transform.map(boundary->outline));
    };
    for (const auto& point : points_)
        drawBoundary(point, false);
    for (const auto& point : points_) {
        if (point.id == selected_ || point.id == hovered_)
            drawBoundary(point, true);
    }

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
            painter.setPen(QPen(QColor("#aa7828"), 1.8, Qt::DashLine));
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
    if (!(event->buttons() & Qt::LeftButton)) {
        const auto marker = markerAt(event->pos());
        const auto* point = marker.districts.isEmpty() ? boundaryAt(event->pos()) : marker.districts.front();
        const auto id = point ? point->id : QString{};
        if (hovered_ != id) {
            hovered_ = id;
            setCursor(point ? Qt::PointingHandCursor : Qt::OpenHandCursor);
            update();
        }
        return QWidget::mouseMoveEvent(event);
    }
    if (dragging_ || (event->pos() - press_).manhattanLength() >= QApplication::startDragDistance()) {
        dragging_ = true;
        setCursor(Qt::ClosedHandCursor);
        const auto transform = mapTransform();
        moveCenter(center_ + pixelPoint(map_unproject(transform, coordinates(previous_)))
                           - pixelPoint(map_unproject(transform, coordinates(event->pos()))));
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
    } else if (const auto* boundary = boundaryAt(event->pos())) {
        select_(boundary->id);
    }
}

void DistrictMap::wheelEvent(QWheelEvent* event)
{
    const double steps = event->angleDelta().y() != 0 ? event->angleDelta().y() / 120.0
                                                      : event->pixelDelta().y() / 60.0;
    zoomAt(std::pow(1.3, steps), event->position());
    event->accept();
}

bool DistrictMap::event(QEvent* event)
{
    if (event->type() == QEvent::Leave && !hovered_.isEmpty()) {
        hovered_.clear();
        update();
    }
    if (event->type() != QEvent::ToolTip)
        return QWidget::event(event);
    const auto* help = static_cast<QHelpEvent*>(event);
    const auto marker = markerAt(help->pos());
    if (marker.districts.size() == 1)
        QToolTip::showText(help->globalPos(), marker.districts.front()->name, this);
    else if (!marker.districts.isEmpty())
        QToolTip::showText(help->globalPos(), QStringLiteral("点击选择 %1 个区划").arg(marker.districts.size()), this);
    else if (const auto* boundary = boundaryAt(help->pos()))
        QToolTip::showText(help->globalPos(), boundary->name, this);
    else
        return QWidget::event(event);
    return true;
}
