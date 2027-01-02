#pragma once

#include "map_geometry.h"

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QTimer>
#include <QVector>

#include <functional>
#include <memory>
#include <optional>

class QPainter;
class QWidget;
class MapGlobeSurface;
struct MapTileScene;

inline constexpr double globeAtlasWidth = 360;
inline constexpr double globeAtlasHeight = 184;

struct MapGlobeDetail {
    QRectF bounds;
    QImage image;
};

class MapGlobe {
public:
    using PaintSurface = std::function<void(QPainter&, MapGlobeSurface*)>;

    explicit MapGlobe(QWidget& widget);
    ~MapGlobe();

    void enableAcceleration(PaintSurface paint);
    bool usesAcceleratedSurface() const;
    void resizeSurface();
    void update();
    void setScene(std::shared_ptr<const MapTileScene> scene, bool replaceLayer);
    bool waitingForTexture() const;
    void reset();
    void spin(double degrees);
    void centerOn(MapPoint reference);
    void fit(const QRectF& bounds);
    void rotate(QPointF delta);
    void zoomAt(double factor, QPointF pixel);
    std::optional<QPointF> project(MapPoint reference) const;
    std::optional<MapPoint> unproject(QPointF pixel) const;
    double radius() const;
    void paint(QPainter& painter, MapGlobeSurface* gpu, double elapsedDays, double contrast,
               bool blackHoleSun, bool moving = false);

private:
    struct TextureJob;
    QPointF midpoint() const;
    void cancelTexture();
    void cancelDetail();
    void receiveTexture();
    void updateDetail();
    QImage renderFrame(QSize size, const QRect& area, MapGlobeProjection view,
                       MapGlobeDirection sun, double contrast) const;

    QWidget& widget_;
    std::unique_ptr<QWidget> surface_;
    QTimer texturePoll_;
    QTimer detailDelay_;
    std::shared_ptr<const MapTileScene> scene_;
    std::shared_ptr<TextureJob> textureJob_;
    std::shared_ptr<TextureJob> detailJob_;
    QVector<QImage> basemap_;
    QVector<QImage> textures_;
    MapGlobeDetail detail_;
    QPointF detailViewCenter_;
    QSize detailViewSize_;
    double detailViewRadius_ = 0;
    double detailPixelRatio_ = 0;
    QImage frame_;
    QPointF center_;
    double zoom_ = 1.0;
    QPointF paintedCenter_;
    QRect paintedArea_;
    double paintedRadius_ = 0;
    double paintedDay_ = -1;
    double paintedContrast_ = 0;
};
