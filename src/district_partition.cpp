#include "district_partition.h"

#include <QPolygonF>
#include <QRegularExpression>

#include <algorithm>
#include <limits>
#include <utility>

namespace {

const auto republic = QStringLiteral("The_Republic_State");
const auto cityKind = QStringLiteral("广域市");
const auto provinceKind = QStringLiteral("省");
const auto regionKind = QStringLiteral("大区");
const auto subdistrictKind = QStringLiteral("省区");
const auto communeKind = QStringLiteral("公社");
const auto sourceReference = QStringLiteral("按上级范围内的完整源图地块分配的设定范围。");

bool hasArea(const QPainterPath& polygon)
{
    const auto bounds = polygon.boundingRect();
    return !polygon.isEmpty() && bounds.width() > 1e-8 && bounds.height() > 1e-8;
}

void setOutline(DistrictBoundary& boundary, const QPainterPath& area)
{
    boundary.outline = area.fillRule() == Qt::OddEvenFill ? area : area.simplified();
    boundary.points.clear();
    boundary.rings.clear();
    for (const auto& ring : boundary.outline.toSubpathPolygons()) {
        const int size = ring.size() > 1 && ring.first() == ring.last() ? ring.size() - 1 : ring.size();
        if (size < 3)
            continue;
        boundary.rings.append({static_cast<size_t>(boundary.points.size()), static_cast<size_t>(size), 1});
        for (int i = 0; i < size; ++i)
            boundary.points.append({ring[i].x(), ring[i].y()});
    }
}

double pieceDistance(const QPainterPath& area, QPointF point)
{
    if (area.contains(point))
        return 0;
    const auto center = area.boundingRect().center();
    return map_distance_squared({center.x(), center.y()}, {point.x(), point.y()});
}

bool statutoryMapKind(const QString& kind)
{
    return kind == regionKind || kind == cityKind || kind == provinceKind
        || kind == subdistrictKind || kind == communeKind;
}

void useSourcePieces(const DistrictBoundary& parent, const QPainterPath& remainder,
                     QStringList missing, const QMap<QString, QPointF>& positions,
                     QMap<QString, DistrictBoundary>& boundaries)
{
    if (missing.isEmpty() || !hasArea(remainder))
        return;

    // A sole child can be represented by the remaining valid area. With multiple
    // children, wait for distinct source pieces rather than cutting through one.
    if (missing.size() == 1) {
        auto& child = boundaries[missing.first()];
        setOutline(child, remainder);
        child.sourcePieces = parent.sourcePieces;
        child.reference = sourceReference;
        return;
    }

    QVector<QPainterPath> pieces;
    auto remaining = remainder;
    for (const auto& path : parent.sourcePieces) {
        if (!path.boundingRect().intersects(remaining.boundingRect()))
            continue;
        const auto part = remaining.intersected(path);
        if (hasArea(part)) {
            pieces.append(part);
            remaining = remaining.subtracted(part);
        }
    }
    if (pieces.size() < missing.size())
        return;

    static const QRegularExpression numbered(QStringLiteral("(?:^|_)\\d+(?:_|$)"));
    const auto priority = [&](const QString& id) {
        if (positions.contains(id))
            return 0;
        return numbered.match(id).hasMatch() ? 2 : 1;
    };
    std::stable_sort(missing.begin(), missing.end(), [&](const QString& a, const QString& b) {
        return priority(a) < priority(b);
    });
    const auto boundsArea = [](const QPainterPath& shape) {
        const auto extent = shape.boundingRect();
        return extent.width() * extent.height();
    };
    std::sort(pieces.begin(), pieces.end(), [&](const QPainterPath& a, const QPainterPath& b) {
        return boundsArea(a) > boundsArea(b);
    });

    QVector<QPointF> seats;
    for (const auto& id : missing) {
        qsizetype chosen = 0;
        const auto requested = positions.constFind(id);
        if (requested != positions.cend()) {
            double nearest = std::numeric_limits<double>::infinity();
            for (qsizetype i = 0; i < pieces.size(); ++i) {
                const double distance = pieceDistance(pieces[i], requested.value());
                if (distance < nearest) {
                    chosen = i;
                    nearest = distance;
                }
            }
        }
        auto& child = boundaries[id];
        auto piece = pieces.takeAt(chosen);
        seats.append(piece.boundingRect().center());
        child.sourcePieces = {piece};
        child.reference = sourceReference;
        setOutline(child, piece);
    }

    for (const auto& piece : pieces) {
        const auto center = piece.boundingRect().center();
        qsizetype closest = 0;
        double nearest = std::numeric_limits<double>::infinity();
        for (qsizetype i = 0; i < seats.size(); ++i) {
            const auto& child = boundaries[missing[i]];
            const auto neighbours = child.outline.boundingRect().adjusted(-.015, -.015, .015, .015);
            const double distance = map_distance_squared({center.x(), center.y()}, {seats[i].x(), seats[i].y()});
            // Preserve local groupings within the real polygon mesh.
            const double rank = neighbours.intersects(piece.boundingRect()) ? distance : distance + 10000;
            if (rank < nearest) {
                nearest = rank;
                closest = i;
            }
        }
        auto& child = boundaries[missing[closest]];
        child.sourcePieces.append(piece);
        setOutline(child, child.outline.united(piece));
    }
}

bool divideParent(const DistrictBoundary& area, const QStringList& children, bool requireMapped,
                  const QMap<QString, QPointF>& positions, QMap<QString, DistrictBoundary>& boundaries)
{
    QStringList missing;
    auto remaining = area.outline;
    for (const auto& id : children) {
        auto it = boundaries.find(id);
        if (it == boundaries.end() || !hasArea(it->outline)) {
            missing.append(id);
            continue;
        }
        const auto part = it->outline.intersected(remaining);
        if (!hasArea(part)) {
            boundaries.erase(it);
            missing.append(id);
            continue;
        }
        if (it->sourcePieces.isEmpty())
            it->sourcePieces = area.sourcePieces;
        setOutline(*it, part);
        remaining = remaining.subtracted(part);
    }
    if (requireMapped)
        return missing.isEmpty();

    useSourcePieces(area, remaining, missing, positions, boundaries);
    return true;
}

void colorAdjacentAreas(const QMap<QString, DistrictHierarchyEntry>& hierarchy,
                        QMap<QString, DistrictBoundary>& boundaries)
{
    // Stable shuffle per ID. Expanded extents also catch neighbours separated by
    // small gaps in the source atlas, or drawn in separate regional scopes.
    struct Coloured { QRectF extent; int hue; };
    QMap<int, QVector<Coloured>> levels;
    for (auto it = boundaries.begin(); it != boundaries.end(); ++it) {
        const auto kind = hierarchy.value(it.key()).kind;
        const int level = kind == provinceKind || kind == cityKind ? 0 : kind == subdistrictKind ? 1
            : kind == communeKind ? 2 : -1;
        if (level < 0 || it->outline.isEmpty())
            continue;
        const auto rect = it->outline.boundingRect().adjusted(-.02, -.02, .02, .02);
        auto& known = levels[level];
        const auto start = static_cast<int>(qHash(it.key(), 0) % 360);
        int hue = start;
        int bestSpacing = -1;
        for (int step = 0; step < 360; ++step) {
            const int candidate = (start + step * 137) % 360;
            int spacing = 180;
            for (const auto& neighbour : known) {
                if (!rect.intersects(neighbour.extent))
                    continue;
                const int separation = qAbs(candidate - neighbour.hue);
                spacing = qMin(spacing, qMin(separation, 360 - separation));
            }
            if (spacing > bestSpacing) {
                hue = candidate;
                bestSpacing = spacing;
            }
            if (spacing >= 34)
                break;
        }
        const bool city = kind == cityKind;
        it->fill = QColor::fromHsl(hue, city ? 132 : 104, city ? 143 : 198);
        known.append({rect, hue});
    }
}

} // namespace

bool completeRepublicMap(QMap<QString, DistrictBoundary>& boundaries,
                         const QMap<QString, DistrictHierarchyEntry>& hierarchy,
                         const QMap<QString, QPointF>& positions)
{
    QMap<QString, QStringList> children;
    for (auto it = hierarchy.cbegin(); it != hierarchy.cend(); ++it) {
        if (!statutoryMapKind(it->kind))
            continue;
        auto& list = children[it->parent];
        // A metropolitan footprint takes priority over its surrounding province.
        if (it->kind == cityKind)
            list.prepend(it.key());
        else
            list.append(it.key());
    }

    auto state = boundaries.find(republic);
    if (state == boundaries.end())
        return false;
    setOutline(*state, state->outline);

    QStringList pending = children.value(republic);
    if (pending.isEmpty())
        return false;
    for (const auto& id : pending) {
        auto boundary = boundaries.find(id);
        if (boundary == boundaries.end() || !boundary->completeChildCoverage)
            return false;
        setOutline(*boundary, boundary->outline);
    }
    for (qsizetype i = 0; i < pending.size(); ++i) {
        const auto parent = pending.at(i);
        const auto area = boundaries.value(parent);
        const auto descendants = children.value(parent);
        if (descendants.isEmpty() || area.outline.isEmpty())
            continue;
        const bool requireMapped = hierarchy.value(parent).kind == regionKind;
        if (!divideParent(area, descendants, requireMapped, positions, boundaries)) {
            qWarning("Incomplete Republic source partition: %s", qPrintable(parent));
            return false;
        }
        pending.append(descendants);
    }
    colorAdjacentAreas(hierarchy, boundaries);
    return true;
}
