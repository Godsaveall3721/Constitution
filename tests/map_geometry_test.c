#include "map_geometry.h"
#include "map_atlas.h"
#include "map_svg.h"

#include <stdio.h>
#include <string.h>

struct SvgLog {
    int paths;
    int districts;
};

static int visit_svg(const MapSvgNode *node, const MapSvgShape *shape, void *user)
{
    struct SvgLog *log = user;
    ++log->paths;
    return strcmp(node->id, "unit") == 0 && strcmp(node->parent->id, "country") == 0
        && strcmp(node->country, "EX") == 0 && strcmp(node->areas, "Region Province") == 0
        && node->recompose_country_border
        && strcmp(node->district, "Commune") == 0 && node->layer == MAP_SVG_SUBDIVISION
        && shape->ring_count == 2 && shape->rings[0].closed && !shape->rings[1].closed
        && shape->rings[0].count > 4
        && map_distance_squared(shape->points[0], (MapPoint){-160, -145}) < .00001;
}

static int visit_district(const char *id, const char *parent, const char *kind, void *user)
{
    struct SvgLog *log = user;
    ++log->districts;
    if (log->districts == 1)
        return strcmp(id, "Union") == 0 && !*parent && strcmp(kind, "federal") == 0;
    return strcmp(id, "Commune") == 0 && strcmp(parent, "Union") == 0 && strcmp(kind, "local") == 0;
}

static int visit_paint(const MapSvgNode *node, const MapSvgShape *shape, void *user)
{
    int *seen = user;
    ++*seen;
    if (shape->ring_count != 1)
        return 0;
    if (*seen == 1)
        return strcmp(node->id, "outline") == 0 && node->layer == MAP_SVG_OUTLINE && node->recompose_country_border;
    return strcmp(node->id, "visible") == 0 && node->layer == MAP_SVG_SUBDIVISION && !node->recompose_country_border;
}

struct DrawLog {
    size_t count;
    size_t order[9];
};

static void log_path(size_t feature, MapAtlasStyle style, void *user)
{
    struct DrawLog *log = user;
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
        || !map_ring_contains(ring, 6, (MapPoint){1, 1})
        || map_ring_contains(ring, 6, (MapPoint){2, 3})
        || map_ring_contains(ring, 2, (MapPoint){1, 1})) {
        fputs("Map projection or polygon hit test failed.\n", stderr);
        return 1;
    }
    const MapPoint equator = map_reference_project(20, 0);
    if (equator.x != 10 || equator.y != 0) {
        fputs("Source projection failed.\n", stderr);
        return 1;
    }
    MapSvgShape shape;
    const int loaded = map_svg_read_path("M0 0H10v10H0z m2,2 6e0 0v6h-6z", &shape);
    const int correct = loaded && shape.ring_count == 2 && shape.point_count == 8
        && map_area_contains(shape.points, shape.rings, shape.ring_count, (MapPoint){1, 1})
        && !map_area_contains(shape.points, shape.rings, shape.ring_count, (MapPoint){3, 3})
        && !map_area_contains(shape.points, shape.rings, shape.ring_count, (MapPoint){11, 10});
    map_svg_free_shape(&shape);
    if (!correct || map_svg_read_path("M0 0 L2 0 L0 2 M3 3", &shape)) {
        map_svg_free_shape(&shape);
        fputs("SVG outline decoding or cutout detection failed.\n", stderr);
        return 1;
    }
    const char svg[] = "<svg viewBox='0 0 360 300'><defs><path d='ignored'/></defs>"
        "<g id='country' data-map-country='EX' data-map-border='recompose' data-map-level='subdivision' data-map-areas='Region Province' "
        "transform='translate(20,5)'><path id='unit' data-map-district='Commune' "
        "d='M0 0 C1 5 3 5 4 0 s2 -3 4 0 q3 4 5 2 t4 2 A2 1 0 0 1 19 4 L0 4Z m0 5h2'/>"
        "</g><g style=' stroke: none; fill : none '>"
        "<path id='duplicate' d='M0 0H10V10Z'/>"
        "<path id='inherited' fill='inherit' stroke='inherit' d='M0 0H10V10Z'/>"
        "</g><g display='none'><path d='ignored'/></g>"
        "<metadata xmlns:fu='urn:test'><fu:district id='Union' kind='federal'>"
        "<fu:district id='Commune' kind='local'/></fu:district></metadata></svg>";
    struct SvgLog seen = {0, 0};
    if (!map_svg_read_document(svg, sizeof(svg) - 1, visit_svg, visit_district, &seen)
        || seen.paths != 1 || seen.districts != 2) {
        fputs("C document reader failed to load a transformed path or nested district.\n", stderr);
        return 1;
    }
    const char styled[] = "<svg><g fill='none' stroke='none' data-map-level='subdivision' data-map-country='EX' data-map-border='recompose'>"
        "<path id='outline' style='stroke: blue' d='M0 0H3V3Z'/>"
        "<path id='visible' data-map-country='OTHER' style='fill: none; fill: red' d='M0 0H4V4Z'/>"
        "<path id='hidden' fill='red' style='fill:none;stroke:none' d='M0 0H4V4Z'/>"
        "</g></svg>";
    int visible_paths = 0;
    if (!map_svg_read_document(styled, sizeof(styled) - 1, visit_paint, NULL, &visible_paths)
        || visible_paths != 2) {
        fputs("C document reader failed to honor inherited paint or skip invisible paths.\n", stderr);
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
    struct DrawLog log = {0, {0}};
    const size_t expected[] = {2, 5, 1, 0, 0, 3, 6, 8, 7};
    const MapRing test_ring = {0, 6, 1};
    map_atlas_render(features, sizeof(features) / sizeof(features[0]), visible, log_path, &log);
    if (log.count != sizeof(expected) / sizeof(expected[0])
        || memcmp(log.order, expected, sizeof(expected)) != 0
        || map_atlas_edge_distance(ring, &test_ring, 1, (MapPoint){2, -1}, 10) != 1) {
        fputs("Atlas layer order, clipping or boundary hit distance failed.\n", stderr);
        return 1;
    }
    enum { mask_size = 16 };
    uint8_t land[mask_size][mask_size] = {{0}};
    uint8_t expanded[mask_size][mask_size], closed[mask_size][mask_size], outline[mask_size][mask_size];
    for (int y = 3; y < 13; ++y) {
        for (int x = 3; x < 7; ++x)
            land[y][x] = 255;
        for (int x = 10; x < 13; ++x)
            land[y][x] = 255;
    }
    land[7][5] = 0;
    map_atlas_outline_mask(&land[0][0], &expanded[0][0], &closed[0][0], &outline[0][0],
                           mask_size, mask_size, mask_size);
    if (closed[7][5] != 255 || outline[7][5] != 0 || closed[7][8] != 0 || outline[7][6] == 0) {
        fputs("Sovereign outline must omit a narrow seam and preserve a wider channel.\n", stderr);
        return 1;
    }
    return 0;
}
