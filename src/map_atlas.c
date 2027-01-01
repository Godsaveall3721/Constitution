#include "map_atlas.h"

static int intersects(MapBounds a, MapBounds b)
{
    return a.left <= b.right && a.right >= b.left && a.top <= b.bottom && a.bottom >= b.top;
}

static uint32_t color_channel(uint32_t hue, uint32_t offset, uint32_t low, uint32_t high)
{
    const int phase = (int)((hue + offset) % 1536u);
    int ramp = phase < 1024 - phase ? phase : 1024 - phase;
    if (ramp < 0)
        ramp = 0;
    if (ramp > 256)
        ramp = 256;
    return high - (high - low) * (uint32_t)ramp / 256u;
}

uint32_t map_atlas_block_color(const char *id, unsigned depth)
{
    uint32_t hash = 2166136261u;
    for (const unsigned char *ch = (const unsigned char *)id; *ch; ++ch)
        hash = (hash ^ *ch) * 16777619u;
    const uint32_t hue = hash % 1536u;
    const uint32_t high = 219u + ((hash >> 20) % 25u);
    const uint32_t low = 158u + ((hash >> 12) % 24u) - (depth < 8 ? depth : 8) * 3u;
    return 0xff000000u
        | (color_channel(hue, 1280u, low, high) << 16)
        | (color_channel(hue, 768u, low, high) << 8)
        | color_channel(hue, 256u, low, high);
}

static MapAtlasStyle base_style(const MapAtlasFeature *feature)
{
    if (feature->role == MAP_ATLAS_LAND)
        return (MapAtlasStyle){0xfff4f2e9u, 0, 0, 0};
    if (feature->role == MAP_ATLAS_ADMIN1_LINES)
        return (MapAtlasStyle){0, 0xa5aab6b9u, 0.48, 0};
    if (feature->role == MAP_ATLAS_COUNTRY_LINES)
        return (MapAtlasStyle){0, 0xffa4b1b5u, 0.65, 0};
    if (feature->role == MAP_ATLAS_OVERVIEW)
        return (MapAtlasStyle){feature->color, 0, 0, 0};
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
