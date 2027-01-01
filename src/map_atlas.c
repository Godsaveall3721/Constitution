#include "map_atlas.h"

#include <string.h>

static int intersects(MapBounds a, MapBounds b)
{
    return a.left <= b.right && a.right >= b.left && a.top <= b.bottom && a.bottom >= b.top;
}

static MapAtlasStyle base_style(const MapAtlasFeature *feature)
{
    if (feature->role == MAP_ATLAS_LAND)
        return (MapAtlasStyle){0xfff4f2e9u, 0, 0, 0};
    if (feature->role == MAP_ATLAS_ADMIN1_LINES)
        return (MapAtlasStyle){0, 0xa5aab6b9u, 0.48, 0};
    if (feature->role == MAP_ATLAS_COUNTRY_LINES)
        return (MapAtlasStyle){0, 0xffa4b1b5u, 0.65, 0};
    if (feature->role == MAP_ATLAS_OVERVIEW) {
        /* A same-colour hairline covers subpixel gaps between merged source pieces. */
        const int opaque = (feature->color >> 24) == 255;
        return (MapAtlasStyle){feature->color, opaque ? feature->color : 0, opaque ? .95 : 0, 0};
    }
    if (feature->role == MAP_ATLAS_CHILD_LINES)
        return (MapAtlasStyle){0, feature->schematic ? 0x52776990u : 0x805c707cu, .48, feature->schematic};
    if (feature->role == MAP_ATLAS_PROVINCE_LINES)
        return (MapAtlasStyle){0, 0xbe435a66u, .80, 0};
    if (feature->role == MAP_ATLAS_SOVEREIGN_LINES)
        return (MapAtlasStyle){0, 0xd44b6272u, .85, 0};
    if (feature->schematic)
        return (MapAtlasStyle){feature->color, 0xff7a6985u, 0.95, 1};
    return (MapAtlasStyle){feature->color, 0xc0586e78u, 0.65, 0};
}

MapAtlasStyle map_atlas_focus_style(MapAtlasFocus focus)
{
    if (focus == MAP_ATLAS_SELECTED)
        return (MapAtlasStyle){0x35f0bd62u, 0xff9a610du, 1.7, 1};
    if (focus == MAP_ATLAS_HOVERED)
        return (MapAtlasStyle){0x269ab6deu, 0xff234b76u, 1.65, 0};
    return (MapAtlasStyle){0};
}

static void mask_extreme(const uint8_t *source, uint8_t *target, size_t width, size_t height,
                         size_t stride, int maximum)
{
    memset(target, 0, height * stride);
    for (size_t y = 1; y + 1 < height; ++y) {
        for (size_t x = 1; x + 1 < width; ++x) {
            uint8_t value = source[y * stride + x];
            for (size_t row = y - 1; row <= y + 1; ++row) {
                for (size_t column = x - 1; column <= x + 1; ++column) {
                    const uint8_t next = source[row * stride + column];
                    if (maximum ? next > value : next < value)
                        value = next;
                }
            }
            target[y * stride + x] = value;
        }
    }
}

void map_atlas_outline_mask(const uint8_t *land, uint8_t *expanded, uint8_t *closed, uint8_t *outline,
                            size_t width, size_t height, size_t stride)
{
    mask_extreme(land, expanded, width, height, stride, 1);
    mask_extreme(expanded, closed, width, height, stride, 0);
    memset(outline, 0, height * stride);
    for (size_t y = 1; y + 1 < height; ++y) {
        for (size_t x = 1; x + 1 < width; ++x) {
            const size_t i = y * stride + x;
            const uint8_t sides[] = {closed[i - 1], closed[i + 1], closed[i - stride], closed[i + stride]};
            int strength = 0;
            for (size_t j = 0; j < sizeof(sides); ++j) {
                const int delta = (int)closed[i] - sides[j];
                const int difference = delta < 0 ? -delta : delta;
                if (difference > strength)
                    strength = difference;
            }
            outline[i] = (uint8_t)(strength / 2);
        }
    }
}

void map_atlas_render(const MapAtlasFeature *features, size_t count, MapBounds viewport,
                      MapAtlasDrawPath draw, void *user)
{
    for (MapAtlasRole role = MAP_ATLAS_LAND; role <= MAP_ATLAS_DISTRICT; ++role) {
        for (size_t i = 0; i < count; ++i) {
            const MapAtlasFeature *feature = &features[i];
            if (feature->role == role && feature->visible && intersects(feature->bounds, viewport))
                draw(i, base_style(feature), user);
        }
    }
    for (MapAtlasFocus focus = MAP_ATLAS_HOVERED; focus <= MAP_ATLAS_SELECTED; ++focus) {
        const MapAtlasStyle emphasis = map_atlas_focus_style(focus);
        for (size_t i = 0; i < count; ++i) {
            const MapAtlasFeature *feature = &features[i];
            if (feature->focus == focus && feature->visible && intersects(feature->bounds, viewport)) {
                const MapAtlasStyle style = feature->role == MAP_ATLAS_OVERVIEW
                    ? (MapAtlasStyle){emphasis.fill, 0, 0, 0} : emphasis;
                draw(i, style, user);
            }
        }
    }
    for (MapAtlasRole role = MAP_ATLAS_CHILD_LINES; role <= MAP_ATLAS_SOVEREIGN_LINES; ++role) {
        for (size_t i = 0; i < count; ++i) {
            const MapAtlasFeature *feature = &features[i];
            if (feature->role == role && feature->visible && intersects(feature->bounds, viewport))
                draw(i, base_style(feature), user);
        }
    }
}

double map_atlas_edge_distance(const MapPoint *points, const MapRing *rings, size_t count,
                               MapPoint query, double maximum_squared)
{
    double closest = maximum_squared;
    for (size_t i = 0; i < count; ++i) {
        const MapPoint *ring = points + rings[i].first;
        if (rings[i].count < 2)
            continue;
        for (size_t current = 0, prior = rings[i].count - 1; current < rings[i].count; prior = current++) {
            const MapPoint a = ring[prior], b = ring[current];
            const double dx = b.x - a.x, dy = b.y - a.y;
            const double length = dx * dx + dy * dy;
            const double position = length ? ((query.x - a.x) * dx + (query.y - a.y) * dy) / length : 0;
            const double ratio = position < 0 ? 0 : (position > 1 ? 1 : position);
            const MapPoint on_line = {a.x + ratio * dx, a.y + ratio * dy};
            const double distance = map_distance_squared(query, on_line);
            if (distance < closest)
                closest = distance;
        }
    }
    return closest;
}
