#include "map_globe.h"
#include "campaign.h"
#include "map_tiles.h"
#ifdef CONSTITUTION_GLOBE_OPENGL
#include "map_globe_gl.h"
#endif

#include <QMutex>
#include <QPainter>
#include <QRadialGradient>
#include <QRunnable>
#include <QThreadPool>
#include <QWidget>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace {

constexpr double degrees = 180.0 / 3.14159265358979323846;
constexpr int overviewWidth = 3072;
constexpr QRectF worldBounds(-globeAtlasWidth / 2, -globeAtlasHeight / 2, globeAtlasWidth, globeAtlasHeight);
constexpr double maximumZoom = 2048.0;
constexpr double detailDensity = 2.0;
constexpr double detailTexturePixelBudget = 6000000;
constexpr double movingPixelBudget = 600000;
constexpr double stillPixelBudget = 1600000;
constexpr QRgb globeSea = 0xff729dbc;

double smoothRamp(double from, double to, double value)
{
    const double t = qBound(0.0, (value - from) / (to - from), 1.0);
    return t * t * (3 - 2 * t);
}

QThreadPool& globeTexturePool(bool detail = false)
{
    struct TexturePools {
        QThreadPool overview;
        QThreadPool detail;
        TexturePools()
        {
            overview.setMaxThreadCount(1);
            detail.setMaxThreadCount(1);
        }
    };
    static TexturePools pools;
    return detail ? pools.detail : pools.overview;
}

QImage rasterGlobe(const MapTileScene& scene, const std::atomic_bool& obsolete,
                   const QRectF& bounds, double scale, double strokeScale, bool landOnly = false)
{
    if (obsolete.load(std::memory_order_relaxed))
        return {};
    const int width = static_cast<int>(std::ceil(bounds.width() * scale));
    const int height = static_cast<int>(std::ceil(bounds.height() * scale));
    QImage image(width, height, QImage::Format_RGBX8888);
    if (image.isNull())
        return {};
    image.fill(QColor::fromRgb(globeSea));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(width / bounds.width(), height / bounds.height());
    painter.translate(-bounds.topLeft());
    paintAtlasScene(painter, scene, {bounds.left(), bounds.top(), bounds.right(), bounds.bottom()},
                    obsolete, strokeScale, landOnly);
    painter.end();
    return image;
}

QVector<QImage> globeLevels(QImage image, const std::atomic_bool& obsolete)
{
    if (image.isNull())
        return {};
    QVector<QImage> levels{std::move(image)};
    while (levels.last().width() > 512 && !obsolete.load(std::memory_order_relaxed)) {
        const auto half = levels.last().scaled(levels.last().size() / 2,
                                               Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        levels.append(half.convertToFormat(QImage::Format_RGBX8888));
    }
    return levels;
}

QRgb sampleTexture(const QImage& texture, MapPoint point, const QRectF& bounds)
{
    if (texture.isNull())
        return globeSea;
    const double x = qBound(0.0, (point.x - bounds.left()) * texture.width() / bounds.width() - .5,
                            texture.width() - 1.0);
    const double y = qBound(0.0, (point.y - bounds.top()) * texture.height() / bounds.height() - .5,
                            texture.height() - 1.0);
    const int left = static_cast<int>(x);
    const int top = static_cast<int>(y);
    const int right = qMin(left + 1, texture.width() - 1);
    const auto* upper = texture.constScanLine(top);
    const auto* lower = texture.constScanLine(qMin(top + 1, texture.height() - 1));
    const double fx = x - left;
    const double fy = y - top;
    const auto channel = [&](int component) {
        const double a = upper[4 * left + component] * (1 - fx) + upper[4 * right + component] * fx;
        const double b = lower[4 * left + component] * (1 - fx) + lower[4 * right + component] * fx;
        return qRound(a * (1 - fy) + b * fy);
    };
    return qRgb(channel(0), channel(1), channel(2));
}

double accretionLight(double x, double y)
{
    const double radius = std::hypot(x, y);
    const double visible = smoothRamp(1.1, 1.24, radius) * (1 - smoothRamp(1.35, 2.65, radius));
    const double filaments = .68 + .23 * std::sin(19 * radius + 3 * std::atan2(y, x))
        + .09 * std::cos(37 * radius - 2 * x);
    return visible * filaments * (.79 + .21 * std::tanh(1.5 * x));
}

const QImage& blackHoleImage()
{
    static const QImage image = [] {
        constexpr int size = 256;
        constexpr double halfSpan = 2.75;
        QImage sprite(size, size, QImage::Format_ARGB32_Premultiplied);
        for (int row = 0; row < size; ++row) {
            auto* pixels = reinterpret_cast<QRgb*>(sprite.scanLine(row));
            const double v = (2 * (row + .5) / size - 1) * halfSpan;
            for (int column = 0; column < size; ++column) {
                const double u = (2 * (column + .5) / size - 1) * halfSpan;
                const double x = .966 * u - .259 * v;
                const double y = .259 * u + .966 * v;
                const double radius = std::hypot(x, y);
                const double horizon = 1 - smoothRamp(.970, 1.020, radius);

                // Sample the disk in bent image coordinates. The near side crosses
                // in front of the dark disc and the far side bends up behind it.
                const double bend = 1 / (1 + .7 * x * x);
                const double farSide = (y + .90 * bend) / .30;
                const double nearSide = (y - .24 * bend) / .19;
                const double farLight = accretionLight(x, farSide) * (1 - smoothRamp(-.12, .20, farSide)) * (1 - horizon);
                const double nearLight = accretionLight(x, nearSide) * smoothRamp(-.22, .10, nearSide);
                const double rim = .53 * (1 - smoothRamp(.006, .090, std::abs(radius - 1.04)));
                const double light = qMin(1.0, .88 * farLight + 1.16 * nearLight + rim);
                const double hot = smoothRamp(.31, .84, light);
                const double opacity = qMax(horizon, qMin(1.0, 1.16 * light));
                pixels[column] = qRgba(qRound(255 * light), qRound((111 + 110 * hot) * light),
                                       qRound((44 + 141 * hot) * light), qRound(255 * opacity));
            }
        }
        return sprite;
    }();
    return image;
}

void paintSun(QPainter& painter, QPointF center, double radius, const QRectF& viewport,
              MapGlobeDirection sun, double contrast, bool blackHole)
{
    MapPoint projected;
    if (!map_solar_project(sun, &projected))
        return;
    const QPointF position = center + QPointF(projected.x, projected.y) * radius;
    const double disc = qBound(9.0, 0.032 * qMin(viewport.width(), viewport.height()), 20.0);
    const double halo = (blackHole ? 3.2 : 2.5) * disc;
    const double edge = std::min({position.x() - viewport.left(), viewport.right() - position.x(),
                                  position.y() - viewport.top(), viewport.bottom() - position.y()});
    if (edge <= -halo)
        return;
    const double fade = (1.85 + 2.65 * (1 - contrast)) * disc;
    const double limb = sun.depth < 0 ? std::hypot(projected.x, projected.y) * radius - radius : fade;
    const double strength = 0.46 + 0.54 * contrast;
    const double haloOpacity = strength * smoothRamp(-halo, fade, edge) * smoothRamp(-halo, disc * 1.85, limb);
    const double discOpacity = strength * smoothRamp(disc * 0.90, fade, edge) * smoothRamp(-disc / 4, disc * 1.5, limb);
    QRadialGradient glow(position, halo);
    glow.setColorAt(0, blackHole ? QColor(235, 110, 54, 62) : QColor(255, 190, 111, qRound(60 + 37 * contrast)));
    glow.setColorAt(0.46, blackHole ? QColor(170, 67, 75, 22) : QColor(249, 161, 79, qRound(24 + 28 * contrast)));
    glow.setColorAt(1, Qt::transparent);
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setOpacity(haloOpacity);
    painter.setBrush(glow);
    painter.drawEllipse(position, halo, halo);

    painter.setOpacity(discOpacity);
    if (blackHole) {
        const double span = 5.5 * disc;
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(position - QPointF(span / 2, span / 2), QSizeF(span, span)), blackHoleImage());
    } else {
        QRadialGradient surface(position, disc, position - QPointF(disc * 0.16, disc * 0.22));
        surface.setColorAt(0, QColor("#fff1cb"));
        surface.setColorAt(0.71, QColor("#f4cd88"));
        surface.setColorAt(1, QColor("#d18e4f"));
        painter.setBrush(surface);
        painter.drawEllipse(position, disc, disc);
    }
    painter.restore();
}

} // namespace

struct MapGlobe::TextureJob {
    std::atomic_bool obsolete{false};
    QMutex mutex;
    QVector<QImage> ready;
    QVector<QImage> basemap;
    MapGlobeDetail detail;
    bool finished = false;
};

MapGlobe::MapGlobe(QWidget& widget) : widget_(widget)
{
    texturePoll_.setInterval(32);
    QObject::connect(&texturePoll_, &QTimer::timeout, &widget_, [this] { receiveTexture(); });
    detailDelay_.setSingleShot(true);
    detailDelay_.setInterval(125);
    QObject::connect(&detailDelay_, &QTimer::timeout, &widget_, [this] {
        updateDetail();
        if (!usesAcceleratedSurface())
            update();
    });
    reset();
}

MapGlobe::~MapGlobe()
{
    cancelTexture();
}

void MapGlobe::enableAcceleration(PaintSurface paint)
{
#ifdef CONSTITUTION_GLOBE_OPENGL
    surface_ = MapGlobeSurface::create(widget_, std::move(paint));
    if (surface_) {
        resizeSurface();
        surface_->show();
    }
#else
    Q_UNUSED(paint);
#endif
}

bool MapGlobe::usesAcceleratedSurface() const
{
    return surface_ && !surface_->isHidden();
}

void MapGlobe::resizeSurface()
{
    if (surface_)
        surface_->setGeometry(widget_.rect());
}

void MapGlobe::update()
{
    if (usesAcceleratedSurface())
        surface_->update();
    else
        widget_.update();
}

void MapGlobe::cancelTexture()
{
    texturePoll_.stop();
    detailDelay_.stop();
    if (textureJob_)
        textureJob_->obsolete.store(true, std::memory_order_relaxed);
    textureJob_.reset();
    cancelDetail();
}

void MapGlobe::cancelDetail()
{
    if (detailJob_)
        detailJob_->obsolete.store(true, std::memory_order_relaxed);
    detailJob_.reset();
}

void MapGlobe::setScene(std::shared_ptr<const MapTileScene> scene, bool replaceLayer)
{
    cancelTexture();
    if (replaceLayer)
        textures_.clear();
    detail_ = {};
    detailViewRadius_ = 0;
    frame_ = {};
    scene_ = std::move(scene);
    const auto job = textureJob_ = std::make_shared<TextureJob>();
    // The worker owns its inputs and result. It never touches the widget or this renderer.
    globeTexturePool().start(QRunnable::create([scene = scene_, job, needsBasemap = basemap_.isEmpty()] {
        if (needsBasemap) {
            auto levels = globeLevels(rasterGlobe(*scene, job->obsolete, worldBounds, 1280 / globeAtlasWidth, 1, true),
                                      job->obsolete);
            if (job->obsolete.load(std::memory_order_relaxed))
                return;
            const QMutexLocker lock(&job->mutex);
            job->basemap = std::move(levels);
        }
        auto levels = globeLevels(rasterGlobe(*scene, job->obsolete, worldBounds, overviewWidth / globeAtlasWidth, 1),
                                  job->obsolete);
        if (job->obsolete.load(std::memory_order_relaxed))
            return;
        const QMutexLocker lock(&job->mutex);
        job->ready = std::move(levels);
        job->finished = true;
    }));
    texturePoll_.start();
}

bool MapGlobe::waitingForTexture() const
{
    return bool(textureJob_) && textures_.isEmpty();
}

void MapGlobe::receiveTexture()
{
    bool changed = false;
    if (textureJob_) {
        const auto job = textureJob_;
        const QMutexLocker lock(&job->mutex);
        if (!job->basemap.isEmpty()) {
            basemap_ = std::move(job->basemap);
            changed = true;
        }
        if (job->finished) {
            if (!job->ready.isEmpty())
                textures_ = std::move(job->ready);
            textureJob_.reset();
            detailDelay_.start();
            changed = true;
        }
    }
    if (detailJob_) {
        const auto job = detailJob_;
        const QMutexLocker lock(&job->mutex);
        if (job->finished) {
            if (!job->detail.image.isNull()) {
                detail_ = std::move(job->detail);
                changed = true;
            }
            detailJob_.reset();
        }
    }
    if (!textureJob_ && !detailJob_)
        texturePoll_.stop();
    if (changed) {
        frame_ = {};
        update();
    }
}

void MapGlobe::updateDetail()
{
    const double targetScale = detailDensity * radius() * widget_.devicePixelRatioF() / degrees;
    const double overviewScale = overviewWidth / globeAtlasWidth;
    if (!scene_ || textureJob_ || targetScale <= overviewScale) {
        cancelDetail();
        return;
    }

    QRectF visible;
    const QRectF viewport(widget_.rect());
    bool found = false;
    for (int y = 0; y <= 8; ++y) {
        for (int x = 0; x <= 8; ++x) {
            const auto point = unproject({viewport.width() * x / 8, viewport.height() * y / 8});
            if (!point)
                continue;
            if (!found)
                visible = {point->x, point->y, 0, 0};
            visible.setCoords(qMin(visible.left(), point->x), qMin(visible.top(), point->y),
                              qMax(visible.right(), point->x), qMax(visible.bottom(), point->y));
            found = true;
        }
    }
    if (visible.isEmpty())
        return;
    if (!detail_.image.isNull() && detail_.bounds.contains(visible)
        && detail_.image.width() / detail_.bounds.width() >= targetScale * .80) {
        cancelDetail();
        return;
    }

    // A margin lets the same native-detail image cover small rotations and zooms.
    const double padX = visible.width() * .18;
    const double padY = visible.height() * .18;
    const auto bounds = visible.adjusted(-padX, -padY, padX, padY).intersected(worldBounds);
    if (bounds.isEmpty())
        return;
    const double scale = std::min({targetScale, 4096 / qMax(bounds.width(), bounds.height()),
                                   std::sqrt(detailTexturePixelBudget / (bounds.width() * bounds.height()))});
    if (scale <= overviewScale)
        return;
    cancelDetail();
    const auto job = detailJob_ = std::make_shared<TextureJob>();
    globeTexturePool(true).start(QRunnable::create([scene = scene_, job, bounds, scale] {
        auto image = rasterGlobe(*scene, job->obsolete, bounds, scale, 1.55);
        if (job->obsolete.load(std::memory_order_relaxed))
            return;
        const QMutexLocker lock(&job->mutex);
        job->detail = {bounds, std::move(image)};
        job->finished = true;
    }));
    if (!texturePoll_.isActive())
        texturePoll_.start();
}

void MapGlobe::reset()
{
    center_ = {15, 45};
    zoom_ = 1.0;
}

void MapGlobe::spin(double degrees)
{
    if (zoom_ <= 1.1)
        center_.setX(std::remainder(center_.x() + degrees, 360));
}

void MapGlobe::centerOn(MapPoint reference)
{
    const auto position = map_reference_unproject(reference);
    center_ = {position.x, position.y};
}

void MapGlobe::fit(const QRectF& bounds)
{
    centerOn({bounds.center().x(), bounds.center().y()});
    const double angularRadius = qBound(0.0, qMax(bounds.width(), bounds.height()) * 0.65, 90.0) / degrees;
    zoom_ = 1.0 / qMax(1.0 / maximumZoom, std::sin(angularRadius));
}

QPointF MapGlobe::midpoint() const
{
    return QRectF(widget_.rect()).center();
}

double MapGlobe::radius() const
{
    return qMax(1.0, (qMin(widget_.width(), widget_.height()) - 24.0) / 2) * zoom_;
}

void MapGlobe::rotate(QPointF delta)
{
    const double step = degrees / radius();
    const double horizontal = step / qMax(0.25, std::cos(center_.y() / degrees));
    center_.setX(std::remainder(center_.x() - delta.x() * horizontal, 360));
    center_.setY(qBound(-90.0, center_.y() + delta.y() * step, 90.0));
}

void MapGlobe::zoomAt(double factor, QPointF pixel)
{
    const auto before = unproject(pixel);
    zoom_ = qBound(0.85, zoom_ * factor, maximumZoom);
    const auto after = unproject(pixel);
    if (before && after) {
        const auto a = map_reference_unproject(*before);
        const auto b = map_reference_unproject(*after);
        center_.setX(std::remainder(center_.x() + a.x - b.x, 360));
        center_.setY(qBound(-90.0, center_.y() + a.y - b.y, 90.0));
    }
}

std::optional<QPointF> MapGlobe::project(MapPoint reference) const
{
    const auto view = map_globe_projection({center_.x(), center_.y()});
    MapPoint disc;
    if (!map_globe_project(view, map_reference_unproject(reference), &disc))
        return {};
    return midpoint() + QPointF(disc.x, disc.y) * radius();
}

std::optional<MapPoint> MapGlobe::unproject(QPointF pixel) const
{
    const auto view = map_globe_projection({center_.x(), center_.y()});
    const auto disc = (pixel - midpoint()) / radius();
    MapPoint geographic;
    if (!map_globe_unproject(view, {disc.x(), disc.y()}, &geographic))
        return {};
    return map_reference_project(geographic.x, geographic.y);
}

QImage MapGlobe::renderFrame(QSize size, const QRect& area, MapGlobeProjection view,
                             MapGlobeDirection sun, double contrast) const
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return image;
    image.fill(Qt::transparent);
    const auto center = midpoint();
    const double distance = radius();
    const double stepX = area.width() / (double(size.width()) * distance);
    const double stepY = area.height() / (double(size.height()) * distance);
    const double pixel = qMax(stepX, stepY);
    const auto& atlas = textures_.isEmpty() ? basemap_ : textures_;
    const int sourceWidth = atlas.isEmpty() ? overviewWidth : atlas.first().width();
    const double texelsPerPixel = (sourceWidth / globeAtlasWidth) * degrees * pixel;
    const int lastLevel = qMax(0, static_cast<int>(atlas.size()) - 1);
    const int level = qBound(0, static_cast<int>(std::floor(std::log2(texelsPerPixel / 1.4))), lastLevel);
    const auto texture = atlas.value(level);
    const bool useDetail = !detail_.image.isNull()
        && detailDensity / (degrees * pixel) > overviewWidth / globeAtlasWidth;
    const double detailMargin = useDetail ? 5 * detail_.bounds.width() / detail_.image.width() : 0;
    const auto detailInterior = detail_.bounds.adjusted(detailMargin, detailMargin, -detailMargin, -detailMargin);
    const auto colorAt = [&](MapPoint point) {
        if (!useDetail || !detail_.bounds.contains(point.x, point.y))
            return sampleTexture(texture, point, worldBounds);
        const auto close = sampleTexture(detail_.image, point, detail_.bounds);
        if (detailInterior.contains(point.x, point.y))
            return close;
        // The overlap keeps coastlines continuous while the next detail image is drawn.
        const double edge = std::min({point.x - detail_.bounds.left(), detail_.bounds.right() - point.x,
                                      point.y - detail_.bounds.top(), detail_.bounds.bottom() - point.y});
        const double weight = smoothRamp(0, detailMargin, edge);
        const auto world = sampleTexture(texture, point, worldBounds);
        const auto blend = [weight](int before, int after) { return qRound(before + weight * (after - before)); };
        return qRgb(blend(qRed(world), qRed(close)), blend(qGreen(world), qGreen(close)), blend(qBlue(world), qBlue(close)));
    };
    const double left = 0.5 * stepX + (area.left() - center.x()) / distance;
    const double top = 0.5 * stepY + (area.top() - center.y()) / distance;
    const double edge = 1 + 0.5 * pixel;
    const double twilight = 0.52 - 0.30 * contrast;
    for (int y = 0; y < size.height(); ++y) {
        const double ny = top + y * stepY;
        if (std::abs(ny) >= edge)
            continue;
        const double reach = std::sqrt(edge * edge - ny * ny);
        auto* scan = reinterpret_cast<QRgb*>(image.scanLine(y));
        const int start = qMax(0, static_cast<int>(std::ceil((-reach - left) / stepX)));
        const int end = qMin(size.width(), static_cast<int>(std::floor((reach - left) / stepX)) + 1);
        for (int x = start; x < end; ++x) {
            const double nx = left + x * stepX;
            const double square = nx * nx + ny * ny;
            MapPoint disc{nx, ny};
            int alpha = 255;
            if (square > (1 - 0.5 * pixel) * (1 - 0.5 * pixel)) {
                const double length = std::sqrt(square);
                alpha = qRound(255 * qBound(0.0, 0.5 + (1 - length) / pixel, 1.0));
                if (length >= 1)
                    disc = {nx * 0.999999 / length, ny * 0.999999 / length};
            }
            MapPoint geographic;
            if (!map_globe_unproject(view, disc, &geographic))
                continue;
            const auto point = map_reference_project(geographic.x, geographic.y);
            const auto albedo = colorAt(point);
            const double depth = std::sqrt(qMax(0.0, 1 - square));
            const double lightAngle = nx * sun.x + ny * sun.y + depth * sun.depth;
            const double daylight = smoothRamp(-twilight, twilight, lightAngle);
            const double direct = 0.38 + daylight * (0.46 + 0.16 * std::max(0.0, lightAngle));
            const double light = 0.67 + contrast * (direct - 0.67);
            const double skyLight = 0.5 + contrast * (daylight - 0.5);
            const double limb = 1 - depth;
            const double haze = limb * limb * limb * limb * (0.22 + 0.78 * skyLight);
            const int red = qMin(255, qRound(qRed(albedo) * light + 29 * haze));
            const int green = qMin(255, qRound(qGreen(albedo) * light + 57 * haze + 5 * (1 - skyLight)));
            const int blue = qMin(255, qRound(qBlue(albedo) * light + 78 * haze + 15 * (1 - skyLight)));
            scan[x] = alpha == 255 ? qRgb(red, green, blue) : qPremultiply(qRgba(red, green, blue, alpha));
        }
    }
    return image;
}

void MapGlobe::paint(QPainter& painter, MapGlobeSurface* gpu, double elapsedDays, double contrast,
                    bool blackHoleSun, bool moving)
{
    const auto center = midpoint();
    const double distance = radius();
    if (detailViewCenter_ != center_ || detailViewSize_ != widget_.size() || detailViewRadius_ != distance
        || detailPixelRatio_ != widget_.devicePixelRatioF()) {
        detailViewCenter_ = center_;
        detailViewSize_ = widget_.size();
        detailViewRadius_ = distance;
        detailPixelRatio_ = widget_.devicePixelRatioF();
        detailDelay_.start();
    }
    QRadialGradient sky(center, qMax(distance * 1.25, widget_.width() * 0.5));
    sky.setColorAt(0, QColor("#203951"));
    sky.setColorAt(1, QColor("#101a2c"));
    painter.fillRect(widget_.rect(), sky);

    const auto view = map_globe_projection({center_.x(), center_.y()});
    const auto sun = map_globe_direction(view, map_solar_position(elapsedDays, 12 * sim::daysPerMonth));
    painter.setRenderHint(QPainter::Antialiasing);
    if (distance <= std::hypot(center.x(), center.y()) + 1) {
        const double atmosphere = distance + 8;
        QRadialGradient halo(center, atmosphere);
        halo.setColorAt(0, Qt::transparent);
        halo.setColorAt((distance - 1) / atmosphere, QColor(94, 160, 211, 48));
        halo.setColorAt(1, Qt::transparent);
        painter.setPen(Qt::NoPen);
        painter.setBrush(halo);
        painter.drawEllipse(center, atmosphere, atmosphere);
    }
    const auto drawSun = [&] { paintSun(painter, center, distance, widget_.rect(), sun, contrast, blackHoleSun); };
    if (sun.depth < 0)
        drawSun();

#ifdef CONSTITUTION_GLOBE_OPENGL
    const auto& atlas = textures_.isEmpty() ? basemap_ : textures_;
    const bool useDetail = detailDensity * distance * detailPixelRatio_ / degrees > overviewWidth / globeAtlasWidth;
    if (gpu && gpu->render(painter, center, distance, view, sun, contrast, atlas, useDetail ? &detail_ : nullptr)) {
        if (sun.depth >= 0)
            drawSun();
        return;
    }
#else
    Q_UNUSED(gpu);
#endif

    const double extent = distance + 2;
    const QRect area = QRectF(center.x() - extent, center.y() - extent, 2 * extent, 2 * extent)
        .toAlignedRect().intersected(widget_.rect());
    if (area.isEmpty())
        return;
    const double pixelBudget = moving || detailDelay_.isActive() ? movingPixelBudget : stillPixelBudget;
    const double sampleRatio = qMin(widget_.devicePixelRatioF(),
        std::sqrt(pixelBudget / (area.width() * double(area.height()))));
    const QSize size = area.size() * sampleRatio;
    if (size.isEmpty())
        return;
    if (frame_.size() != size || paintedArea_ != area || paintedCenter_ != center_ || paintedRadius_ != distance
        || paintedDay_ != elapsedDays || paintedContrast_ != contrast) {
        frame_ = renderFrame(size, area, view, sun, contrast);
        paintedArea_ = area;
        paintedCenter_ = center_;
        paintedRadius_ = distance;
        paintedDay_ = elapsedDays;
        paintedContrast_ = contrast;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(area, frame_);
    if (sun.depth >= 0)
        drawSun();
}
