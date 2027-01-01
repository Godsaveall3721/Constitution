#include "district_map.h"
#include "map_atlas.h"
#include "map_svg.h"

#include <QApplication>
#include <QFile>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QTransform>
#include <QWheelEvent>

#include <cmath>
#include <utility>

namespace {

MapPoint coordinates(const QPointF& point)
{
    return {point.x(), point.y()};
}

QPointF pixelPoint(MapPoint point)
{
    return QPointF(point.x, point.y);
}

void addPath(QPainterPath& path, const MapSvgShape& shape, bool closeAreas)
{
    for (size_t index = 0; index < shape.ring_count; ++index) {
        const auto ring = shape.rings[index];
        if (closeAreas && ring.count < 3)
            continue;
        path.moveTo(pixelPoint(shape.points[ring.first]));
        for (size_t i = 1; i < ring.count; ++i)
            path.lineTo(pixelPoint(shape.points[ring.first + i]));
        if (ring.closed || closeAreas)
            path.closeSubpath();
    }
}

void addBoundary(DistrictBoundary& boundary, const MapSvgShape& shape)
{
    addPath(boundary.outline, shape, true);
    for (size_t i = 0; i < shape.ring_count; ++i) {
        const auto ring = shape.rings[i];
        if (ring.count < 3)
            continue;
        boundary.rings.append(MapRing{static_cast<size_t>(boundary.points.size()), ring.count, 1});
        for (size_t j = 0; j < ring.count; ++j)
            boundary.points.append(shape.points[ring.first + j]);
    }
}

struct AtlasReader {
    DistrictBasemap* basemap;
    QMap<QString, DistrictBoundary>* districts;
    QMap<QString, DistrictHierarchyEntry>* hierarchy;
};

int visitAtlas(const MapSvgNode* node, const MapSvgShape* shape, void* user)
{
    auto& atlas = *static_cast<AtlasReader*>(user);
    auto& part = (*atlas.basemap)[QString::fromUtf8(node->country ? node->country : node->id)];
    if (node->layer == MAP_SVG_OUTLINE) {
        addPath(part.borders, *shape, false);
        return 1;
    }
    addPath(part.land, *shape, true);
    if (node->layer == MAP_SVG_SUBDIVISION)
        addPath(part.subdivisions, *shape, true);

    const auto district = QString::fromUtf8(node->district);
    if (node->areas) {
        const auto areas = QString::fromUtf8(node->areas).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (const auto& id : areas) {
            if (id != district)
                addBoundary((*atlas.districts)[id], *shape);
        }
    }
    if (!district.isEmpty()) {
        auto& boundary = (*atlas.districts)[district];
        if (node->reference)
            boundary.reference = QString::fromUtf8(node->reference);
        addBoundary(boundary, *shape);
    }
    return 1;
}

int visitDistrict(const char* id, const char* parent, const char* kind, void* user)
{
    auto& hierarchy = *static_cast<AtlasReader*>(user)->hierarchy;
    const auto name = QString::fromUtf8(id);
    if (hierarchy.contains(name))
        return 0;
    hierarchy.insert(name, {QString::fromUtf8(parent), QString::fromUtf8(kind)});
    return 1;
}

MapBounds mapBounds(const QRectF& rect)
{
    return {rect.left(), rect.top(), rect.right(), rect.bottom()};
}

QRgb fillColor(const DistrictMapArea& area, const DistrictBoundary& boundary)
{
    using Kind = DistrictMapArea::Kind;
    switch (area.kind) {
    case Kind::Member: return qRgba(73, 139, 185, 157);
    case Kind::FederalDistrict: return qRgba(216, 161, 71, 182);
    case Kind::Territory: return qRgba(69, 157, 134, 169);
    default: return boundary.fill.isValid() ? boundary.fill.rgba() : qRgba(133, 158, 190, 128);
    }
}

} // namespace

bool readDistrictAtlas(DistrictBasemap& basemap, QMap<QString, DistrictBoundary>& boundaries,
                       QMap<QString, DistrictHierarchyEntry>& hierarchy)
{
    QFile file(QStringLiteral(":/constitution/data/world_administrative_reference.svg"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto contents = file.readAll();
    AtlasReader reader{&basemap, &boundaries, &hierarchy};
    if (!map_svg_read_document(contents.constData(), static_cast<size_t>(contents.size()), visitAtlas, visitDistrict, &reader))
        return false;
    const QStringList regions{
        QStringLiteral("Italia-Hellas_Region"), QStringLiteral("Austria-Hungary-Danubia_Region"),
        QStringLiteral("Polonia-Lithuania_Region"), QStringLiteral("Rhine-Germania_Region"),
        QStringLiteral("Gaul-France_Region"), QStringLiteral("Scandinavia-Kalmar_Region"),
        QStringLiteral("Iberian_Region"), QStringLiteral("England-Celtic-Realm_Region")
    };
    const QColor colors[] = {QColor("#c4d9c0"), QColor("#ead4a9"), QColor("#c6d4eb"), QColor("#dac8df"),
                             QColor("#f1c9b1"), QColor("#b9d9d3"), QColor("#e6d99b"), QColor("#d4cbe6")};
    for (int i = 0; i < regions.size(); ++i) {
        const auto shape = boundaries.find(regions[i]);
        if (shape == boundaries.end() || shape->outline.isEmpty())
            return false;
        shape->fill = colors[i];
    }
    return !basemap.isEmpty() && !hierarchy.isEmpty();
}

DistrictMap::DistrictMap(DistrictBasemap basemap, QMap<QString, DistrictBoundary> boundaries,
                         QVector<DistrictMapArea> areas, Select select)
    : basemap_(std::move(basemap)), boundaries_(std::move(boundaries)), areas_(std::move(areas)), select_(std::move(select))
{
    setObjectName("districtMap");
    setAccessibleName(QStringLiteral("行政区划地图"));
    setMinimumHeight(165);
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);
    resetView();
}

DistrictMap::Layer DistrictMap::layerFor(DistrictMapArea::Kind kind)
{
    using Kind = DistrictMapArea::Kind;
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
        ? QRectF(-180, -92, 360, 184) : QRectF(-24, -85, 72, 45);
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
    center_ = QPointF(qBound(-180.0, point.x(), 180.0), qBound(-90.0, point.y(), 90.0));
    update();
}

void DistrictMap::setSelected(const QString& id)
{
    selected_ = id;
    const auto transform = mapTransform();
    for (const auto& area : areas_) {
        if (area.id != id || layerFor(area.kind) != layer_)
            continue;
        if (layer_ == Layer::Reference && referenceParent_ != area.parent) {
            referenceParent_ = area.parent;
            const auto parent = boundaries_.constFind(area.parent);
            if (parent != boundaries_.cend())
                fitBounds(parent->outline.boundingRect());
            else
                fitSelected();
        } else if (area.kind == DistrictMapArea::Kind::FederalGroup) {
            fitSelected();
        } else if (!QRectF(rect()).adjusted(20, 20, -20, -20)
                       .contains(pixelPoint(map_project(transform, coordinates(area.center))))) {
            moveCenter(area.center);
        }
        break;
    }
    update();
}

bool DistrictMap::onLayer(const DistrictMapArea& area) const
{
    return layerFor(area.kind) == layer_
        && (layer_ != Layer::Reference || referenceParent_.isEmpty() || referenceParent_ == area.parent);
}

void DistrictMap::fitBounds(const QRectF& bounds)
{
    const auto world = viewBounds();
    const auto fit = map_transform(width(), height(), qMax(0.0001, bounds.width() * 1.16),
                                   qMax(0.0001, bounds.height() * 1.16), {}, 1.0);
    const auto base = map_transform(width(), height(), world.width(), world.height(), {}, 1.0);
    zoom_ = qBound(0.8, fit.scale / base.scale, 65536.0);
    moveCenter(bounds.center());
}

void DistrictMap::fitSelected()
{
    const auto shape = boundaries_.constFind(selected_);
    if (shape != boundaries_.cend())
        fitBounds(shape->outline.boundingRect());
}

void DistrictMap::zoomAt(double factor, const QPointF& pixel)
{
    const auto anchor = pixelPoint(map_unproject(mapTransform(), coordinates(pixel)));
    zoom_ = qBound(0.8, zoom_ * factor, 65536.0);
    moveCenter(center_ + anchor - pixelPoint(map_unproject(mapTransform(), coordinates(pixel))));
}

void DistrictMap::zoomIn() { zoomAt(1.3, QRectF(rect()).center()); }
void DistrictMap::zoomOut() { zoomAt(1.0 / 1.3, QRectF(rect()).center()); }

const DistrictMapArea* DistrictMap::boundaryAt(const QPointF& pixel) const
{
    const auto transform = mapTransform();
    const auto location = map_unproject(transform, coordinates(pixel));
    const auto position = pixelPoint(location);
    const DistrictMapArea* found = nullptr;
    const DistrictMapArea* nearEdge = nullptr;
    using Kind = DistrictMapArea::Kind;
    double smallest = 0;
    const double margin = 3 / transform.scale;
    double closest = margin * margin;
    for (const auto& area : areas_) {
        if (!onLayer(area) || area.kind == Kind::FederalGroup)
            continue;
        const auto boundary = boundaries_.constFind(area.id);
        if (boundary == boundaries_.cend())
            continue;
        const auto bounds = boundary->outline.boundingRect();
        const double size = bounds.width() * bounds.height();
        const auto count = static_cast<size_t>(boundary->rings.size());
        if ((!found || size < smallest) && bounds.contains(position)
            && map_area_contains(boundary->points.constData(), boundary->rings.constData(), count, location)) {
            found = &area;
            smallest = size;
        }
        if (!found && bounds.adjusted(-margin, -margin, margin, margin).contains(position)) {
            const auto distance = map_atlas_edge_distance(boundary->points.constData(), boundary->rings.constData(),
                                                          count, location, closest);
            if (distance < closest) {
                closest = distance;
                nearEdge = &area;
            }
        }
    }
    return found ? found : nearEdge;
}

void DistrictMap::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor("#e1edf4"));
    const auto map = mapTransform();
    const QTransform transform(map.scale, 0, 0, map.scale, map.offset_x, map.offset_y);
    const auto topLeft = pixelPoint(map_unproject(map, {0, 0}));
    const auto bottomRight = pixelPoint(map_unproject(map, {double(width()), double(height())}));
    const auto viewport = mapBounds(QRectF(topLeft, bottomRight));
    QVector<MapAtlasFeature> features;
    QVector<const QPainterPath*> outlines;
    const auto add = [&](const QPainterPath& path, MapAtlasRole role, MapAtlasFocus focus, QRgb tint, bool schematic) {
        if (path.isEmpty())
            return;
        features.append(MapAtlasFeature{mapBounds(path.boundingRect()), role, focus, tint, 1, schematic});
        outlines.append(&path);
    };
    for (auto it = basemap_.cbegin(); it != basemap_.cend(); ++it) {
        add(it->land, MAP_ATLAS_LAND, MAP_ATLAS_NORMAL, 0, false);
        add(it->borders, MAP_ATLAS_COUNTRY_LINES, MAP_ATLAS_NORMAL, 0, false);
        add(it->subdivisions, MAP_ATLAS_ADMIN1_LINES, MAP_ATLAS_NORMAL, 0, false);
    }
    const DistrictMapArea* active = nullptr;
    for (const auto& area : areas_) {
        if (!onLayer(area))
            continue;
        const auto boundary = boundaries_.constFind(area.id);
        if (boundary == boundaries_.cend())
            continue;
        const bool selected = area.id == selected_;
        const bool hovered = area.id == hovered_;
        const auto role = area.kind == DistrictMapArea::Kind::FederalGroup ? MAP_ATLAS_AGGREGATE : MAP_ATLAS_DISTRICT;
        if (role == MAP_ATLAS_AGGREGATE && !selected)
            continue;
        const auto focus = selected ? MAP_ATLAS_SELECTED : (hovered ? MAP_ATLAS_HOVERED : MAP_ATLAS_NORMAL);
        add(boundary->outline, role, focus, fillColor(area, *boundary), !boundary->reference.isEmpty());
        if (selected)
            active = &area;
    }

    struct PaintContext {
        QPainter* painter;
        const QVector<const QPainterPath*>* paths;
    } context{&painter, &outlines};
    painter.setWorldTransform(transform);
    map_atlas_render(features.constData(), static_cast<size_t>(features.size()), viewport,
        [](size_t index, MapAtlasStyle style, void* user) {
            auto& context = *static_cast<PaintContext*>(user);
            if (style.stroke_width > 0) {
                QPen pen(QColor::fromRgba(style.stroke), style.stroke_width,
                         style.dashed ? Qt::DashLine : Qt::SolidLine);
                pen.setCosmetic(true);
                pen.setJoinStyle(Qt::RoundJoin);
                context.painter->setPen(pen);
            } else {
                context.painter->setPen(Qt::NoPen);
            }
            context.painter->setBrush(style.fill ? QBrush(QColor::fromRgba(style.fill)) : QBrush(Qt::NoBrush));
            context.painter->drawPath(*context.paths->at(static_cast<int>(index)));
        }, &context);
    painter.resetTransform();

    if (active) {
        const auto position = pixelPoint(map_project(map, coordinates(active->center)));
        if (QRectF(rect()).contains(position)) {
            const auto metrics = painter.fontMetrics();
            const int labelWidth = qMin(metrics.horizontalAdvance(active->name) + 14, qMax(1, width() - 8));
            const int labelHeight = metrics.height() + 6;
            const double labelX = position.x() + labelWidth + 12 <= width() - 4
                ? position.x() + 12 : position.x() - 12 - labelWidth;
            const QRectF box(qBound(4.0, labelX, qMax(4.0, width() - labelWidth - 4.0)),
                             qBound(4.0, position.y() - labelHeight / 2.0,
                                    qMax(4.0, height() - labelHeight - 4.0)),
                             labelWidth, labelHeight);
            painter.setPen(QColor("#a38954"));
            painter.setBrush(QColor("#fff9eb"));
            painter.drawRoundedRect(box, 4, 4);
            painter.setPen(QColor("#182b3d"));
            painter.drawText(box.adjusted(7, 0, -7, 0), Qt::AlignVCenter,
                             metrics.elidedText(active->name, Qt::ElideRight, qMax(0, labelWidth - 14)));
        }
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
        const auto* area = boundaryAt(event->pos());
        const auto id = area ? area->id : QString{};
        if (hovered_ != id) {
            hovered_ = id;
            setCursor(area ? Qt::PointingHandCursor : Qt::OpenHandCursor);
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
    if (const auto* area = boundaryAt(event->pos()))
        select_(area->id);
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
    if (const auto* area = boundaryAt(help->pos())) {
        const auto extent = boundaries_.constFind(area->id);
        const QString suffix = extent->reference.isEmpty() ? QString{} : QStringLiteral(" · 参考范围");
        QToolTip::showText(help->globalPos(), area->name + suffix, this);
        return true;
    }
    return QWidget::event(event);
}
