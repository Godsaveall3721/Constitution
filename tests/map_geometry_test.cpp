#include "map_geometry.h"
#include "map_atlas.h"
#include "map_svg.h"

#include <cmath>
#include <cstdio>
#include <cstring>

struct SvgLog {
    int paths;
    int districts;
};

static int visit_svg(const MapSvgNode *node, const MapSvgShape *shape, void *user)
{
    auto* log = static_cast<SvgLog*>(user);
    ++log->paths;
    return strcmp(node->id, "unit") == 0 && strcmp(node->parent->id, "Commune") == 0
        && strcmp(node->district, "Commune") == 0 && node->layer == MAP_SVG_DISTRICT
        && strcmp(node->source, "gbOpen") == 0
        && shape->ring_count == 2 && shape->rings[0].closed && !shape->rings[1].closed
        && shape->rings[0].count > 4
        && map_distance_squared(shape->points[0], MapPoint{-160, -145}) < .00001;
}

static int visit_district(const char *id, const char *parent, const char *kind, const char *label, void *user)
{
    auto* log = static_cast<SvgLog*>(user);
    ++log->districts;
    if (log->districts == 1)
        return strcmp(id, "Union") == 0 && !*parent && strcmp(kind, "federal") == 0;
    return strcmp(id, "Commune") == 0 && strcmp(parent, "Union") == 0
        && strcmp(kind, "local") == 0 && strcmp(label, "测试公社") == 0;
}

static int visit_paint(const MapSvgNode *node, const MapSvgShape *shape, void *user)
{
    auto* seen = static_cast<int*>(user);
    ++*seen;
    if (shape->ring_count != 1)
        return 0;
    if (*seen == 1)
        return strcmp(node->id, "outline") == 0 && node->layer == MAP_SVG_OUTLINE;
    if (*seen == 2)
        return strcmp(node->id, "visible") == 0 && node->layer == MAP_SVG_SUBDIVISION;
    return strcmp(node->id, "land") == 0 && node->layer == MAP_SVG_LAND;
}

struct DrawLog {
    size_t count;
    size_t order[9];
};

static void log_path(size_t feature, MapAtlasStyle style, void *user)
{
    auto* log = static_cast<DrawLog*>(user);
    if (style.fill || style.stroke)
        log->order[log->count++] = feature;
}

int main(void)
{
    const MapPoint center = {12.5, -42.0};
    const MapTransform view = map_transform(424, 224, 100, 50, center, 2);
    const MapPoint center_pixel = map_project(view, center);
    const MapPoint probe = {10.0, -41.5};
    const MapPoint round_trip = map_unproject(view, map_project(view, probe));
    const MapPoint ring[] = {{0, 0}, {4, 0}, {4, 4}, {2, 2}, {0, 4}, {0, 0}};
    if (view.scale != 8.0 || center_pixel.x != 212.0 || center_pixel.y != 112.0
        || map_distance_squared(round_trip, probe) > 0.00000001
        || !map_ring_contains(ring, 6, MapPoint{1, 1})
        || map_ring_contains(ring, 6, MapPoint{2, 3})
        || map_ring_contains(ring, 2, MapPoint{1, 1})) {
        fputs("Map projection or polygon hit test failed.\n", stderr);
        return 1;
    }
    const MapPoint equator = map_reference_project(20, 0);
    if (equator.x != 10 || equator.y != 0) {
        fputs("Source projection failed.\n", stderr);
        return 1;
    }
    const MapPoint pacific{184.0, -13.2}; // West of the date line, east of the atlas seam.
    const MapPoint source = map_reference_project(pacific.x, pacific.y);
    const auto globe = map_globe_projection({171.0, 12.0});
    MapPoint disc;
    MapPoint geographic;
    if (map_distance_squared(map_reference_unproject(source), pacific) > 1e-10
        || !map_globe_project(globe, {-176.0, -13.2}, &disc)
        || !map_globe_unproject(globe, disc, &geographic)
        || map_distance_squared(geographic, pacific) > 1e-10
        || map_globe_project(globe, {-9.0, -12.0}, &disc)
        || map_globe_unproject(globe, {1.01, 0}, &geographic)) {
        fputs("Globe projection failed to wrap longitude or clip the back hemisphere.\n", stderr);
        return 1;
    }
    const MapPoint sun{0, 0};
    const auto fromWest = map_globe_direction(map_globe_projection({-45, 0}), sun);
    const auto fromEast = map_globe_direction(map_globe_projection({45, 0}), sun);
    const auto fromFarSide = map_globe_direction(map_globe_projection({130, 45}), sun);
    if (fromWest.x < 0.7 || fromEast.x > -0.7 || fromWest.depth < 0.7 || fromEast.depth < 0.7
        || fromFarSide.depth >= 0 || fromFarSide.y >= 0) {
        fputs("The fixed light direction did not follow the globe view.\n", stderr);
        return 1;
    }
    const auto noonPoint = map_solar_position(80, 360);
    const auto fixedView = map_globe_projection(noonPoint);
    const auto noon = map_globe_direction(fixedView, noonPoint);
    const auto afternoon = map_globe_direction(fixedView, map_solar_position(80.25, 360));
    const auto midnight = map_globe_direction(fixedView, map_solar_position(80.5, 360));
    const auto beforeDayEnd = map_globe_direction(fixedView, map_solar_position(80.999999, 360));
    const auto nextDay = map_globe_direction(fixedView, map_solar_position(81, 360));
    if (noon.depth < 0.99 || afternoon.x > -0.99 || midnight.depth > -0.99
        || std::abs(beforeDayEnd.x - nextDay.x) > 1e-5 || std::abs(beforeDayEnd.y - nextDay.y) > 1e-5) {
        fputs("Solar motion did not alternate day and night continuously across the calendar boundary.\n", stderr);
        return 1;
    }
    MapPoint foreground;
    MapPoint background;
    if (!map_solar_project({0.8, 0, 0.6}, &foreground) || foreground.x <= 1
        || !map_solar_project({0.8, 0, -0.6}, &background) || background.x >= 1
        || map_solar_project(noon, &foreground)) {
        fputs("Sun placement put a near-side light behind the planet or in the camera view at noon.\n", stderr);
        return 1;
    }
    MapSvgShape shape;
    const int loaded = map_svg_read_path("M0 0H10v10H0z m2,2 6e0 0v6h-6z", &shape);
    const int correct = loaded && shape.ring_count == 2 && shape.point_count == 8
        && map_area_contains(shape.points, shape.rings, shape.ring_count, MapPoint{1, 1})
        && !map_area_contains(shape.points, shape.rings, shape.ring_count, MapPoint{3, 3})
        && !map_area_contains(shape.points, shape.rings, shape.ring_count, MapPoint{11, 10});
    map_svg_free_shape(&shape);
    if (!correct || map_svg_read_path("M0 0 L2 0 L0 2 M3 3", &shape)) {
        map_svg_free_shape(&shape);
        fputs("SVG outline decoding or cutout detection failed.\n", stderr);
        return 1;
    }
    const char svg[] = "<svg viewBox='0 0 360 300' xmlns:inkscape='http://www.inkscape.org/namespaces/inkscape'>"
        "<defs><path d='ignored'/></defs>"
        "<g id='Union' data-map-kind='federal' data-map-layer='atlas-units' transform='translate(20,5)'>"
        "<g data-source='gbOpen'><g id='Commune' data-map-kind='local' inkscape:label='测试公社' style='display:none'>"
        "<path id='unit' fill='none' "
        "d='M0 0 C1 5 3 5 4 0 s2 -3 4 0 q3 4 5 2 t4 2 A2 1 0 0 1 19 4 L0 4Z m0 5h2'/>"
        "</g></g><g data-map-layer='ignore'><path d='ignored'/></g></g>"
        "<g style='stroke:none; fill:none'><path d='M0 0H10V10Z'/>"
        "<path fill='inherit' stroke='inherit' d='M0 0H10V10Z'/></g>"
        "<g display='none'><path d='ignored'/></g></svg>";
    SvgLog seen{};
    if (!map_svg_read_document(svg, sizeof(svg) - 1, visit_svg, visit_district, &seen)
        || seen.paths != 1 || seen.districts != 2) {
        fputs("C document reader failed to load a transformed path or nested district.\n", stderr);
        return 1;
    }
    const char styled[] = "<svg><g fill='none' stroke='none' data-map-country='EX'>"
        "<path id='outline' style='stroke: blue' d='M0 0H3V3Z'/>"
        "<path id='visible' data-map-layer='subdivision' data-map-country='OTHER' style='fill: none; fill: red' d='M0 0H4V4Z'/>"
        "<path id='hidden' fill='red' style='fill:none;stroke:none' d='M0 0H4V4Z'/>"
        "<path id='land' data-map-layer='land' class='land' d='M0 0H4V4Z'/>"
        "</g></svg>";
    int visible_paths = 0;
    if (!map_svg_read_document(styled, sizeof(styled) - 1, visit_paint, nullptr, &visible_paths)
        || visible_paths != 3) {
        fputs("C document reader failed to honor inherited paint or skip invisible paths.\n", stderr);
        return 1;
    }
    const uint32_t scheme = map_atlas_block_color("commune-west", 5);
    if ((scheme >> 24) != 255 || scheme != map_atlas_block_color("commune-west", 5)
        || scheme == map_atlas_block_color("commune-east", 5)
        || scheme == map_atlas_block_color("commune-west", 3)) {
        fputs("Expected a stable opaque color from the block ID and hierarchy depth.\n", stderr);
        return 1;
    }
    const MapBounds visible = {-1, -1, 5, 5};
    const MapAtlasFeature features[] = {
        {visible, MAP_ATLAS_DISTRICT, MAP_ATLAS_SELECTED, 0xffeeddccu, 1, 1},
        {visible, MAP_ATLAS_COUNTRY_LINES, MAP_ATLAS_NORMAL, 0, 1, 0},
        {visible, MAP_ATLAS_LAND, MAP_ATLAS_NORMAL, 0, 1, 0},
        {visible, MAP_ATLAS_AGGREGATE, MAP_ATLAS_SELECTED, 0, 1, 0},
        {{9, 9, 11, 11}, MAP_ATLAS_DISTRICT, MAP_ATLAS_NORMAL, 0xffeeddccu, 1, 0},
        {visible, MAP_ATLAS_ADMIN1_LINES, MAP_ATLAS_NORMAL, 0, 1, 0},
        {visible, MAP_ATLAS_CHILD_LINES, MAP_ATLAS_NORMAL, 0, 1, 1},
        {visible, MAP_ATLAS_SOVEREIGN_LINES, MAP_ATLAS_NORMAL, 0, 1, 0},
        {visible, MAP_ATLAS_PROVINCE_LINES, MAP_ATLAS_NORMAL, 0, 1, 0}
    };
    DrawLog log{};
    const size_t expected[] = {2, 5, 1, 0, 7, 0, 3, 6, 8};
    const MapRing test_ring = {0, 6, 1};
    map_atlas_render(features, sizeof(features) / sizeof(features[0]), visible, log_path, &log);
    if (log.count != sizeof(expected) / sizeof(expected[0])
        || memcmp(log.order, expected, sizeof(expected)) != 0
        || map_atlas_edge_distance(ring, &test_ring, 1, MapPoint{2, -1}, 10) != 1) {
        fputs("Atlas layer order, clipping or boundary hit distance failed.\n", stderr);
        return 1;
    }
    return 0;
}
