#include "map_geometry.h"
#include "map_svg.h"

#include <stdio.h>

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
    return 0;
}
