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

typedef enum {
    MAP_SVG_LAND,
    MAP_SVG_SUBDIVISION,
    MAP_SVG_OUTLINE,
    MAP_SVG_DISTRICT
} MapSvgLayer;

/* Each node reflects the SVG tree. strings and paths are borrowed during the callback. */
typedef struct MapSvgNode {
    const struct MapSvgNode *parent;
    const char *id;
    const char *label;
    const char *country;
    const char *district;
    const char *reference;
    const char *source;
    MapSvgLayer layer;
    const char *color;
} MapSvgNode;

typedef int (*MapSvgPathVisitor)(const MapSvgNode *node, const MapSvgShape *shape, void *user);
typedef int (*MapSvgDistrictVisitor)(const char *id, const char *parent_id, const char *kind, const char *label, void *user);

/* Decodes polygon paths and flattens curves. The document reader also handles open outlines. */
int map_svg_read_path(const char *path, MapSvgShape *shape);
void map_svg_free_shape(MapSvgShape *shape);
/* Coordinates preserve the SVG projection, with the viewBox center as origin and its width as 360 units. */
int map_svg_read_document(const char *svg, size_t size, MapSvgPathVisitor visitor,
                          MapSvgDistrictVisitor district_visitor, void *user);

#ifdef __cplusplus
}
#endif

#endif
