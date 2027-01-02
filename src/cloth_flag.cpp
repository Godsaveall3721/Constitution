#include "cloth_flag.h"

#include <QGraphicsDropShadowEffect>
#include <QPainter>
#include <QPixmap>
#include <QVector3D>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {

constexpr int columns = 19;
constexpr int rows = 9;
constexpr int particles = columns * rows;
constexpr int constraintPasses = 6;
constexpr double stepSeconds = 1.0 / 120.0;

bool anchored(int index)
{
    return index % columns == 0;
}

struct Vertex {
    float x;
    float y;
    float depth;
    float u;
    float v;
    float light;
    float sheen;
};

float edge(const Vertex& a, const Vertex& b, float x, float y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

void paintTriangle(const Vertex& a, const Vertex& b, const Vertex& c,
                   const QImage& texture, QImage& frame, std::vector<float>& depth)
{
    const float area = edge(a, b, c.x, c.y);
    if (std::abs(area) < 0.001f)
        return;

    const int left = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int right = std::min(frame.width(), static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int top = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int bottom = std::min(frame.height(), static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
    const float inverseArea = 1.0f / area;

    for (int y = top; y < bottom; ++y) {
        auto* line = reinterpret_cast<QRgb*>(frame.scanLine(y));
        auto* depths = depth.data() + y * frame.width();
        for (int x = left; x < right; ++x) {
            const float wa = edge(b, c, x + 0.5f, y + 0.5f) * inverseArea;
            const float wb = edge(c, a, x + 0.5f, y + 0.5f) * inverseArea;
            const float wc = 1.0f - wa - wb;
            if (std::min({wa, wb, wc}) < -0.0001f)
                continue;

            const float z = wa * a.depth + wb * b.depth + wc * c.depth;
            if (z <= depths[x])
                continue;

            const float u = std::clamp(wa * a.u + wb * b.u + wc * c.u, 0.0f, 1.0f);
            const float v = std::clamp(wa * a.v + wb * b.v + wc * c.v, 0.0f, 1.0f);
            const auto* texels = reinterpret_cast<const QRgb*>(
                texture.constScanLine(static_cast<int>(v * (texture.height() - 1) + 0.5f)));
            const QRgb texel = texels[static_cast<int>(u * (texture.width() - 1) + 0.5f)];
            const int alpha = qAlpha(texel);
            if (alpha == 0)
                continue;
            depths[x] = z;

            const float light = wa * a.light + wb * b.light + wc * c.light;
            const float sheen = wa * a.sheen + wb * b.sheen + wc * c.sheen;
            const auto shade = [light, sheen, alpha](int channel) {
                const float lit = channel * light;
                return std::clamp(static_cast<int>(lit + (alpha - lit) * sheen + 0.5f), 0, alpha);
            };
            line[x] = qRgba(shade(qRed(texel)), shade(qGreen(texel)), shade(qBlue(texel)), alpha);
        }
    }
}

} // namespace

struct ClothFlag::Simulation {
    struct Link {
        int first;
        int second;
        float length;
        float stiffness;
    };

    explicit Simulation(float aspect) : height(aspect)
    {
        for (int row = 0; row < rows; ++row) {
            for (int col = 0; col < columns; ++col) {
                const float u = static_cast<float>(col) / (columns - 1);
                const float v = static_cast<float>(row) / (rows - 1);
                const int index = row * columns + col;
                const QVector3D rest(u, v * height, 0.0f);
                const QVector3D initial = rest + QVector3D(0.0f, 0.0f, 0.04f * u * std::sin(8.0f * u + v));
                positions[index] = previous[index] = initial;

                const auto connect = [&](int dx, int dy, float stiffness) {
                    if (col + dx < 0 || col + dx >= columns || row + dy >= rows)
                        return;
                    const QVector3D offset(static_cast<float>(dx) / (columns - 1),
                                           dy * height / (rows - 1), 0.0f);
                    links.push_back({index, (row + dy) * columns + col + dx, offset.length(), stiffness});
                };
                connect(1, 0, 1.0f);
                connect(0, 1, 1.0f);
                connect(1, 1, 0.72f);
                connect(-1, 1, 0.72f);
                connect(2, 0, 0.35f);
                connect(0, 2, 0.35f);
            }
        }
    }

    void step()
    {
        time += stepSeconds;
        const float gust = 1.0f + 0.25f * std::sin(2.1 * time);
        const float dtSquared = static_cast<float>(stepSeconds * stepSeconds);
        for (int i = 0; i < particles; ++i) {
            if (anchored(i))
                continue;
            const float u = static_cast<float>(i % columns) / (columns - 1);
            const float v = static_cast<float>(i / columns) / (rows - 1);
            const float flutter = 5.0f * std::sin(6.2 * time - 8.5f * u + 1.8f * v)
                + 2.0f * std::sin(11.0 * time - 16.0f * u - 2.0f * v);
            const QVector3D acceleration(2.1f * gust, 0.32f, flutter * (0.4f + 0.6f * u));
            const auto current = positions[i];
            positions[i] += (current - previous[i]) * 0.985f + acceleration * dtSquared;
            previous[i] = current;
        }

        for (int pass = 0; pass < constraintPasses; ++pass) {
            for (const auto& link : links) {
                const float firstWeight = anchored(link.first) ? 0.0f : 1.0f;
                const float secondWeight = anchored(link.second) ? 0.0f : 1.0f;
                const QVector3D delta = positions[link.second] - positions[link.first];
                const float length = delta.length();
                const float totalWeight = firstWeight + secondWeight;
                if (totalWeight == 0.0f || length < 0.00001f)
                    continue;
                const auto correction = delta * (link.stiffness * (length - link.length) / (totalWeight * length));
                positions[link.first] += correction * firstWeight;
                positions[link.second] -= correction * secondWeight;
            }
        }
    }

    std::array<QVector3D, particles> positions;
    std::array<QVector3D, particles> previous;
    std::vector<Link> links;
    float height;
    double time = 0.0;
};

ClothFlag::ClothFlag(const QPixmap& flag, QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("clothFlag"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* shadow = new QGraphicsDropShadowEffect(this);
    shadow->setOffset(3, 4);
    shadow->setBlurRadius(8);
    shadow->setColor(QColor(0, 0, 0, 145));
    setGraphicsEffect(shadow);
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, &ClothFlag::advance);
    setArtwork(flag);
}

ClothFlag::~ClothFlag() = default;

void ClothFlag::setArtwork(const QPixmap& flag)
{
    timer_.stop();
    texture_ = flag.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    cloth_ = flag.isNull() ? nullptr : std::make_unique<Simulation>(float(flag.height()) / flag.width());
    pendingTime_ = 0.0;
    if (cloth_ && isVisible()) {
        clock_.start();
        timer_.start();
    }
    update();
}

void ClothFlag::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (!texture_.isNull()) {
        clock_.start();
        timer_.start();
    }
}

void ClothFlag::hideEvent(QHideEvent* event)
{
    timer_.stop();
    pendingTime_ = 0.0;
    QWidget::hideEvent(event);
}

void ClothFlag::advance()
{
    const auto elapsed = clock_.restart();
    if (window()->isMinimized())
        return;
    pendingTime_ += std::min(0.067, elapsed / 1000.0);
    while (pendingTime_ >= stepSeconds) {
        cloth_->step();
        pendingTime_ -= stepSeconds;
    }
    update();
}

void ClothFlag::paintEvent(QPaintEvent*)
{
    if (texture_.isNull())
        return;

    render();
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(rect(), frame_);
}

void ClothFlag::render()
{
    // Bound per-frame raster work for a large or high-DPI preview.
    constexpr double rasterBudget = 420000.0;
    const double canvasPixels = std::max(1.0, double(width()) * height());
    const qreal sampling = std::min(std::max<qreal>(2.0, devicePixelRatioF()), std::sqrt(rasterBudget / canvasPixels));
    const QSize extent = (size() * sampling).expandedTo(QSize(1, 1));
    if (frame_.size() != extent) {
        frame_ = QImage(extent, QImage::Format_ARGB32_Premultiplied);
        depth_.resize(static_cast<std::size_t>(extent.width()) * extent.height());
    }
    frame_.fill(Qt::transparent);
    std::fill(depth_.begin(), depth_.end(), -std::numeric_limits<float>::infinity());

    const float scale = std::min(extent.width() / 1.10f, extent.height() / (cloth_->height + 0.18f));
    const float left = (extent.width() - scale) * 0.5f;
    const float top = (extent.height() - (cloth_->height + 0.10f) * scale) * 0.5f;
    const auto& mesh = cloth_->positions;
    const auto view = QVector3D(-0.22f, 0.48f, 1.0f).normalized();
    const auto key = QVector3D(-0.55f, -0.66f, 0.95f).normalized();
    const auto fill = QVector3D(0.62f, 0.32f, 0.78f).normalized();
    const auto halfway = (view + key).normalized();
    std::array<Vertex, particles> vertices;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < columns; ++col) {
            const int i = row * columns + col;
            const auto across = mesh[row * columns + std::min(col + 1, columns - 1)]
                - mesh[row * columns + std::max(col - 1, 0)];
            const auto down = mesh[std::min(row + 1, rows - 1) * columns + col]
                - mesh[std::max(row - 1, 0) * columns + col];
            auto normal = QVector3D::crossProduct(across, down).normalized();
            const bool back = QVector3D::dotProduct(normal, view) < 0.0f;
            if (back)
                normal = -normal;
            const float diffuse = std::max(0.0f, QVector3D::dotProduct(normal, key));
            const float bounce = std::max(0.0f, QVector3D::dotProduct(normal, fill));
            const float light = std::min(1.07f, (back ? 0.50f : 0.56f) + 0.49f * diffuse + 0.10f * bounce);
            const float facing = std::max(0.0f, QVector3D::dotProduct(normal, halfway));
            const float sheen = 0.16f * std::pow(facing, 12.0f);
            const auto& point = mesh[i];
            vertices[i] = {left + (point.x() + 0.22f * point.z()) * scale,
                           top + (point.y() - 0.48f * point.z()) * scale,
                           point.z(), static_cast<float>(col) / (columns - 1),
                           static_cast<float>(row) / (rows - 1), light, sheen};
        }
    }

    for (int row = 0; row < rows - 1; ++row) {
        for (int col = 0; col < columns - 1; ++col) {
            const int i = row * columns + col;
            paintTriangle(vertices[i], vertices[i + 1], vertices[i + columns], texture_, frame_, depth_);
            paintTriangle(vertices[i + 1], vertices[i + columns + 1], vertices[i + columns], texture_, frame_, depth_);
        }
    }
}
