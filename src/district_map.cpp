#include "district_map.h"
#include "map_atlas.h"
#include "map_globe.h"
#include "map_svg.h"
#include "map_tiles.h"

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QHelpEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QSet>
#include <QToolTip>
#include <QTransform>
#include <QtMath>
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
    QVector<QString> order;
};

int visitAtlas(const MapSvgNode* node, const MapSvgShape* shape, void* user)
{
    auto& atlas = *static_cast<AtlasReader*>(user);
    if (node->layer == MAP_SVG_DISTRICT) {
        auto& boundary = (*atlas.districts)[QString::fromUtf8(node->district)];
        addBoundary(boundary, *shape);
        if (node->reference || node->source)
            boundary.reference = QString::fromUtf8(node->reference ? node->reference : node->source);
        boundary.schematic = boundary.schematic || node->reference;
        return 1;
    }

    const auto country = QString::fromUtf8(node->country ? node->country : node->id);
    auto& part = (*atlas.basemap)[country];
    if (node->layer == MAP_SVG_OUTLINE) {
        addPath(part.borders, *shape, false);
        return 1;
    }
    QPainterPath land;
    addPath(land, *shape, true);
    if (node->layer == MAP_SVG_SUBDIVISION)
        part.subdivisions.addPath(land);
    part.land.append(std::move(land));
    return 1;
}

int visitDistrict(const char* id, const char* parent, const char* kind, const char* label, void* user)
{
    auto& atlas = *static_cast<AtlasReader*>(user);
    auto& hierarchy = *atlas.hierarchy;
    const auto key = QString::fromUtf8(id);
    if (hierarchy.contains(key))
        return 0;
    const auto parentKey = QString::fromUtf8(parent);
    const auto upper = hierarchy.constFind(parentKey);
    const unsigned depth = upper == hierarchy.cend() ? 0 : upper->depth + 1;
    hierarchy.insert(key, {parentKey, QString::fromUtf8(kind), QString::fromUtf8(label), depth});
    atlas.order.append(key);
    return 1;
}

std::optional<QPointF> contourSample(const QPolygonF& ring)
{
    if (ring.size() < 4)
        return std::nullopt;
    const auto origin = ring.first();
    qreal twiceArea = 0;
    qreal perimeter = 0;
    qreal longest = 0;
    QPointF midpoint;
    for (int i = 1; i < ring.size(); ++i) {
        const auto a = ring[i - 1] - origin;
        const auto b = ring[i] - origin;
        twiceArea += a.x() * b.y() - a.y() * b.x();
        const auto delta = b - a;
        const auto length = std::hypot(delta.x(), delta.y());
        perimeter += length;
        if (length > longest) {
            longest = length;
            midpoint = (ring[i] + ring[i - 1]) * 0.5;
        }
    }
    if (longest == 0 || twiceArea == 0)
        return std::nullopt;

    const auto width = std::abs(twiceArea) / perimeter;
    if (width < 0.001 && std::abs(twiceArea) < 0.002)
        return std::nullopt;

    return midpoint;
}

QPainterPath exteriorBoundary(const QPainterPath& land)
{
    struct Ring {
        QPolygonF polygon;
        QRectF bounds;
        QPointF sample;
    };
    QVector<Ring> candidates;
    for (const auto& polygon : land.toSubpathPolygons()) {
        if (const auto sample = contourSample(polygon))
            candidates.append(Ring{polygon, polygon.boundingRect(), *sample});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Ring& a, const Ring& b) {
        return a.bounds.width() * a.bounds.height() > b.bounds.width() * b.bounds.height();
    });

    QPainterPath exterior;
    QVector<const Ring*> coastlines;
    // Draw the outermost rings. A squeezed or coincident edge in a unioned path
    // may have land on both sides, even when the rest of its ring is a coastline.
    for (const auto& ring : candidates) {
        const bool inland = std::any_of(coastlines.cbegin(), coastlines.cend(), [&](const Ring* coast) {
            return coast->bounds.contains(ring.bounds)
                && coast->polygon.containsPoint(ring.sample, Qt::OddEvenFill);
        });
        if (inland)
            continue;
        coastlines.append(&ring);
        exterior.addPolygon(ring.polygon);
        exterior.closeSubpath();
    }
    return exterior;
}

QPainterPath landCoverage(const QVector<QPainterPath>& parts, int begin, int end)
{
    if (end - begin == 1)
        return parts.at(begin);
    const int middle = begin + (end - begin) / 2;
    return landCoverage(parts, begin, middle).united(landCoverage(parts, middle, end));
}

QPainterPath derivedCountryBorders(const QVector<QPainterPath>& parts, const QPainterPath& sourceBorders)
{
    const auto outline = exteriorBoundary(landCoverage(parts, 0, parts.size()));
    if (parts.size() == 1)
        return outline;

    QVector<QRectF> bounds;
    bounds.reserve(parts.size());
    for (const auto& part : parts)
        bounds.append(part.boundingRect());

    // Use nearly closed SVG outlines as coverage without changing how they are drawn.
    constexpr double probeDistance = .018;
    QPainterPath sourceArea;
    for (const auto& ring : sourceBorders.toSubpathPolygons())
        if (ring.size() >= 4 && QLineF(ring.first(), ring.last()).length() <= probeDistance)
            sourceArea.addPolygon(ring);
    const auto sourceBounds = sourceArea.boundingRect();

    const auto onLand = [&](const QPointF& point) {
        for (int i = 0; i < parts.size(); ++i)
            if (bounds.at(i).contains(point) && parts.at(i).contains(point))
                return true;
        return false;
    };

    // Misaligned subdivision polygons can leave hairline cracks in their union.
    // A derived border needs open space on at least one side of the segment.
    QPainterPath borders;
    for (const auto& ring : outline.toSubpathPolygons()) {
        bool drawing = false;
        for (int i = 1; i < ring.size(); ++i) {
            const auto start = ring.at(i - 1);
            const auto end = ring.at(i);
            const auto delta = end - start;
            const double length = std::hypot(delta.x(), delta.y());
            if (length == 0)
                continue;
            const auto midpoint = (start + end) * .5;
            const auto offset = QPointF(-delta.y(), delta.x()) * (probeDistance / length);
            const auto left = midpoint + offset;
            const auto right = midpoint - offset;
            const bool insideSource = sourceBounds.contains(left) && sourceBounds.contains(right)
                && sourceArea.contains(left) && sourceArea.contains(right);
            if (insideSource || (onLand(left) && onLand(right))) {
                drawing = false;
                continue;
            }
            if (!drawing)
                borders.moveTo(start);
            borders.lineTo(end);
            drawing = true;
        }
    }
    return borders;
}

void collectParentBoundaries(AtlasReader& atlas)
{
    auto& boundaries = *atlas.districts;
    QMap<QString, QPainterPath> children;
    QSet<QString> parentIds;
    for (const auto& entry : *atlas.hierarchy)
        parentIds.insert(entry.parent);

    // SVG groups arrive parent-first. Work upward so a parent's path consists only
    // of the distinct child areas whose geometry was stored in the SVG.
    for (auto id = atlas.order.crbegin(); id != atlas.order.crend(); ++id) {
        auto found = boundaries.find(*id);
        auto childPaths = children.take(*id);
        if (found == boundaries.end() && !childPaths.isEmpty()) {
            DistrictBoundary parent;
            parent.outline = childPaths.simplified();
            for (const auto& ring : parent.outline.toSubpathPolygons()) {
                if (ring.size() < 4)
                    continue;
                parent.rings.append({static_cast<size_t>(parent.points.size()),
                                     static_cast<size_t>(ring.size()), 1});
                for (const auto& point : ring)
                    parent.points.append(coordinates(point));
            }
            if (!parent.outline.isEmpty())
                found = boundaries.insert(*id, std::move(parent));
        }
        if (found == boundaries.end())
            continue;
        if (parentIds.contains(*id))
            found->exterior = exteriorBoundary(found->outline);
        const auto entry = atlas.hierarchy->constFind(*id);
        if (!entry->parent.isEmpty() && !entry->kind.startsWith(QStringLiteral("参考")))
            children[entry->parent].addPath(found->outline);
    }
}

bool isOverview(const DistrictMapArea& area)
{
    return area.kind == DistrictMapArea::Kind::Region || area.kind == DistrictMapArea::Kind::Province
        || area.id == QStringLiteral("The_Republic_State");
}

} // namespace

bool readDistrictAtlas(DistrictBasemap& basemap, QMap<QString, DistrictBoundary>& boundaries,
                       QMap<QString, DistrictHierarchyEntry>& hierarchy)
{
    QFile file(QStringLiteral(":/constitution/data/world_administrative_reference.svg"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const auto contents = file.readAll();
    AtlasReader reader{&basemap, &boundaries, &hierarchy, {}};
    if (!map_svg_read_document(contents.constData(), static_cast<size_t>(contents.size()),
                               visitAtlas, visitDistrict, &reader))
        return false;
    for (auto& part : basemap) {
        if (!part.land.isEmpty())
            part.borders.addPath(derivedCountryBorders(part.land, part.borders));
    }
    collectParentBoundaries(reader);
    return !basemap.isEmpty() && boundaries.contains(QStringLiteral("The_Republic_State"));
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
    globeTimer_.setTimerType(Qt::PreciseTimer);
    connect(&globeTimer_, &QTimer::timeout, this, [this] {
        if (!globe_ || campaignMillisecondsPerDay_ <= 0)
            return;
        const double elapsed = qMin(0.10, globeFrameTime_.restart() / 1000.0);
        const double targetContrast = qBound(0.24, campaignMillisecondsPerDay_ / 4200.0, 1.0);
        daylightContrast_ += (targetContrast - daylightContrast_) * -std::expm1(-elapsed / 0.35);
        if (!dragging_ && layer_ == Layer::Federal
            && (!lastMapInteraction_.isValid() || lastMapInteraction_.elapsed() > 2200))
            globe_->spin(elapsed * qMin(12.0, 36000.0 / campaignMillisecondsPerDay_));
        updateMap();
    });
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
    if (layer_ == layer && scope_.isEmpty())
        return;
    const auto previousBounds = viewBounds();
    const bool wasScoped = !scope_.isEmpty();
    layer_ = layer;
    scope_.clear();
    mapLayerDirty_ = true;
    hovered_.clear();
    if (wasScoped || (!globe_ && previousBounds != viewBounds()))
        resetView();
    else
        updateMap();
}

void DistrictMap::setGlobeEnabled(bool enabled)
{
    if (enabled == bool(globe_))
        return;
    mapLayerDirty_ = true;
    if (enabled) {
        globe_ = std::make_unique<MapGlobe>(*this);
        globe_->enableAcceleration([this](QPainter& painter, MapGlobeSurface* gpu) {
            paintMap(painter, gpu);
        });
    } else {
        globe_.reset();
    }
    resetView();
    updateGlobePlayback();
}

void DistrictMap::setBlackHoleSun(bool enabled)
{
    blackHoleSun_ = enabled;
    if (globe_)
        updateMap();
}

void DistrictMap::setCampaignClock(int day, double fraction, int millisecondsPerDay)
{
    const bool changed = day != campaignDay_ || fraction != campaignDayFraction_
        || millisecondsPerDay != campaignMillisecondsPerDay_;
    campaignDay_ = day;
    campaignDayFraction_ = fraction;
    campaignMillisecondsPerDay_ = millisecondsPerDay;
    campaignClockSync_.start();
    if (globe_ && changed)
        updateMap();
    updateGlobePlayback();
}

void DistrictMap::updateGlobePlayback()
{
    if (globe_ && isVisible() && campaignMillisecondsPerDay_ > 0) {
        const int interval = globe_->usesAcceleratedSurface() ? 16 : 50;
        if (!globeTimer_.isActive() || globeTimer_.interval() != interval) {
            globeFrameTime_.start();
            globeTimer_.start(interval);
        }
    } else {
        globeTimer_.stop();
    }
}

void DistrictMap::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    updateGlobePlayback();
}

void DistrictMap::hideEvent(QHideEvent* event)
{
    globeTimer_.stop();
    QWidget::hideEvent(event);
}

void DistrictMap::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (globe_)
        globe_->resizeSurface();
}

void DistrictMap::updateMap()
{
    if (globe_)
        globe_->update();
    else
        update();
}

QRectF DistrictMap::viewBounds() const
{
    return layer_ == Layer::Federal || layer_ == Layer::Reference
        ? QRectF(-180, -92, 360, 184) : QRectF(-24, -85, 72, 45);
}

void DistrictMap::resetView()
{
    if (globe_)
        globe_->reset();
    else {
        zoom_ = 1.0;
        center_ = viewBounds().center();
    }
    hovered_.clear();
    const auto scope = boundaries_.constFind(scope_);
    if (scope != boundaries_.cend())
        fitBounds(scope->outline.boundingRect());
    else
        updateMap();
}

MapTransform DistrictMap::mapTransform() const
{
    const auto bounds = viewBounds();
    return map_transform(width(), height(), bounds.width(), bounds.height(), coordinates(center_), zoom_);
}

std::optional<QPointF> DistrictMap::viewPosition(const QPointF& point) const
{
    if (globe_)
        return globe_->project(coordinates(point));
    return pixelPoint(map_project(mapTransform(), coordinates(point)));
}

void DistrictMap::moveCenter(const QPointF& point)
{
    if (globe_)
        globe_->centerOn(coordinates(point));
    else
        center_ = QPointF(qBound(-180.0, point.x(), 180.0), qBound(-90.0, point.y(), 90.0));
    updateMap();
}

void DistrictMap::setSelected(const QString& id)
{
    tileSceneDirty_ = tileSceneDirty_ || selected_ != id;
    selected_ = id;
    const auto selected = areaIndex_.constFind(id);
    if (selected != areaIndex_.cend()) {
        const auto& area = areas_[selected.value()];
        if (layerFor(area.kind) == layer_) {
            if (!scope_.isEmpty() && !within(id, scope_)) {
                scope_.clear();
                mapLayerDirty_ = true;
            }
            if (area.kind == DistrictMapArea::Kind::FederalGroup
                || area.kind == DistrictMapArea::Kind::FederalDistrict) {
                fitSelected();
            } else {
                const auto position = viewPosition(area.center);
                if (!position || !QRectF(rect()).adjusted(20, 20, -20, -20).contains(*position))
                    moveCenter(area.center);
            }
        }
    }
    updateMap();
}

void DistrictMap::showChildren(const QString& id, Layer layer)
{
    layer_ = layer;
    scope_ = id;
    mapLayerDirty_ = true;
    resetView();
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
    if (globe_) {
        globe_->fit(bounds);
        updateMap();
        return;
    }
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
    if (globe_) {
        globe_->zoomAt(factor, pixel);
        updateMap();
        return;
    }
    const auto anchor = pixelPoint(map_unproject(mapTransform(), coordinates(pixel)));
    zoom_ = qBound(0.8, zoom_ * factor, 65536.0);
    moveCenter(center_ + anchor - pixelPoint(map_unproject(mapTransform(), coordinates(pixel))));
}

void DistrictMap::zoomIn() { zoomAt(1.3, QRectF(rect()).center()); }
void DistrictMap::zoomOut() { zoomAt(1.0 / 1.3, QRectF(rect()).center()); }

const DistrictMapArea* DistrictMap::boundaryAt(const QPointF& pixel) const
{
    const auto transform = mapTransform();
    const auto hit = globe_ ? globe_->unproject(pixel)
        : std::optional<MapPoint>(map_unproject(transform, coordinates(pixel)));
    if (!hit)
        return nullptr;
    const auto location = *hit;
    const auto position = pixelPoint(location);
    using Kind = DistrictMapArea::Kind;
    constexpr double edgeHitPixels = 6;
    const double margin = globe_ ? qRadiansToDegrees(edgeHitPixels / globe_->radius())
                                 : edgeHitPixels / transform.scale;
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
    if (layer_ != Layer::Federal) {
        using Kind = DistrictMapArea::Kind;
        for (const auto& area : areas_) {
            const bool land = area.kind == Kind::Province || area.kind == Kind::City
                || area.kind == Kind::FederalDistrict || area.kind == Kind::Territory
                || (area.kind == Kind::Member && area.id != QStringLiteral("The_Republic_State"));
            if (!land)
                continue;
            const auto boundary = boundaries_.constFind(area.id);
            if (boundary != boundaries_.cend()) {
                scene.add(boundary->outline, MAP_ATLAS_LAND, MAP_ATLAS_NORMAL);
                scene.add(boundary->exterior.value_or(boundary->outline), MAP_ATLAS_COUNTRY_LINES, MAP_ATLAS_NORMAL);
            }
        }
    }
    if (layer_ <= Layer::Communes) {
        // Paint broad areas first so each finer fallback remains visible where the active layer has no geometry.
        for (int parent = static_cast<int>(Layer::Regions); parent < static_cast<int>(layer_); ++parent) {
            for (const auto& area : areas_) {
                if (layerFor(area.kind) != static_cast<Layer>(parent))
                    continue;
                const auto boundary = boundaries_.constFind(area.id);
                if (boundary != boundaries_.cend())
                    scene.add(boundary->outline, MAP_ATLAS_OVERVIEW, MAP_ATLAS_NORMAL, area.color);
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
                  area.color, boundary->schematic, boundary->exterior);
        if (layer_ == Layer::Local && area.kind == DistrictMapArea::Kind::Province)
            scene.add(boundary->outline, MAP_ATLAS_PROVINCE_LINES, MAP_ATLAS_NORMAL, 0, false, boundary->exterior);
        if (selected)
            active_ = &area;
        displayed.insert(area.id);
    }
    for (const auto& area : areas_) {
        const auto childLayer = layerFor(area.kind);
        if (static_cast<int>(childLayer) != static_cast<int>(layer_) + 1 || childLayer == Layer::Reference
            || (childLayer == Layer::Communes && scope_.isEmpty()) || !displayed.contains(area.parent))
            continue;
        const auto boundary = boundaries_.constFind(area.id);
        if (boundary != boundaries_.cend())
            scene.add(boundary->outline, MAP_ATLAS_CHILD_LINES, MAP_ATLAS_NORMAL, 0,
                      boundary->schematic, boundary->exterior);
    }

    const auto republic = boundaries_.constFind(QStringLiteral("The_Republic_State"));
    if (republic != boundaries_.cend() && layer_ != Layer::Reference)
        scene.add(republic->outline, MAP_ATLAS_SOVEREIGN_LINES, MAP_ATLAS_NORMAL, 0, false, republic->exterior);
    if (layer_ != Layer::Federal) {
        const auto rome = areaIndex_.constFind(QStringLiteral("Federal_Rome_District"));
        if (rome != areaIndex_.cend()) {
            const auto& area = areas_[*rome];
            scene.add(boundaries_.value(area.id).outline, MAP_ATLAS_DISTRICT, MAP_ATLAS_NORMAL, area.color);
        }
    }
    const auto snapshot = std::make_shared<const MapTileScene>(std::move(scene));
    if (globe_)
        globe_->setScene(snapshot, mapLayerDirty_);
    else
        tiles_->setScene(snapshot, mapLayerDirty_);
    tileSceneDirty_ = false;
    mapLayerDirty_ = false;
}

void DistrictMap::paintEvent(QPaintEvent*)
{
    if (globe_ && globe_->usesAcceleratedSurface())
        return;
    QPainter painter(this);
    paintMap(painter, nullptr);
}

void DistrictMap::paintMap(QPainter& painter, MapGlobeSurface* gpu)
{
    if (tileSceneDirty_ || mapLayerDirty_)
        rebuildTileScene();

    const auto map = mapTransform();
    if (globe_) {
        const double fraction = campaignMillisecondsPerDay_ > 0
            ? qMin(1.0, campaignDayFraction_ + campaignClockSync_.elapsed() / double(campaignMillisecondsPerDay_))
            : campaignDayFraction_;
        globe_->paint(painter, gpu, campaignDay_ + fraction, daylightContrast_, blackHoleSun_,
                      dragging_ || campaignMillisecondsPerDay_ > 0);
    } else {
        tiles_->paint(painter, rect(), map, devicePixelRatioF());
    }

    painter.setRenderHint(QPainter::Antialiasing);
    if (!globe_ && !dragging_ && !hovered_.isEmpty() && hovered_ != selected_) {
        const auto boundary = boundaries_.constFind(hovered_);
        if (boundary != boundaries_.cend()) {
            painter.setWorldTransform(QTransform(map.scale, 0, 0, map.scale, map.offset_x, map.offset_y));
            auto style = map_atlas_focus_style(MAP_ATLAS_HOVERED);
            const auto area = areaIndex_.constFind(hovered_);
            if (area != areaIndex_.cend() && isOverview(areas_[area.value()]))
                style.stroke_width = 0;
            paintAtlasPath(painter, boundary->outline, style, boundary->exterior);
            painter.resetTransform();
        }
    }

    if (active_ && (!globe_ || active_->kind != DistrictMapArea::Kind::FederalGroup)) {
        const auto marker = viewPosition(active_->center);
        if (marker && QRectF(rect()).contains(*marker)) {
            const auto position = *marker;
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
    if (globe_ ? globe_->waitingForTexture() : tiles_->waitingForTiles()) {
        painter.setPen(QColor(globe_ ? "#e5edf4" : "#4d6477"));
        painter.drawText(rect().adjusted(12, 8, -12, -9), Qt::AlignBottom | Qt::AlignLeft,
                         QStringLiteral("正在绘制地图…"));
    }
    painter.setPen(QColor("#a8b8c2"));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void DistrictMap::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(event);
    lastMapInteraction_.start();
    press_ = previous_ = event->pos();
    dragging_ = false;
    if (!hovered_.isEmpty()) {
        hovered_.clear();
        updateMap();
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
            updateMap();
        }
        return QWidget::mouseMoveEvent(event);
    }
    if (dragging_ || (event->pos() - press_).manhattanLength() >= QApplication::startDragDistance()) {
        dragging_ = true;
        setCursor(Qt::ClosedHandCursor);
        if (globe_) {
            globe_->rotate(event->pos() - previous_);
            updateMap();
        } else {
            const auto transform = mapTransform();
            moveCenter(center_ + pixelPoint(map_unproject(transform, coordinates(previous_)))
                               - pixelPoint(map_unproject(transform, coordinates(event->pos()))));
        }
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
    lastMapInteraction_.start();
    if (dragging_) {
        dragging_ = false;
        return;
    }
    if (const auto* area = boundaryAt(event->pos()))
        select_(area->id);
}

void DistrictMap::wheelEvent(QWheelEvent* event)
{
    lastMapInteraction_.start();
    const double steps = event->angleDelta().y() != 0 ? event->angleDelta().y() / 120.0
                                                      : event->pixelDelta().y() / 60.0;
    zoomAt(std::pow(1.3, steps), event->position());
    event->accept();
}

bool DistrictMap::event(QEvent* event)
{
    if (event->type() == QEvent::Leave && !hovered_.isEmpty()) {
        hovered_.clear();
        updateMap();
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
