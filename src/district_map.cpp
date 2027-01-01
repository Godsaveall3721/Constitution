#include "district_map.h"
#include "map_atlas.h"
#include "map_svg.h"
#include "map_tiles.h"

#include <QApplication>
#include <QFile>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSet>
#include <QToolTip>
#include <QTransform>
#include <QWheelEvent>

#include <algorithm>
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
    QMap<QString, QPainterPath> remainingCountryLand;
    QMap<QString, QVector<QPainterPath>> republicLand;
    QMap<QString, QSet<QString>> regionOwners;
};

QPainterPath unionLand(QVector<QPainterPath> pieces)
{
    std::sort(pieces.begin(), pieces.end(), [](const QPainterPath& a, const QPainterPath& b) {
        return a.boundingRect().center().x() < b.boundingRect().center().x();
    });
    // Merge nearby pieces before larger territories. Adjacent SVG shapes can overlap.
    while (pieces.size() > 1) {
        qsizetype output = 0;
        for (qsizetype i = 0; i + 1 < pieces.size(); i += 2)
            pieces[output++] = pieces[i].united(pieces[i + 1]);
        if (pieces.size() % 2 != 0)
            pieces[output++] = pieces.last();
        pieces.resize(output);
    }
    return pieces.isEmpty() ? QPainterPath{} : pieces.first();
}

int visitAtlas(const MapSvgNode* node, const MapSvgShape* shape, void* user)
{
    auto& atlas = *static_cast<AtlasReader*>(user);
    const auto country = QString::fromUtf8(node->country ? node->country : node->id);
    auto& part = (*atlas.basemap)[country];
    part.recomposeBorders = part.recomposeBorders || node->recompose_country_border;
    if (node->layer == MAP_SVG_OUTLINE) {
        if (!node->recompose_country_border)
            addPath(part.borders, *shape, false);
        return 1;
    }

    const auto areas = QString::fromUtf8(node->areas).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto republicIndex = areas.indexOf(QStringLiteral("The_Republic_State"));
    // Separate elements paint independently, including when two regions overlap.
    QPainterPath land;
    addPath(land, *shape, true);
    if (republicIndex < 0) {
        if (node->layer == MAP_SVG_SUBDIVISION)
            part.subdivisions.addPath(land);
        if (node->recompose_country_border)
            atlas.remainingCountryLand[country].addPath(land);
    }
    const auto district = QString::fromUtf8(node->district);
    if (republicIndex >= 0 && republicIndex + 1 < areas.size())
        atlas.regionOwners[areas[republicIndex + 1]].insert(district);
    for (qsizetype i = 0; i < areas.size(); ++i) {
        const auto& id = areas[i];
        if (id == district)
            continue;
        if (republicIndex >= 0 && i >= republicIndex)
            atlas.republicLand[id].append(land);
        else
            addBoundary((*atlas.districts)[id], *shape);
    }
    if (!district.isEmpty()) {
        auto& boundary = (*atlas.districts)[district];
        if (node->reference)
            boundary.reference = QString::fromUtf8(node->reference);
        if (republicIndex >= 0)
            atlas.republicLand[district].append(land);
        else
            addBoundary(boundary, *shape);
    }
    part.land.append(std::move(land));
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

bool isOverview(const DistrictMapArea& area)
{
    return area.kind == DistrictMapArea::Kind::Region || area.kind == DistrictMapArea::Kind::Province
        || area.id == QStringLiteral("The_Republic_State");
}

QRgb fillColor(const DistrictMapArea& area, const DistrictBoundary& boundary)
{
    using Kind = DistrictMapArea::Kind;
    switch (area.kind) {
    case Kind::Member: return qRgba(73, 139, 185, 157);
    case Kind::FederalDistrict: return qRgba(216, 161, 71, 182);
    case Kind::Territory: return qRgba(69, 157, 134, 169);
    case Kind::Province:
    case Kind::City:
    case Kind::Subdistrict:
    case Kind::Commune: {
        static constexpr QRgb colors[] = {
            0xffbed1e1, 0xffe5d1ad, 0xffc6d9c0, 0xffd5c9e1,
            0xffefcfba, 0xffc1dcd8, 0xffe4dcb7, 0xffbfcde2
        };
        if (boundary.fill.isValid())
            return boundary.fill.rgba();
        const auto index = qHash(area.id, 0) % (sizeof(colors) / sizeof(colors[0]));
        return colors[index];
    }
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
    AtlasReader reader{&basemap, &boundaries, &hierarchy, {}, {}, {}};
    if (!map_svg_read_document(contents.constData(), static_cast<size_t>(contents.size()), visitAtlas, visitDistrict, &reader))
        return false;
    for (auto it = basemap.begin(); it != basemap.end(); ++it) {
        if (it->recomposeBorders)
            it->borders = reader.remainingCountryLand.value(it.key()).simplified();
    }
    for (auto it = reader.republicLand.begin(); it != reader.republicLand.end(); ++it) {
        auto& boundary = boundaries[it.key()];
        const auto kind = hierarchy.value(it.key()).kind;
        if (kind == QStringLiteral("省") || kind == QStringLiteral("广域市")
            || kind == QStringLiteral("省区") || kind == QStringLiteral("公社"))
            boundary.sourcePieces = it.value();
        boundary.outline = unionLand(std::move(it.value()));
        if (boundary.reference.isEmpty() && (kind == QStringLiteral("省区") || kind == QStringLiteral("公社")))
            boundary.reference = QStringLiteral("按源图细级行政区轮廓组合的设定范围。");
    }
    for (auto it = reader.regionOwners.cbegin(); it != reader.regionOwners.cend(); ++it) {
        QSet<QString> children;
        for (auto district = hierarchy.cbegin(); district != hierarchy.cend(); ++district) {
            if (district->parent == it.key()
                && (district->kind == QStringLiteral("省") || district->kind == QStringLiteral("广域市")))
                children.insert(district.key());
        }
        boundaries[it.key()].completeChildCoverage = !children.isEmpty() && children == it.value();
    }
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
    : basemap_(std::move(basemap)), boundaries_(std::move(boundaries)), areas_(std::move(areas)),
      select_(std::move(select)), tiles_(std::make_unique<MapTileCache>(*this))
{
    setObjectName("districtMap");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAccessibleName(QStringLiteral("行政区划地图"));
    setMinimumHeight(165);
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);
    for (int i = 0; i < areas_.size(); ++i)
        areaIndex_.insert(areas_[i].id, i);
    resetView();
}

DistrictMap::~DistrictMap() = default;

DistrictMap::Layer DistrictMap::layerFor(DistrictMapArea::Kind kind)
{
    using Kind = DistrictMapArea::Kind;
    if (kind == Kind::Region)
        return Layer::Regions;
    if (kind == Kind::Province || kind == Kind::City)
        return Layer::Local;
    if (kind == Kind::Subdistrict)
        return Layer::Subdistricts;
    if (kind == Kind::Commune)
        return Layer::Communes;
    if (kind == Kind::Reference)
        return Layer::Reference;
    return Layer::Federal;
}

void DistrictMap::setLayer(Layer layer)
{
    if (layer_ == layer)
        return;
    layer_ = layer;
    scope_ = scopeFor(selected_);
    tileSceneDirty_ = true;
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
    hovered_.clear();
    const auto scope = boundaries_.constFind(scope_);
    if (scope != boundaries_.cend())
        fitBounds(scope->outline.boundingRect());
    else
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
    tileSceneDirty_ = tileSceneDirty_ || selected_ != id;
    selected_ = id;
    const auto selected = areaIndex_.constFind(id);
    if (selected != areaIndex_.cend()) {
        const auto& area = areas_[selected.value()];
        if (layerFor(area.kind) == layer_) {
            const auto scope = scopeFor(id);
            if (scope_ != scope) {
                scope_ = scope;
                tileSceneDirty_ = true;
                resetView();
            } else if (area.kind == DistrictMapArea::Kind::FederalGroup
                       || area.kind == DistrictMapArea::Kind::FederalDistrict) {
                fitSelected();
            } else if (!QRectF(rect()).adjusted(20, 20, -20, -20)
                           .contains(pixelPoint(map_project(mapTransform(), coordinates(area.center))))) {
                moveCenter(area.center);
            }
        }
    }
    update();
}

void DistrictMap::showChildren(const QString& id, Layer layer)
{
    layer_ = layer;
    scope_ = id;
    tileSceneDirty_ = true;
    resetView();
}

QString DistrictMap::scopeFor(const QString& id) const
{
    using Kind = DistrictMapArea::Kind;
    if (layer_ == Layer::Federal || layer_ == Layer::Regions)
        return {};

    for (auto it = areaIndex_.constFind(id); it != areaIndex_.cend();
         it = areaIndex_.constFind(areas_[it.value()].parent)) {
        const auto& area = areas_[it.value()];
        if (layer_ == Layer::Reference)
            return area.kind == Kind::Reference ? area.parent : area.id;
        if (layer_ == Layer::Communes && area.kind == Kind::Subdistrict)
            return area.id;
        if ((layer_ == Layer::Subdistricts || layer_ == Layer::Communes)
            && (area.kind == Kind::Province || area.kind == Kind::City))
            return area.id;
        if (area.kind == Kind::Region)
            return area.id;
    }
    return {};
}

bool DistrictMap::within(const QString& id, const QString& parent) const
{
    for (auto it = areaIndex_.constFind(id); it != areaIndex_.cend();
         it = areaIndex_.constFind(areas_[it.value()].parent)) {
        if (areas_[it.value()].id == parent)
            return true;
    }
    return false;
}

bool DistrictMap::onLayer(const DistrictMapArea& area) const
{
    return layerFor(area.kind) == layer_ && (scope_.isEmpty() || within(area.id, scope_));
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
    using Kind = DistrictMapArea::Kind;
    const double margin = 3 / transform.scale;
    const auto layerHit = [&](Layer layer, bool allowNearby) {
        const DistrictMapArea* found = nullptr;
        const DistrictMapArea* nearEdge = nullptr;
        double smallest = 0;
        double closest = margin * margin;
        for (const auto& area : areas_) {
            if (layerFor(area.kind) != layer || area.kind == Kind::FederalGroup
                || (!scope_.isEmpty() && !within(area.id, scope_)))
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
            if (allowNearby && !found && bounds.adjusted(-margin, -margin, margin, margin).contains(position)) {
                const auto distance = map_atlas_edge_distance(boundary->points.constData(), boundary->rings.constData(),
                                                              count, location, closest);
                if (distance < closest) {
                    closest = distance;
                    nearEdge = &area;
                }
            }
        }
        return found ? found : nearEdge;
    };
    if (const auto* selected = layerHit(layer_, true))
        return selected;
    if (layer_ == Layer::Communes) {
        if (const auto* parent = layerHit(Layer::Subdistricts, false))
            return parent;
    }
    return layer_ == Layer::Subdistricts || layer_ == Layer::Communes ? layerHit(Layer::Local, false) : nullptr;
}

void DistrictMap::rebuildTileScene()
{
    MapTileScene scene;
    for (auto it = basemap_.cbegin(); it != basemap_.cend(); ++it) {
        for (const auto& land : it->land)
            scene.add(land, MAP_ATLAS_LAND, MAP_ATLAS_NORMAL);
        scene.add(it->borders, MAP_ATLAS_COUNTRY_LINES, MAP_ATLAS_NORMAL);
        scene.add(it->subdivisions, MAP_ATLAS_ADMIN1_LINES, MAP_ATLAS_NORMAL);
    }
    if (layer_ == Layer::Subdistricts || layer_ == Layer::Communes) {
        for (const auto parentLayer : {Layer::Local, Layer::Subdistricts}) {
            if (parentLayer >= layer_)
                break;
            for (const auto& area : areas_) {
                if (layerFor(area.kind) != parentLayer || (!scope_.isEmpty() && !within(area.id, scope_)))
                    continue;
                const auto boundary = boundaries_.constFind(area.id);
                if (boundary == boundaries_.cend())
                    continue;
                const auto tint = QColor::fromRgba(fillColor(area, *boundary)).lighter(113);
                scene.add(boundary->outline, MAP_ATLAS_OVERVIEW, MAP_ATLAS_NORMAL, tint.rgba());
                scene.add(boundary->outline, MAP_ATLAS_CHILD_LINES, MAP_ATLAS_NORMAL);
            }
        }
    }
    active_ = nullptr;
    QSet<QString> displayed;
    for (const auto& area : areas_) {
        if (!onLayer(area))
            continue;
        const auto boundary = boundaries_.constFind(area.id);
        if (boundary == boundaries_.cend())
            continue;
        const bool selected = area.id == selected_;
        const auto role = area.kind == DistrictMapArea::Kind::FederalGroup ? MAP_ATLAS_AGGREGATE
            : isOverview(area) ? MAP_ATLAS_OVERVIEW : MAP_ATLAS_DISTRICT;
        if (role == MAP_ATLAS_AGGREGATE && !selected)
            continue;
        scene.add(boundary->outline, role, selected ? MAP_ATLAS_SELECTED : MAP_ATLAS_NORMAL,
                  fillColor(area, *boundary), !boundary->reference.isEmpty());
        if (layer_ == Layer::Local && area.kind == DistrictMapArea::Kind::Province)
            scene.add(boundary->outline, MAP_ATLAS_PROVINCE_LINES, MAP_ATLAS_NORMAL);
        if (selected)
            active_ = &area;
        displayed.insert(area.id);
    }
    for (const auto& area : areas_) {
        const auto childLayer = layerFor(area.kind);
        if (childLayer == Layer::Federal || childLayer == Layer::Reference || !displayed.contains(area.parent)
            || childLayer <= layer_)
            continue;
        const auto boundary = boundaries_.constFind(area.id);
        if (boundary != boundaries_.cend())
            scene.add(boundary->outline, MAP_ATLAS_CHILD_LINES, MAP_ATLAS_NORMAL, 0, !boundary->reference.isEmpty());
    }

    const auto republic = boundaries_.constFind(QStringLiteral("The_Republic_State"));
    if (republic != boundaries_.cend())
        scene.add(republic->outline, MAP_ATLAS_SOVEREIGN_LINES, MAP_ATLAS_NORMAL);
    tiles_->setScene(std::move(scene));
    tileSceneDirty_ = false;
}

void DistrictMap::paintEvent(QPaintEvent*)
{
    if (tileSceneDirty_)
        rebuildTileScene();

    QPainter painter(this);
    const auto map = mapTransform();
    tiles_->paint(painter, rect(), map, devicePixelRatioF());

    painter.setRenderHint(QPainter::Antialiasing);
    if (!dragging_ && !hovered_.isEmpty() && hovered_ != selected_) {
        const auto boundary = boundaries_.constFind(hovered_);
        if (boundary != boundaries_.cend()) {
            painter.setWorldTransform(QTransform(map.scale, 0, 0, map.scale, map.offset_x, map.offset_y));
            auto style = map_atlas_focus_style(MAP_ATLAS_HOVERED);
            const auto area = areaIndex_.constFind(hovered_);
            if (area != areaIndex_.cend() && isOverview(areas_[area.value()]))
                style.stroke_width = 0;
            paintAtlasPath(painter, boundary->outline, style);
            painter.resetTransform();
        }
    }

    if (active_) {
        const auto position = pixelPoint(map_project(map, coordinates(active_->center)));
        if (QRectF(rect()).contains(position)) {
            const auto metrics = painter.fontMetrics();
            const int labelWidth = qMin(metrics.horizontalAdvance(active_->name) + 14, qMax(1, width() - 8));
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
                             metrics.elidedText(active_->name, Qt::ElideRight, qMax(0, labelWidth - 14)));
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
    if (!hovered_.isEmpty()) {
        hovered_.clear();
        update();
    }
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
