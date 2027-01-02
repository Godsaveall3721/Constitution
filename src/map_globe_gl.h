#pragma once

#include "map_globe.h"

#include <QOpenGLWidget>

class QOpenGLExtraFunctions;
class QOpenGLShaderProgram;

class MapGlobeSurface final : public QOpenGLWidget {
public:
    static std::unique_ptr<MapGlobeSurface> create(QWidget& parent, MapGlobe::PaintSurface paint);
    ~MapGlobeSurface() override;

    bool render(QPainter& painter, QPointF center, double radius, MapGlobeProjection view,
                MapGlobeDirection sun, double contrast, const QVector<QImage>& atlas, const MapGlobeDetail* detail);

protected:
    void initializeGL() override;
    void paintGL() override;
    void showEvent(QShowEvent* event) override;

private:
    MapGlobeSurface(QWidget& parent, MapGlobe::PaintSurface paint);
    void release();
    void fallBack();
    void uploadAtlas(const QVector<QImage>& atlas);
    void uploadTexture(const QImage& image);

    MapGlobe::PaintSurface paint_;
    QOpenGLExtraFunctions* gl_ = nullptr;
    std::unique_ptr<QOpenGLShaderProgram> program_;
    GLuint vao_ = 0;
    GLuint texture_ = 0;
    GLuint detailTexture_ = 0;
    GLint maximumTextureSize_ = 0;
    qint64 atlasKey_ = 0;
    qint64 detailKey_ = 0;
    QSize atlasSize_;
};
