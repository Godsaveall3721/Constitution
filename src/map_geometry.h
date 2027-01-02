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
MapPoint map_reference_unproject(MapPoint point);

typedef struct {
    double longitude;
    double sin_latitude;
    double cos_latitude;
} MapGlobeProjection;

typedef struct {
    double x;
    double y;
    double depth;
} MapGlobeDirection;

/* Orthographic globe. Coordinates are longitude/latitude in degrees and
   projected points lie in a unit disc with screen Y increasing downward. */
MapGlobeProjection map_globe_projection(MapPoint center);
MapGlobeDirection map_globe_direction(MapGlobeProjection globe, MapPoint geographic);
/* Geographic longitude and latitude of the point directly under the sun. */
MapPoint map_solar_position(double elapsed_days, double days_per_year);
/* Apparent position of a distant sun, in units of the displayed globe radius. */
int map_solar_project(MapGlobeDirection sun, MapPoint *disc);
int map_globe_project(MapGlobeProjection globe, MapPoint geographic, MapPoint *disc);
int map_globe_unproject(MapGlobeProjection globe, MapPoint disc, MapPoint *geographic);
int map_ring_contains(const MapPoint *ring, size_t count, MapPoint point);
int map_area_contains(const MapPoint *points, const MapRing *rings, size_t count, MapPoint point);
#ifdef __cplusplus
}
#endif

#endif
