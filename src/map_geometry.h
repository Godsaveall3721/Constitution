#ifndef CONSTITUTION_MAP_GEOMETRY_H
#define CONSTITUTION_MAP_GEOMETRY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double x;
    double y;
} MapPoint;

typedef struct {
    size_t first;
    size_t count;
    int closed;
} MapRing;

typedef struct {
    double scale;
    double offset_x;
    double offset_y;
} MapTransform;

MapTransform map_transform(double width, double height, double span_x, double span_y,
                           MapPoint center, double zoom);
MapPoint map_project(MapTransform transform, MapPoint point);
MapPoint map_unproject(MapTransform transform, MapPoint pixel);
double map_distance_squared(MapPoint first, MapPoint second);
/* Projection used to place geographic reference points on the Wikimedia source. */
MapPoint map_reference_project(double longitude, double latitude);
int map_ring_contains(const MapPoint *ring, size_t count, MapPoint point);
int map_area_contains(const MapPoint *points, const MapRing *rings, size_t count, MapPoint point);
#ifdef __cplusplus
}
#endif

#endif
