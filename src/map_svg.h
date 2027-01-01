#ifndef CONSTITUTION_MAP_SVG_H
#define CONSTITUTION_MAP_SVG_H

#include "map_geometry.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    MapPoint *points;
    MapRing *rings;
    size_t point_count;
    size_t ring_count;
} MapSvgShape;

/* Decodes closed polygon paths (M/L/H/V/Z), in the SVG coordinate system. */
int map_svg_read_path(const char *path, MapSvgShape *shape);
void map_svg_free_shape(MapSvgShape *shape);

#ifdef __cplusplus
}
#endif

#endif
