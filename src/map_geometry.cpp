#include "map_geometry.h"

#include <algorithm>
#include <cmath>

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

namespace {

constexpr double radians = 3.14159265358979323846 / 180.0;
constexpr double reference_meridian = 10.0;
constexpr double reference_height = 91.3;
constexpr double reference_x[] = {
    1, .9986, .9954, .9900, .9822, .9730, .9600, .9427, .9216, .8962,
    .8679, .8350, .7986, .7597, .7186, .6732, .6213, .5722, .5322
};
constexpr double reference_y[] = {
    0, .0620, .1240, .1860, .2480, .3100, .3720, .4340, .4958, .5571,
    .6176, .6769, .7346, .7903, .8435, .8936, .9394, .9761, 1
};

double reference_width(size_t band, double fraction)
{
    return reference_x[band] + fraction * (reference_x[band + 1] - reference_x[band]);
}

} // namespace

MapPoint map_reference_project(double longitude, double latitude)
{
    const double absolute_latitude = std::abs(latitude);
    if (!(absolute_latitude <= 90))
        return MapPoint{0, 0};
    const size_t band = absolute_latitude < 85 ? static_cast<size_t>(absolute_latitude / 5) : 17;
    const double fraction = absolute_latitude / 5 - static_cast<double>(band);
    return MapPoint{(longitude - reference_meridian) * reference_width(band, fraction),
                    std::copysign(reference_height, -latitude)
                        * (reference_y[band] + fraction * (reference_y[band + 1] - reference_y[band]))};
}

MapPoint map_reference_unproject(MapPoint point)
{
    const double y = std::min(std::abs(point.y) / reference_height, 1.0);
    const auto* edge = std::lower_bound(reference_y + 1, reference_y + 18, y);
    const size_t band = static_cast<size_t>(edge - reference_y - 1);
    const double fraction = (y - reference_y[band]) / (reference_y[band + 1] - reference_y[band]);
    return {point.x / reference_width(band, fraction) + reference_meridian,
            std::copysign(5 * (static_cast<double>(band) + fraction), -point.y)};
}

MapGlobeProjection map_globe_projection(MapPoint center)
{
    const double latitude = center.y * radians;
    return {center.x, std::sin(latitude), std::cos(latitude)};
}

MapGlobeDirection map_globe_direction(MapGlobeProjection globe, MapPoint geographic)
{
    const double longitude = (geographic.x - globe.longitude) * radians;
    const double latitude = geographic.y * radians;
    const double north = std::sin(latitude);
    const double equator = std::cos(latitude);
    const double forward = std::cos(longitude) * equator;
    return {std::sin(longitude) * equator,
            forward * globe.sin_latitude - north * globe.cos_latitude,
            north * globe.sin_latitude + forward * globe.cos_latitude};
}

MapPoint map_solar_position(double elapsed_days, double days_per_year)
{
    const double fraction = elapsed_days - std::floor(elapsed_days);
    const double season = std::fmod(elapsed_days, days_per_year);
    // Use the overview's initial daylight position as the date boundary.
    return {std::remainder(-42 - fraction * 360, 360),
            23.44 * std::sin((season - 80) * (360 / days_per_year) * radians)};
}

int map_solar_project(MapGlobeDirection sun, MapPoint *disc)
{
    // Keep the observer inside the sun's orbit. A sun directly in front of
    // Earth's near hemisphere goes past the observer, outside the camera view.
    const double distance = 1 - 1.18 * sun.depth;
    if (distance <= 0.001)
        return 0;
    *disc = {1.37 * sun.x / distance, 1.37 * sun.y / distance};
    return 1;
}

int map_globe_project(MapGlobeProjection globe, MapPoint geographic, MapPoint *disc)
{
    const auto direction = map_globe_direction(globe, geographic);
    if (direction.depth < 0)
        return 0;
    *disc = {direction.x, direction.y};
    return 1;
}

int map_globe_unproject(MapGlobeProjection globe, MapPoint disc, MapPoint *geographic)
{
    const double square = disc.x * disc.x + disc.y * disc.y;
    if (square > 1)
        return 0;
    const double depth = std::sqrt(1 - square);
    const double north = depth * globe.sin_latitude - disc.y * globe.cos_latitude;
    const double forward = depth * globe.cos_latitude + disc.y * globe.sin_latitude;
    const double longitude = globe.longitude + std::atan2(disc.x, forward) / radians;
    *geographic = {reference_meridian + std::remainder(longitude - reference_meridian, 360),
                   std::asin(std::clamp(north, -1.0, 1.0)) / radians};
    return 1;
}
