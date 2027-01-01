#include "map_geometry.h"

MapTransform map_transform(double width, double height, double span_x, double span_y,
                           MapPoint center, double zoom)
{
    const double inner_width = width > 25.0 ? width - 24.0 : 1.0;
    const double inner_height = height > 25.0 ? height - 24.0 : 1.0;
    const double scale_x = inner_width / span_x;
    const double scale_y = inner_height / span_y;
    const double scale = (scale_x < scale_y ? scale_x : scale_y) * zoom;
    const MapTransform result = {scale, width / 2.0 - center.x * scale,
                                height / 2.0 - center.y * scale};
    return result;
}

MapPoint map_project(MapTransform transform, MapPoint point)
{
    const MapPoint pixel = {point.x * transform.scale + transform.offset_x,
                            point.y * transform.scale + transform.offset_y};
    return pixel;
}

MapPoint map_unproject(MapTransform transform, MapPoint pixel)
{
    const MapPoint point = {(pixel.x - transform.offset_x) / transform.scale,
                            (pixel.y - transform.offset_y) / transform.scale};
    return point;
}

double map_distance_squared(MapPoint first, MapPoint second)
{
    const double dx = first.x - second.x;
    const double dy = first.y - second.y;
    return dx * dx + dy * dy;
}

int map_ring_contains(const MapPoint *ring, size_t count, MapPoint point)
{
    int inside = 0;
    if (count < 3)
        return inside;

    for (size_t current = 0, previous = count - 1; current < count; previous = current++) {
        const MapPoint a = ring[previous];
        const MapPoint b = ring[current];
        if ((a.y > point.y) != (b.y > point.y)) {
            const double crossing = a.x + (point.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (point.x < crossing)
                inside = !inside;
        }
    }
    return inside;
}

int map_area_contains(const MapPoint *points, const MapRing *rings, size_t count, MapPoint point)
{
    int inside = 0;
    for (size_t i = 0; i < count; ++i)
        inside ^= map_ring_contains(points + rings[i].first, rings[i].count, point);
    return inside;
}

MapPoint map_reference_project(double longitude, double latitude)
{
    static const double x[] = {
        1, .9986, .9954, .9900, .9822, .9730, .9600, .9427, .9216, .8962,
        .8679, .8350, .7986, .7597, .7186, .6732, .6213, .5722, .5322
    };
    static const double y[] = {
        0, .0620, .1240, .1860, .2480, .3100, .3720, .4340, .4958, .5571,
        .6176, .6769, .7346, .7903, .8435, .8936, .9394, .9761, 1
    };
    const double absolute_latitude = latitude < 0 ? -latitude : latitude;
    if (!(absolute_latitude <= 90))
        return MapPoint{0, 0};
    const size_t band = absolute_latitude < 85 ? static_cast<size_t>(absolute_latitude / 5) : 17;
    const double fraction = absolute_latitude / 5 - static_cast<double>(band);
    return MapPoint{(longitude - 10) * (x[band] + fraction * (x[band + 1] - x[band])),
                      (latitude < 0 ? 91.3 : -91.3) * (y[band] + fraction * (y[band + 1] - y[band]))};
}
