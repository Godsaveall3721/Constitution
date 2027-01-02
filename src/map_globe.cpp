#include "map_globe.h"
#include "campaign.h"
#include "map_tiles.h"
#ifdef CONSTITUTION_GLOBE_OPENGL
#include "map_globe_gl.h"
#endif

#include <QMetaObject>
#include <QPainter>
#include <QRadialGradient>
#include <QRunnable>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr double degrees = 180.0 / 3.14159265358979323846;
constexpr int textureWidth = 5120;
constexpr int textureHeight = 2600;
constexpr double textureScale = textureWidth / 360.0;
constexpr double maximumZoom = 8.0;
constexpr double framePixelBudget = 600000;
constexpr QRgb globeSea = 0xff729dbc;

double smoothRamp(double from, double to, double value)
{
    const double t = qBound(0.0, (value - from) / (to - from), 1.0);
    return t * t * (3 - 2 * t);
}

QImage globeTexture(const MapTileScene& scene, const std::atomic_bool& obsolete)
{
    QImage image(textureWidth, textureHeight, QImage::Format_RGBX8888);
    if (image.isNull())
        return image;
    image.fill(QColor::fromRgb(globeSea));
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(textureWidth / 2.0, textureHeight / 2.0);
    painter.scale(textureScale, textureScale);
    const double halfHeight = textureHeight / (2 * textureScale);
    paintAtlasScene(painter, scene, {-180, -halfHeight, 180, halfHeight}, obsolete, 2.25);
    painter.end();
    return image;
}

QRgb sampleTexture(const QImage& texture, MapPoint point)
{
    if (texture.isNull())
        return globeSea;
    const double scale = texture.width() / 360.0;
    const double x = qBound(0.0, texture.width() / 2.0 + point.x * scale - 0.5, texture.width() - 1.0);
    const double y = qBound(0.0, texture.height() / 2.0 + point.y * scale - 0.5, texture.height() - 1.0);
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

void paintSun(QPainter& painter, QPointF center, double radius, const QRectF& viewport,
              MapGlobeDirection sun, double contrast)
{
    MapPoint projected;
    if (!map_solar_project(sun, &projected))
        return;
    const QPointF position = center + QPointF(projected.x, projected.y) * radius;
    const double disc = qBound(9.0, 0.032 * qMin(viewport.width(), viewport.height()), 20.0);
    const double halo = 2.5 * disc;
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
    glow.setColorAt(0, QColor(255, 190, 111, qRound(60 + 37 * contrast)));
    glow.setColorAt(0.46, QColor(249, 161, 79, qRound(24 + 28 * contrast)));
    glow.setColorAt(1, Qt::transparent);
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setOpacity(haloOpacity);
    painter.setBrush(glow);
    painter.drawEllipse(position, halo, halo);

    QRadialGradient surface(position, disc, position - QPointF(disc * 0.16, disc * 0.22));
    surface.setColorAt(0, QColor("#fff1cb"));
    surface.setColorAt(0.71, QColor("#f4cd88"));
    surface.setColorAt(1, QColor("#d18e4f"));
    painter.setOpacity(discOpacity);
    painter.setBrush(surface);
    painter.drawEllipse(position, disc, disc);
    painter.restore();
}

} // namespace

MapGlobe::MapGlobe(QWidget& widget) : widget_(widget)
{
    worker_.setMaxThreadCount(1);
    reset();
}

MapGlobe::~MapGlobe()
{
    if (obsolete_)
        obsolete_->store(true, std::memory_order_relaxed);
    worker_.clear();
    worker_.waitForDone();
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

void MapGlobe::setScene(std::shared_ptr<const MapTileScene> scene)
{
    if (obsolete_)
        obsolete_->store(true, std::memory_order_relaxed);
    worker_.clear();
    obsolete_.reset();
    scene_ = std::move(scene);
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
    const double angularRadius = qBound(1.0, qMax(bounds.width(), bounds.height()) * 0.65, 90.0) / degrees;
    zoom_ = qMin(maximumZoom, 1 / std::sin(angularRadius));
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

void MapGlobe::requestTexture()
{
    if (!scene_ || obsolete_)
        return;
    const auto scene = scene_;
    const auto token = obsolete_ = std::make_shared<std::atomic_bool>(false);
    worker_.start(QRunnable::create([this, scene, token] {
        QVector<QImage> textures{globeTexture(*scene, *token)};
        while (textures.last().width() > 512 && !token->load(std::memory_order_relaxed)) {
            auto half = textures.last().scaled(textures.last().size() / 2,
                                               Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            textures.append(half.convertToFormat(QImage::Format_RGBX8888));
        }
        if (token->load(std::memory_order_relaxed))
            return;
        QMetaObject::invokeMethod(&widget_, [this, token, textures = std::move(textures)]() mutable {
            if (token->load(std::memory_order_relaxed))
                return;
            textures_ = std::move(textures);
            frame_ = {};
            update();
        }, Qt::QueuedConnection);
    }));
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
    const double texelsPerPixel = textureScale * degrees * pixel;
    const int lastLevel = qMax(0, static_cast<int>(textures_.size()) - 1);
    const int level = qBound(0, static_cast<int>(std::floor(std::log2(texelsPerPixel / 1.4))), lastLevel);
    const auto texture = textures_.value(level);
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
            const auto albedo = sampleTexture(texture, map_reference_project(geographic.x, geographic.y));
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

void MapGlobe::paint(QPainter& painter, MapGlobeSurface* gpu, double elapsedDays, double contrast)
{
    requestTexture();
    const auto center = midpoint();
    const double distance = radius();
    QRadialGradient sky(center, qMax(distance * 1.25, widget_.width() * 0.5));
    sky.setColorAt(0, QColor("#203951"));
    sky.setColorAt(1, QColor("#101a2c"));
    painter.fillRect(widget_.rect(), sky);

    const auto view = map_globe_projection({center_.x(), center_.y()});
    const auto sun = map_globe_direction(view, map_solar_position(elapsedDays, 12 * sim::daysPerMonth));
    painter.setRenderHint(QPainter::Antialiasing);
    const double atmosphere = distance + 8;
    QRadialGradient halo(center, atmosphere);
    halo.setColorAt(0, Qt::transparent);
    halo.setColorAt((distance - 1) / atmosphere, QColor(94, 160, 211, 48));
    halo.setColorAt(1, Qt::transparent);
    painter.setPen(Qt::NoPen);
    painter.setBrush(halo);
    painter.drawEllipse(center, atmosphere, atmosphere);
    const auto drawSun = [&] { paintSun(painter, center, distance, widget_.rect(), sun, contrast); };
    if (sun.depth < 0)
        drawSun();

#ifdef CONSTITUTION_GLOBE_OPENGL
    if (gpu && gpu->render(painter, center, distance, view, sun, contrast, textures_)) {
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
    const double sampleRatio = qMin(widget_.devicePixelRatioF(),
        std::sqrt(framePixelBudget / (area.width() * double(area.height()))));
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
