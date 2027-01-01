#include "map_svg.h"

#include <expat.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char *skip_separators(const char *cursor)
{
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n' || *cursor == ',')
        ++cursor;
    return cursor;
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int read_number(const char **input, double *result)
{
    const char *cursor = skip_separators(*input);
    const int negative = *cursor == '-';
    if (*cursor == '+' || *cursor == '-')
        ++cursor;

    int digits = 0;
    double value = 0;
    while (is_digit(*cursor)) {
        value = value * 10 + (*cursor++ - '0');
        digits = 1;
    }
    if (*cursor == '.') {
        double place = 0.1;
        ++cursor;
        while (is_digit(*cursor)) {
            value += (*cursor++ - '0') * place;
            place *= 0.1;
            digits = 1;
        }
    }
    if (!digits)
        return 0;

    if (*cursor == 'e' || *cursor == 'E') {
        ++cursor;
        const int reciprocal = *cursor == '-';
        if (*cursor == '+' || *cursor == '-')
            ++cursor;
        if (!is_digit(*cursor))
            return 0;
        unsigned int exponent = 0;
        while (is_digit(*cursor)) {
            exponent = exponent * 10 + (unsigned int)(*cursor++ - '0');
            if (exponent > 324)
                return 0;
        }
        for (unsigned int i = 0; i < exponent; ++i)
            value = reciprocal ? value / 10 : value * 10;
    }
    if (!isfinite(value))
        return 0;
    *input = cursor;
    *result = negative ? -value : value;
    return 1;
}

static void *grow(void *storage, size_t *capacity, size_t element_size)
{
    const size_t maximum = SIZE_MAX / element_size;
    if (*capacity > maximum / 2)
        return NULL;
    const size_t next = *capacity ? *capacity * 2 : 16;
    void *resized = realloc(storage, next * element_size);
    if (resized)
        *capacity = next;
    return resized;
}

void map_svg_free_shape(MapSvgShape *shape)
{
    free(shape->points);
    free(shape->rings);
    *shape = (MapSvgShape){0};
}

typedef struct {
    MapSvgShape *shape;
    size_t points_capacity;
    size_t rings_capacity;
    size_t first;
    int open;
} PathBuilder;

static int append_point(PathBuilder *path, MapPoint point)
{
    MapSvgShape *shape = path->shape;
    if (!isfinite(point.x) || !isfinite(point.y))
        return 0;
    if (shape->point_count == path->points_capacity) {
        void *storage = grow(shape->points, &path->points_capacity, sizeof(*shape->points));
        if (!storage)
            return 0;
        shape->points = storage;
    }
    shape->points[shape->point_count++] = point;
    return 1;
}

static int finish_ring(PathBuilder *path, int closed, int strict)
{
    MapSvgShape *shape = path->shape;
    const MapPoint first = shape->points[path->first];
    const MapPoint last = shape->points[shape->point_count - 1];
    if (closed && shape->point_count > path->first + 1 && last.x == first.x && last.y == first.y)
        --shape->point_count;
    const size_t count = shape->point_count - path->first;
    path->open = 0;
    if (count < (closed ? 3u : 2u)) {
        shape->point_count = path->first;
        return !strict;
    }
    if (shape->ring_count == path->rings_capacity) {
        void *storage = grow(shape->rings, &path->rings_capacity, sizeof(*shape->rings));
        if (!storage)
            return 0;
        shape->rings = storage;
    }
    shape->rings[shape->ring_count++] = (MapRing){path->first, count, closed};
    return 1;
}

static MapPoint interpolate(MapPoint a, MapPoint b, double t)
{
    return (MapPoint){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static int append_cubic(PathBuilder *path, MapPoint a, MapPoint b, MapPoint c, MapPoint d, int depth)
{
    /* De Casteljau subdivision, capped to about 0.12 source pixels of flatness. */
    const MapPoint p = interpolate(a, d, 1.0 / 3), q = interpolate(a, d, 2.0 / 3);
    if (!depth || (map_distance_squared(p, b) < .0144 && map_distance_squared(q, c) < .0144))
        return append_point(path, d);
    const MapPoint ab = interpolate(a, b, .5), bc = interpolate(b, c, .5), cd = interpolate(c, d, .5);
    const MapPoint abc = interpolate(ab, bc, .5), bcd = interpolate(bc, cd, .5);
    const MapPoint mid = interpolate(abc, bcd, .5);
    return append_cubic(path, a, ab, abc, mid, depth - 1) && append_cubic(path, mid, bcd, cd, d, depth - 1);
}

static int append_arc(PathBuilder *path, MapPoint from, MapPoint to, const double v[])
{
    const double pi = 3.14159265358979323846;
    double rx = fabs(v[0]), ry = fabs(v[1]);
    if (from.x == to.x && from.y == to.y)
        return 1;
    if (!rx || !ry)
        return append_point(path, to);
    const double rotation = v[2] * pi / 180;
    const double s = sin(rotation), c = cos(rotation);
    const double dx = (from.x - to.x) / 2, dy = (from.y - to.y) / 2;
    const double x = c * dx + s * dy, y = -s * dx + c * dy;
    double length = (x / rx) * (x / rx) + (y / ry) * (y / ry);
    if (length > 1) {
        rx *= sqrt(length);
        ry *= sqrt(length);
        length = 1;
    }
    const double k = (v[3] == v[4] ? -1 : 1) * sqrt((1 - length) / length);
    const double cx = k * rx * y / ry, cy = -k * ry * x / rx;
    const double start = atan2((y - cy) / ry, (x - cx) / rx);
    double span = atan2((-y - cy) / ry, (-x - cx) / rx) - start;
    if (v[4] && span < 0)
        span += 2 * pi;
    else if (!v[4] && span > 0)
        span -= 2 * pi;
    const int steps = (int)fmin(128, ceil(fabs(span) * fmax(5, sqrt(fmax(rx, ry) / .24))));
    for (int i = 1; i < steps; ++i) {
        const double angle = start + span * i / steps;
        const double u = cx + rx * cos(angle), w = cy + ry * sin(angle);
        if (!append_point(path, (MapPoint){(from.x + to.x) / 2 + c * u - s * w,
                                          (from.y + to.y) / 2 + s * u + c * w}))
            return 0;
    }
    return append_point(path, to);
}

static int read_path(const char *cursor, MapSvgShape *shape, int strict)
{
    *shape = (MapSvgShape){0};
    PathBuilder path = {shape, 0, 0, 0, 0};
    MapPoint pen = {0, 0}, start = {0, 0}, control = {0, 0};
    char command = 0, previous = 0;
    while (*(cursor = skip_separators(cursor))) {
        if ((*cursor >= 'A' && *cursor <= 'Z') || (*cursor >= 'a' && *cursor <= 'z'))
            command = *cursor++;
        const int absolute = command >= 'A' && command <= 'Z';
        const char op = absolute ? command : (char)(command - 'a' + 'A');
        const MapPoint origin = absolute ? (MapPoint){0, 0} : pen;
        if (op == 'Z') {
            if (!path.open || !finish_ring(&path, 1, strict))
                goto invalid;
            pen = start;
            previous = op;
            command = 0;
            continue;
        }

        const char *ops = "MLHVCSQTA";
        const int arity[] = {2, 2, 1, 1, 6, 4, 4, 2, 7};
        const char *match = strchr(ops, op);
        if (!match || !*match || (!path.open && op != 'M' && !previous))
            goto invalid;
        const int count = arity[match - ops];
        double v[7];
        for (int i = 0; i < count; ++i) {
            if (op == 'A' && (i == 3 || i == 4)) {
                cursor = skip_separators(cursor);
                if (*cursor != '0' && *cursor != '1')
                    goto invalid;
                v[i] = *cursor++ - '0';
            } else if (!read_number(&cursor, v + i)) {
                goto invalid;
            }
        }

        if (op == 'M' && path.open && (strict || !finish_ring(&path, 0, 0)))
            goto invalid;
        if (!path.open) {
            path.first = shape->point_count;
            path.open = 1;
            start = pen;
            if (op != 'M' && !append_point(&path, pen))
                goto invalid;
        }
        MapPoint end = pen;
        if (op == 'H')
            end.x = origin.x + v[0];
        else if (op == 'V')
            end.y = origin.y + v[0];
        else
            end = (MapPoint){origin.x + v[count - 2], origin.y + v[count - 1]};

        if (op == 'C' || op == 'S') {
            const MapPoint b = op == 'C' ? (MapPoint){origin.x + v[0], origin.y + v[1]}
                : (previous == 'C' || previous == 'S' ? interpolate(control, pen, 2) : pen);
            control = (MapPoint){origin.x + v[count - 4], origin.y + v[count - 3]};
            if (!append_cubic(&path, pen, b, control, end, 9))
                goto invalid;
        } else if (op == 'Q' || op == 'T') {
            control = op == 'Q' ? (MapPoint){origin.x + v[0], origin.y + v[1]}
                : (previous == 'Q' || previous == 'T' ? interpolate(control, pen, 2) : pen);
            if (!append_cubic(&path, pen, interpolate(pen, control, 2.0 / 3),
                              interpolate(end, control, 2.0 / 3), end, 9))
                goto invalid;
        } else if (op == 'A') {
            if (!append_arc(&path, pen, end, v))
                goto invalid;
        } else if (!append_point(&path, end)) {
            goto invalid;
        }
        if (op == 'M') {
            start = end;
            command = absolute ? 'L' : 'l';
        }
        previous = op;
        pen = end;
    }
    if (!path.open || (!strict && finish_ring(&path, 0, 0)))
        return 1;

invalid:
    map_svg_free_shape(shape);
    return 0;
}

int map_svg_read_path(const char *path, MapSvgShape *shape)
{
    return read_path(path, shape, 1) && shape->ring_count > 0;
}

typedef struct {
    double a, b, c, d, e, f;
} Affine;

static Affine multiply(Affine u, Affine v)
{
    return (Affine){u.a*v.a + u.c*v.b, u.b*v.a + u.d*v.b, u.a*v.c + u.c*v.d,
                    u.b*v.c + u.d*v.d, u.a*v.e + u.c*v.f + u.e, u.b*v.e + u.d*v.f + u.f};
}

static int read_transform(const char *cursor, Affine *output)
{
    while (*(cursor = skip_separators(cursor))) {
        const char *open = strchr(cursor, '(');
        if (!open)
            return 0;
        double v[6];
        size_t n = 0;
        const char *arg = open + 1;
        while (*(arg = skip_separators(arg)) != ')') {
            if (n == 6 || !read_number(&arg, v + n++))
                return 0;
        }
        Affine operation = {1, 0, 0, 1, 0, 0};
        const size_t len = (size_t)(open - cursor);
        if (len == 6 && !strncmp(cursor, "matrix", len) && n == 6)
            operation = (Affine){v[0], v[1], v[2], v[3], v[4], v[5]};
        else if (len == 9 && !strncmp(cursor, "translate", len) && (n == 1 || n == 2)) {
            operation.e = v[0];
            operation.f = n == 2 ? v[1] : 0;
        } else if (len == 5 && !strncmp(cursor, "scale", len) && (n == 1 || n == 2)) {
            operation.a = v[0];
            operation.d = n == 2 ? v[1] : v[0];
        } else if (len == 6 && !strncmp(cursor, "rotate", len) && (n == 1 || n == 3)) {
            const double rad = v[0] * 0.017453292519943295;
            const double c = cos(rad), s = sin(rad);
            operation = (Affine){c, s, -s, c, 0, 0};
            if (n == 3) {
                operation.e = v[1] * (1 - c) + v[2] * s;
                operation.f = v[2] * (1 - c) - v[1] * s;
            }
        } else {
            return 0;
        }
        *output = multiply(*output, operation);
        cursor = arg + 1;
    }
    return 1;
}

typedef enum {
    PAINT_UNSPECIFIED,
    PAINT_NONE,
    PAINT_VISIBLE
} SvgPaint;

typedef struct SvgFrame {
    struct SvgFrame *parent;
    MapSvgNode node;
    Affine matrix;
    int hidden;
    int legal_district;
    SvgPaint fill;
    SvgPaint stroke;
    char strings[];
} SvgFrame;

typedef struct {
    XML_Parser parser;
    SvgFrame *frame;
    MapSvgPathVisitor visitor;
    MapSvgDistrictVisitor district_visitor;
    void *user;
    size_t paths;
} SvgReader;

static const char *attribute(const char **attrs, const char *key, const char *fallback)
{
    for (; *attrs; attrs += 2)
        if (!strcmp(attrs[0], key))
            return attrs[1];
    return fallback;
}

static const char *copy_attribute(const char *value, char **storage)
{
    if (!value)
        return NULL;
    char *start = *storage;
    const size_t size = strlen(value) + 1;
    memcpy(start, value, size);
    *storage += size;
    return start;
}

static const char *skip_css_space(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        ++p;
    return p;
}

static int css_token(const char *first, const char *last, const char *value)
{
    const size_t length = strlen(value);
    first = skip_css_space(first);
    return last >= first && (size_t)(last - first) >= length
        && !memcmp(first, value, length) && skip_css_space(first + length) == last;
}

static int property_matches(const char **attrs, const char *style, const char *name, const char *expected)
{
    const char *value = attribute(attrs, name, NULL);
    int result = value ? css_token(value, value + strlen(value), expected) : -1;
    for (const char *declaration = style; *declaration;) {
        const char *end = strchr(declaration, ';');
        if (!end)
            end = declaration + strlen(declaration);
        const char *colon = memchr(declaration, ':', (size_t)(end - declaration));
        if (colon && css_token(declaration, colon, name)) {
            const char *important = memchr(colon + 1, '!', (size_t)(end - colon - 1));
            result = css_token(colon + 1, important ? important : end, expected);
        }
        declaration = *end ? end + 1 : end;
    }
    return result;
}

static SvgPaint read_paint(const char **attrs, const char *style, const char *name, SvgPaint inherited)
{
    const int none = property_matches(attrs, style, name, "none");
    if (none < 0 || property_matches(attrs, style, name, "inherit") > 0)
        return inherited;
    return none ? PAINT_NONE : PAINT_VISIBLE;
}

static int outline_class(const char *value)
{
    const char *classes[] = {"cls-1", "cls-2", "cls-8", "cls-10", "cls-13", "cls-14", "cls-15",
                             "cls-17", "cls-18", "cls-19", "cls-20", "cls-22"};
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); ++i)
        if (!strcmp(value, classes[i]))
            return 1;
    return 0;
}

static void start_element(void *user, const char *name, const char **attrs)
{
    SvgReader *reader = user;
    const char *id = attribute(attrs, "id", "");
    const char *label = attribute(attrs, "inkscape:label", id);
    const int legal_district = !strcmp(name, "fu:district");
    const char *level = attribute(attrs, legal_district ? "kind" : "data-map-level", NULL);
    const char *country = attribute(attrs, "data-map-country", NULL);
    const char *areas = attribute(attrs, "data-map-areas", NULL);
    const char *district = attribute(attrs, "data-map-district", NULL);
    const char *reference = attribute(attrs, "data-map-reference", NULL);
    const char *strings[] = {id, label, level, country, areas, district, reference};
    size_t bytes = 0;
    for (size_t i = 0; i < sizeof(strings) / sizeof(strings[0]); ++i)
        if (strings[i])
            bytes += strlen(strings[i]) + 1;
    SvgFrame *frame = malloc(sizeof(*frame) + bytes);
    if (!frame)
        goto error;

    frame->parent = reader->frame;
    reader->frame = frame;
    const SvgFrame *parent = frame->parent;
    const char *style = attribute(attrs, "style", "");
    const char *layer = attribute(attrs, "data-map-layer", "");
    frame->hidden = (parent && parent->hidden) || !strcmp(name, "defs")
        || !strcmp(id, "ocean") || property_matches(attrs, style, "display", "none") > 0
        || !strcmp(layer, "ignore");
    frame->fill = read_paint(attrs, style, "fill", parent ? parent->fill : PAINT_UNSPECIFIED);
    frame->stroke = read_paint(attrs, style, "stroke", parent ? parent->stroke : PAINT_UNSPECIFIED);
    frame->matrix = parent ? parent->matrix : (Affine){1, 0, 0, 1, 0, 0};
    char *storage = frame->strings;
    frame->node.parent = parent ? &parent->node : NULL;
    frame->node.id = copy_attribute(id, &storage);
    frame->node.label = copy_attribute(label, &storage);
    frame->node.level = copy_attribute(level, &storage);
    frame->node.country = country ? copy_attribute(country, &storage) : parent ? parent->node.country : NULL;
    frame->node.areas = areas ? copy_attribute(areas, &storage) : parent ? parent->node.areas : NULL;
    frame->node.district = district ? copy_attribute(district, &storage)
        : parent && !areas ? parent->node.district : NULL;
    frame->node.reference = copy_attribute(reference, &storage);
    frame->node.layer = MAP_SVG_LAND;
    const char *border = attribute(attrs, "data-map-border", NULL);
    const int inherits_country = parent && (!country
        || (parent->node.country && !strcmp(country, parent->node.country)));
    frame->node.recompose_country_border = border ? !strcmp(border, "recompose")
        : inherits_country && parent->node.recompose_country_border;
    frame->legal_district = legal_district;
    if (legal_district) {
        const char *parent_id = parent && parent->legal_district ? parent->node.id : "";
        if (!*id || !level || (reader->district_visitor && !reader->district_visitor(id, parent_id, level, reader->user)))
            goto error;
        return;
    }
    if (frame->hidden)
        return;

    const char *view_box = attribute(attrs, "viewBox", NULL);
    if (!parent && view_box) {
        double x, y, w, h;
        if (!read_number(&view_box, &x) || !read_number(&view_box, &y)
            || !read_number(&view_box, &w) || !read_number(&view_box, &h) || w <= 0 || h <= 0)
            goto error;
        const double scale = 360 / w;
        frame->matrix = (Affine){scale, 0, 0, scale, -(x + w / 2) * scale, -(y + h / 2) * scale};
    }
    if (!read_transform(attribute(attrs, "transform", ""), &frame->matrix))
        goto error;
    const int polygon = !strcmp(name, "polygon");
    const char *path = polygon ? attribute(attrs, "points", NULL) : attribute(attrs, "d", NULL);
    if ((!polygon && strcmp(name, "path")) || !path || !*path)
        return;
    const char *svg_class = attribute(attrs, "class", "");
    const int outline = frame->fill == PAINT_NONE
        || (frame->fill != PAINT_VISIBLE && outline_class(svg_class));
    if (outline && frame->stroke == PAINT_NONE)
        return;
    if (!strcmp(layer, "outline") || (!*layer && outline))
        frame->node.layer = MAP_SVG_OUTLINE;
    else if (!strcmp(layer, "subdivision"))
        frame->node.layer = MAP_SVG_SUBDIVISION;
    else if (!*layer) {
        for (const MapSvgNode *node = &frame->node; node; node = node->parent) {
            if (node->level) {
                if (!strcmp(node->level, "subdivision"))
                    frame->node.layer = MAP_SVG_SUBDIVISION;
                break;
            }
        }
    }

    char *polygon_path = NULL;
    if (polygon) {
        const size_t length = strlen(path);
        polygon_path = malloc(length + 3);
        if (!polygon_path)
            goto error;
        polygon_path[0] = 'M';
        memcpy(polygon_path + 1, path, length);
        memcpy(polygon_path + 1 + length, "Z", 2);
        path = polygon_path;
    }
    MapSvgShape shape;
    const int decoded = read_path(path, &shape, 0);
    free(polygon_path);
    if (!decoded)
        goto error;
    for (size_t i = 0; i < shape.point_count; ++i) {
        const MapPoint p = shape.points[i];
        const Affine a = frame->matrix;
        shape.points[i] = (MapPoint){a.a*p.x + a.c*p.y + a.e, a.b*p.x + a.d*p.y + a.f};
    }
    const int accepted = !shape.ring_count || reader->visitor(&frame->node, &shape, reader->user);
    reader->paths += shape.ring_count != 0;
    map_svg_free_shape(&shape);
    if (accepted)
        return;

error:
    XML_StopParser(reader->parser, XML_FALSE);
}

static void end_element(void *user, const char *name)
{
    (void)name;
    SvgReader *reader = user;
    SvgFrame *frame = reader->frame;
    reader->frame = frame->parent;
    free(frame);
}

int map_svg_read_document(const char *svg, size_t size, MapSvgPathVisitor visitor,
                          MapSvgDistrictVisitor district_visitor, void *user)
{
    if (!svg || size > INT_MAX || !visitor)
        return 0;
    XML_Parser parser = XML_ParserCreate(NULL);
    if (!parser)
        return 0;
    SvgReader reader = {parser, NULL, visitor, district_visitor, user, 0};
    XML_SetUserData(parser, &reader);
    XML_SetElementHandler(parser, start_element, end_element);
    const int valid = XML_Parse(parser, svg, (int)size, XML_TRUE) == XML_STATUS_OK;
    while (reader.frame)
        end_element(&reader, NULL);
    XML_ParserFree(parser);
    return valid && reader.paths > 0;
}
