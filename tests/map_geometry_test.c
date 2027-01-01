#include "map_geometry.h"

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
    return 0;
}
