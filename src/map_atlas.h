#ifndef CONSTITUTION_MAP_ATLAS_H
#define CONSTITUTION_MAP_ATLAS_H

#include "map_geometry.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double left, top, right, bottom;
} MapBounds;

typedef enum {
    MAP_ATLAS_LAND,
    MAP_ATLAS_ADMIN1_LINES,
    MAP_ATLAS_COUNTRY_LINES,
    MAP_ATLAS_OVERVIEW,
    MAP_ATLAS_DISTRICT,
    MAP_ATLAS_AGGREGATE,
    MAP_ATLAS_CHILD_LINES,
    MAP_ATLAS_PROVINCE_LINES,
    MAP_ATLAS_SOVEREIGN_LINES
} MapAtlasRole;

typedef enum {
    MAP_ATLAS_NORMAL,
    MAP_ATLAS_HOVERED,
    MAP_ATLAS_SELECTED
} MapAtlasFocus;

typedef struct {
    MapBounds bounds;
    MapAtlasRole role;
    MapAtlasFocus focus;
    uint32_t color;
    int visible;
    int schematic;
} MapAtlasFeature;

typedef struct {
    uint32_t fill;
    uint32_t stroke;
    double stroke_width;
    int dashed;
} MapAtlasStyle;

typedef void (*MapAtlasDrawPath)(size_t feature, MapAtlasStyle style, void *user);

/* Paint order: base land, global borders, visible areas, hover, then selection. */
void map_atlas_render(const MapAtlasFeature *features, size_t count, MapBounds viewport,
                      MapAtlasDrawPath draw, void *user);

MapAtlasStyle map_atlas_focus_style(MapAtlasFocus focus);

/* Extracts a display outline, closing seams up to two pixels wide. The four
 * buffers share the same stride and have at least three pixels of padding. */
void map_atlas_outline_mask(const uint8_t *land, uint8_t *expanded, uint8_t *closed, uint8_t *outline,
                            size_t width, size_t height, size_t stride);

double map_atlas_edge_distance(const MapPoint *points, const MapRing *rings, size_t count,
                               MapPoint query, double maximum_squared);

#ifdef __cplusplus
}
#endif

#endif
