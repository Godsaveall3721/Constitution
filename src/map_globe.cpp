#include "map_globe.h"
#include "map_tiles.h"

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
constexpr int textureWidth = 4096;
constexpr int textureHeight = 2080;
constexpr double textureScale = textureWidth / 360.0;
constexpr double maximumZoom = 8.0;

QImage globeTexture(const MapTileScene& scene, const std::atomic_bool& obsolete)
{
    QImage image(textureWidth, textureHeight, QImage::Format_RGB32);
    if (image.isNull())
        return image;
    image.fill(atlasSea);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(textureWidth / 2.0, textureHeight / 2.0);
    painter.scale(textureScale, textureScale);
    const double halfHeight = textureHeight / (2 * textureScale);
    paintAtlasScene(painter, scene, {-180, -halfHeight, 180, halfHeight}, obsolete);
    painter.end();
    return image;
}

QRgb sampleTexture(const QImage& texture, MapPoint point, double light)
{
    if (texture.isNull())
        return atlasSea;
    const double scale = texture.width() / 360.0;
    const double x = qBound(0.0, texture.width() / 2.0 + point.x * scale - 0.5, texture.width() - 1.0);
    const double y = qBound(0.0, texture.height() / 2.0 + point.y * scale - 0.5, texture.height() - 1.0);
    const int left = static_cast<int>(x);
    const int top = static_cast<int>(y);
    const int right = qMin(left + 1, texture.width() - 1);
    const auto* upper = reinterpret_cast<const QRgb*>(texture.constScanLine(top));
    const auto* lower = reinterpret_cast<const QRgb*>(texture.constScanLine(qMin(top + 1, texture.height() - 1)));
    const double fx = x - left;
    const double fy = y - top;
    const auto channel = [&](int (*component)(QRgb)) {
        const double a = component(upper[left]) * (1 - fx) + component(upper[right]) * fx;
        const double b = component(lower[left]) * (1 - fx) + component(lower[right]) * fx;
        return std::min(255, qRound(light * (a * (1 - fy) + b * fy)));
    };
    return qRgb(channel(qRed), channel(qGreen), channel(qBlue));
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
            const auto half = textures.last().scaled(textures.last().size() / 2,
                                                     Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            textures.append(half);
        }
        if (token->load(std::memory_order_relaxed))
            return;
        QMetaObject::invokeMethod(&widget_, [this, token, textures = std::move(textures)] {
            if (token->load(std::memory_order_relaxed))
                return;
            textures_ = textures;
            frame_ = {};
            widget_.update();
        }, Qt::QueuedConnection);
    }));
}

QImage MapGlobe::renderFrame(QSize size) const
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return image;
    image.fill(Qt::transparent);
    const auto view = map_globe_projection({center_.x(), center_.y()});
    const auto center = midpoint();
    const double stepX = widget_.width() / (double(size.width()) * radius());
    const double stepY = widget_.height() / (double(size.height()) * radius());
    const double texelsPerPixel = textureScale * degrees * qMax(stepX, stepY);
    const int lastLevel = qMax(0, static_cast<int>(textures_.size()) - 1);
    const auto texture = textures_.value(qBound(0, qRound(std::log2(texelsPerPixel)), lastLevel));
    const double left = 0.5 * stepX - center.x() / radius();
    const double top = 0.5 * stepY - center.y() / radius();
    for (int y = 0; y < size.height(); ++y) {
        const double ny = top + y * stepY;
        if (std::abs(ny) >= 1)
            continue;
        const double reach = std::sqrt(1 - ny * ny);
        auto* scan = reinterpret_cast<QRgb*>(image.scanLine(y));
        const int start = qMax(0, static_cast<int>(std::ceil((-reach - left) / stepX)));
        const int end = qMin(size.width(), static_cast<int>(std::floor((reach - left) / stepX)) + 1);
        for (int x = start; x < end; ++x) {
            const double nx = left + x * stepX;
            MapPoint geographic;
            if (!map_globe_unproject(view, {nx, ny}, &geographic))
                continue;
            const auto point = map_reference_project(geographic.x, geographic.y);
            const double depth = std::sqrt(qMax(0.0, 1 - nx * nx - ny * ny));
            const double light = qBound(0.76, 0.84 + 0.17 * depth - 0.07 * nx - 0.10 * ny, 1.06);
            scan[x] = sampleTexture(texture, point, light);
        }
    }
    return image;
}

void MapGlobe::paint(QPainter& painter)
{
    requestTexture();
    const auto center = midpoint();
    const double distance = radius();
    QRadialGradient sky(center, qMax(distance * 1.25, widget_.width() * 0.5));
    sky.setColorAt(0, QColor("#344c67"));
    sky.setColorAt(1, QColor("#121e31"));
    painter.fillRect(widget_.rect(), sky);

    const double sampleRatio = qMin(widget_.devicePixelRatioF(),
        920.0 / qMax(widget_.width(), widget_.height()));
    const QSize size = widget_.size() * sampleRatio;
    if (size.isEmpty())
        return;
    if (frame_.size() != size || paintedCenter_ != center_ || paintedRadius_ != distance) {
        frame_ = renderFrame(size);
        paintedCenter_ = center_;
        paintedRadius_ = distance;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(widget_.rect(), frame_);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor("#86a3bc"));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(center, distance, distance);
}
