#include "map_svg.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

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

int map_svg_read_path(const char *path, MapSvgShape *shape)
{
    *shape = (MapSvgShape){0};
    size_t point_capacity = 0;
    size_t ring_capacity = 0;
    size_t start = 0;
    int open = 0;
    char command = 0;
    MapPoint pen = {0, 0};
    const char *cursor = path;

    while (*(cursor = skip_separators(cursor))) {
        if ((*cursor >= 'A' && *cursor <= 'Z') || (*cursor >= 'a' && *cursor <= 'z'))
            command = *cursor++;
        const int absolute = command >= 'A' && command <= 'Z';
        const char upper = absolute ? command : (char)(command - 'a' + 'A');
        if (upper == 'Z') {
            if (!open)
                goto invalid;
            const MapPoint first = shape->points[start];
            const MapPoint last = shape->points[shape->point_count - 1];
            if (last.x == first.x && last.y == first.y)
                --shape->point_count;
            if (shape->point_count - start < 3)
                goto invalid;
            if (shape->ring_count == ring_capacity) {
                void *storage = grow(shape->rings, &ring_capacity, sizeof(*shape->rings));
                if (!storage)
                    goto invalid;
                shape->rings = storage;
            }
            shape->rings[shape->ring_count++] = (MapRing){start, shape->point_count - start};
            pen = first;
            open = 0;
            command = 0;
            continue;
        }

        if ((upper == 'M') == open)
            goto invalid;
        MapPoint next = pen;
        if (upper == 'M' || upper == 'L') {
            double x, y;
            if (!read_number(&cursor, &x) || !read_number(&cursor, &y))
                goto invalid;
            next = absolute ? (MapPoint){x, y} : (MapPoint){pen.x + x, pen.y + y};
        } else if (upper == 'H' || upper == 'V') {
            double value;
            if (!read_number(&cursor, &value))
                goto invalid;
            double *axis = upper == 'H' ? &next.x : &next.y;
            *axis = absolute ? value : *axis + value;
        } else {
            goto invalid;
        }
        if (!isfinite(next.x) || !isfinite(next.y))
            goto invalid;
        if (upper == 'M') {
            start = shape->point_count;
            open = 1;
            command = absolute ? 'L' : 'l';
        }
        if (shape->point_count == point_capacity) {
            void *storage = grow(shape->points, &point_capacity, sizeof(*shape->points));
            if (!storage)
                goto invalid;
            shape->points = storage;
        }
        shape->points[shape->point_count++] = next;
        pen = next;
    }
    if (!open && shape->ring_count)
        return 1;

invalid:
    map_svg_free_shape(shape);
    return 0;
}
