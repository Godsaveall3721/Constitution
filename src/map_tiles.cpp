#include "map_tiles.h"

#include <QMetaObject>
#include <QPainter>
#include <QRunnable>
#include <QThread>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int tileSize = 320;
constexpr int padding = 4;
constexpr QRgb sea = 0xffe1edf4u;

void paintLandOutline(QPainter& painter, const QPainterPath& path, const QImage& tile, QRgb color)
{
    const auto ratio = tile.devicePixelRatio();
    const auto toPixels = painter.worldTransform() * QTransform::fromScale(ratio, ratio);
    const auto bounds = toPixels.mapRect(path.boundingRect()).adjusted(-3, -3, 3, 3)
        .intersected(QRectF(tile.rect())).toAlignedRect();
    if (bounds.isEmpty())
        return;
    QImage land(bounds.size(), QImage::Format_Alpha8);
    QImage expanded(bounds.size(), QImage::Format_Alpha8);
    QImage closed(bounds.size(), QImage::Format_Alpha8);
    QImage outline(bounds.size(), QImage::Format_Alpha8);
    QImage ink(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (land.isNull() || expanded.isNull() || closed.isNull() || outline.isNull() || ink.isNull())
        return;
    land.fill(0);
    {
        QPainter mask(&land);
        mask.setRenderHint(QPainter::Antialiasing);
        mask.setWorldTransform(toPixels * QTransform::fromTranslate(-bounds.x(), -bounds.y()));
        mask.fillPath(path, Qt::white);
    }
    const auto width = static_cast<size_t>(land.width());
    const auto height = static_cast<size_t>(land.height());
    map_atlas_outline_mask(land.constBits(), expanded.bits(), closed.bits(), outline.bits(),
                           width, height, static_cast<size_t>(land.bytesPerLine()));

    for (int y = 0; y < ink.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(ink.scanLine(y));
        const auto* opacity = outline.constScanLine(y);
        for (int x = 0; x < ink.width(); ++x) {
            const int alpha = qAlpha(color) * opacity[x] / 255;
            row[x] = qPremultiply((color & 0x00ffffffu) | (static_cast<QRgb>(alpha) << 24));
        }
    }
    ink.setDevicePixelRatio(ratio);
    painter.save();
    painter.resetTransform();
    painter.drawImage(QPointF(bounds.x() / ratio, bounds.y() / ratio), ink);
    painter.restore();
}

} // namespace

void MapTileScene::add(const QPainterPath& path, MapAtlasRole role, MapAtlasFocus focus,
                       QRgb tint, bool reference)
{
    if (path.isEmpty())
        return;
    const QRectF bounds = path.boundingRect();
    features.append({{bounds.left(), bounds.top(), bounds.right(), bounds.bottom()},
                     role, focus, tint, 1, reference});
    paths.append(path);
}

void paintAtlasPath(QPainter& painter, const QPainterPath& path, MapAtlasStyle style)
{
    if (style.stroke_width > 0) {
        QPen pen(QColor::fromRgba(style.stroke), style.stroke_width,
                 style.dashed ? Qt::DashLine : Qt::SolidLine);
        pen.setCosmetic(true);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
    } else {
        painter.setPen(Qt::NoPen);
    }
    painter.setBrush(style.fill ? QBrush(QColor::fromRgba(style.fill)) : QBrush(Qt::NoBrush));
    painter.drawPath(path);
}

MapTileCache::MapTileCache(QWidget& widget)
    : widget_(widget), obsolete_(std::make_shared<std::atomic_bool>(false))
{
    workers_.setMaxThreadCount(qBound(1, QThread::idealThreadCount() - 1, 4));
}

MapTileCache::~MapTileCache()
{
    obsolete_->store(true, std::memory_order_relaxed);
    workers_.clear();
    workers_.waitForDone();
}

void MapTileCache::advanceGrid(double scale, qreal pixelRatio)
{
    obsolete_->store(true, std::memory_order_relaxed);
    workers_.clear();
    pending_.clear();
    obsolete_ = std::make_shared<std::atomic_bool>(false);
    if (!current_.images.isEmpty() && (current_.complete || preview_.images.isEmpty()))
        preview_ = std::move(current_);
    current_ = {scale, pixelRatio, {}};
}

void MapTileCache::setScene(MapTileScene scene)
{
    advanceGrid(current_.scale, current_.pixelRatio);
    scene_ = std::make_shared<const MapTileScene>(std::move(scene));
}

void MapTileCache::drawGrid(QPainter& painter, const QRect& rect, MapTransform view, const Grid& grid)
{
    if (grid.images.isEmpty())
        return;

    const double side = tileSize * view.scale / grid.scale;
    const int inset = qRound(padding * grid.pixelRatio);
    const int sourceSize = qRound(tileSize * grid.pixelRatio);
    const QRectF source(inset, inset, sourceSize, sourceSize);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, view.scale != grid.scale);
    for (auto it = grid.images.cbegin(); it != grid.images.cend(); ++it) {
        const QRectF target(it.key().first * side + view.offset_x,
                            it.key().second * side + view.offset_y, side, side);
        if (target.intersects(QRectF(rect)))
            painter.drawImage(target, it.value(), source);
    }
}

void MapTileCache::paint(QPainter& painter, const QRect& rect, MapTransform view, qreal pixelRatio)
{
    painter.fillRect(rect, QColor::fromRgb(sea));
    if (!scene_ || !rect.isValid())
        return;
    if (current_.scale != view.scale || current_.pixelRatio != pixelRatio)
        advanceGrid(view.scale, pixelRatio);

    const int left = static_cast<int>(std::floor((rect.left() - view.offset_x) / tileSize));
    const int right = static_cast<int>(std::floor((rect.right() - view.offset_x) / tileSize));
    const int top = static_cast<int>(std::floor((rect.top() - view.offset_y) / tileSize));
    const int bottom = static_cast<int>(std::floor((rect.bottom() - view.offset_y) / tileSize));

    QVector<Tile> missing;
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            const Tile tile{x, y};
            if (!current_.images.contains(tile))
                missing.append(tile);
        }
    }

    current_.complete = missing.isEmpty();
    if (current_.complete)
        preview_.images.clear();
    drawGrid(painter, rect, view, preview_);
    drawGrid(painter, rect, view, current_);

    // Keep one tile of history past each edge so a short reversal can reuse its images.
    if (current_.images.size() > (right - left + 3) * (bottom - top + 3)) {
        for (auto it = current_.images.begin(); it != current_.images.end();) {
            const auto key = it.key();
            if (key.first < left - 1 || key.first > right + 1
                || key.second < top - 1 || key.second > bottom + 1)
                it = current_.images.erase(it);
            else
                ++it;
        }
    }

    const QPointF midpoint((rect.center().x() - view.offset_x) / tileSize - .5,
                           (rect.center().y() - view.offset_y) / tileSize - .5);
    const auto distance = [midpoint](const Tile& tile) {
        return std::abs(tile.first - midpoint.x()) + std::abs(tile.second - midpoint.y());
    };
    std::sort(missing.begin(), missing.end(), [&](const Tile& a, const Tile& b) {
        return distance(a) < distance(b);
    });
    for (const auto& tile : missing) {
        if (pending_.size() >= workers_.maxThreadCount() * 2)
            break;
        if (!pending_.contains(tile))
            request(tile);
    }
}

void MapTileCache::request(Tile tile)
{
    pending_.insert(tile);
    const auto token = obsolete_;
    const auto scene = scene_;
    const auto scale = current_.scale;
    const auto pixelRatio = current_.pixelRatio;
    workers_.start(QRunnable::create([this, tile, token, scene, scale, pixelRatio] {
        if (token->load(std::memory_order_relaxed))
            return;
        auto image = rasterize(*scene, tile, scale, pixelRatio, *token);
        if (token->load(std::memory_order_relaxed))
            return;
        // The widget is alive until this cache joins its pool. Qt discards queued work on widget destruction.
        QMetaObject::invokeMethod(&widget_, [this, tile, token, image = std::move(image)] {
            if (token != obsolete_)
                return;
            pending_.remove(tile);
            current_.images.insert(tile, image);
            widget_.update();
        }, Qt::QueuedConnection);
    }));
}

QImage MapTileCache::rasterize(const MapTileScene& scene, Tile tile, double scale, qreal pixelRatio,
                               const std::atomic_bool& obsolete)
{
    const int inset = qRound(padding * pixelRatio);
    const int width = qRound(tileSize * pixelRatio) + 2 * inset;
    QImage image(width, width, QImage::Format_RGB32);
    if (image.isNull())
        return image;
    image.setDevicePixelRatio(pixelRatio);
    image.fill(sea);

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    const double x = tile.first * double(tileSize) - inset / pixelRatio;
    const double y = tile.second * double(tileSize) - inset / pixelRatio;
    painter.setWorldTransform(QTransform(scale, 0, 0, scale, -x, -y));
    const MapBounds viewport{x / scale, y / scale, (x + width / pixelRatio) / scale,
                             (y + width / pixelRatio) / scale};
    struct Context {
        QPainter& painter;
        const QImage& tile;
        const MapTileScene& scene;
        const std::atomic_bool& obsolete;
    } context{painter, image, scene, obsolete};
    map_atlas_render(scene.features.constData(), static_cast<size_t>(scene.features.size()), viewport,
        [](size_t index, MapAtlasStyle style, void* data) {
            const auto& context = *static_cast<Context*>(data);
            if (context.obsolete.load(std::memory_order_relaxed))
                return;
            auto path = context.scene.paths.at(static_cast<int>(index));
            // Detach so Qt's lazy raster path cache belongs to this worker.
            const auto fillRule = path.fillRule();
            path.setFillRule(fillRule == Qt::OddEvenFill ? Qt::WindingFill : Qt::OddEvenFill);
            path.setFillRule(fillRule);
            const auto role = context.scene.features.at(static_cast<int>(index)).role;
            if (role == MAP_ATLAS_SOVEREIGN_LINES || role == MAP_ATLAS_PROVINCE_LINES)
                paintLandOutline(context.painter, path, context.tile, style.stroke);
            else
                paintAtlasPath(context.painter, path, style);
        }, &context);
    painter.end();
    return image;
}
