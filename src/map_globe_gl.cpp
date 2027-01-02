#include "map_globe_gl.h"

#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>

#include <array>
#include <cmath>
#include <utility>

namespace {

constexpr double fullTurnRadians = 6.28318530717958647692;

constexpr auto vertexSource = R"glsl(
void main()
{
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

constexpr auto fragmentSource = R"glsl(
uniform vec2 pixelSize;
uniform float framebufferHeight;
uniform vec2 center;
uniform float radius;
uniform vec3 view;
uniform vec3 sun;
uniform float contrast;
uniform sampler2D atlas;
uniform bool hasAtlas;
uniform sampler2D detailAtlas;
uniform bool hasDetail;
uniform vec4 detailBounds;
uniform vec2 atlasScale;
uniform float baseLod;
uniform vec2 referenceBands[19];
out vec4 color;

void main()
{
    vec2 screen = vec2(gl_FragCoord.x, framebufferHeight - gl_FragCoord.y) * pixelSize;
    vec2 disc = (screen - center) / radius;
    float distanceToCenter = length(disc);
    float alpha = clamp(0.5 + (1.0 - distanceToCenter) * radius / max(pixelSize.x, pixelSize.y), 0.0, 1.0);
    if (alpha <= 0.0)
        discard;

    disc *= min(1.0, 0.999999 / max(distanceToCenter, 0.000001));
    float depth = sqrt(max(0.0, 1.0 - dot(disc, disc)));
    float latitude = degrees(asin(clamp(depth * view.y - disc.y * view.z, -1.0, 1.0)));
    float forward = depth * view.z + disc.y * view.y;
    float longitude = mod(view.x + degrees(atan(disc.x, forward)) + 180.0, 360.0) - 180.0;
    float band = abs(latitude) * 0.2;
    int index = min(int(band), 17);
    vec2 reference = mix(referenceBands[index], referenceBands[index + 1], band - float(index));
    vec2 point = vec2(longitude * reference.x, sign(latitude) * reference.y);
    vec2 uv = 0.5 + point * atlasScale;
    float lod = baseLod + 0.55 * (1.0 - smoothstep(0.05, 0.65, depth));
    vec3 surface = hasAtlas ? textureLod(atlas, uv, lod).rgb : vec3(114.0, 157.0, 188.0) / 255.0;
    if (hasDetail) {
        vec2 detailUv = (point - detailBounds.xy) / detailBounds.zw;
        vec2 edge = min(detailUv, 1.0 - detailUv) * vec2(textureSize(detailAtlas, 0));
        float detailWeight = smoothstep(0.0, 5.0, min(edge.x, edge.y));
        if (detailWeight > 0.0)
            surface = mix(surface, textureLod(detailAtlas, detailUv, 0.0).rgb, detailWeight);
    }

    float incidence = dot(vec3(disc, depth), sun);
    float twilight = 0.52 - 0.30 * contrast;
    float daylight = smoothstep(-twilight, twilight, incidence);
    float direct = 0.38 + daylight * (0.46 + 0.16 * max(0.0, incidence));
    float light = mix(0.67, direct, contrast);
    float skyLight = mix(0.5, daylight, contrast);
    float limb = 1.0 - depth;
    float haze = limb * limb * limb * limb * (0.22 + 0.78 * skyLight);
    vec3 lit = surface * light + (vec3(29.0, 57.0, 78.0) * haze
                                 + vec3(0.0, 5.0, 15.0) * (1.0 - skyLight)) / 255.0;
    color = vec4(min(lit, vec3(1.0)) * alpha, alpha);
}
)glsl";

QSurfaceFormat globeFormat()
{
    auto format = QSurfaceFormat::defaultFormat();
    if (format.renderableType() == QSurfaceFormat::OpenGLES
        || QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES) {
        format.setRenderableType(QSurfaceFormat::OpenGLES);
        format.setVersion(3, 0);
    } else {
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
    }
    return format;
}

bool supportsGlobe(const QOpenGLContext& context)
{
    const auto [major, minor] = context.format().version();
    return context.isValid() && (major > 3 || (major == 3 && (context.isOpenGLES() || minor >= 3)));
}

} // namespace

std::unique_ptr<MapGlobeSurface> MapGlobeSurface::create(QWidget& parent, MapGlobe::PaintSurface paint)
{
    static const bool available = [] {
        const auto platform = QGuiApplication::platformName();
        if (platform == QStringLiteral("offscreen") || platform == QStringLiteral("minimal")
            || platform == QStringLiteral("linuxfb") || platform == QStringLiteral("vnc"))
            return false;
        QOpenGLContext probe;
        probe.setFormat(globeFormat());
        return probe.create() && supportsGlobe(probe);
    }();
    if (!available)
        return {};
    return std::unique_ptr<MapGlobeSurface>(new MapGlobeSurface(parent, std::move(paint)));
}

MapGlobeSurface::MapGlobeSurface(QWidget& parent, MapGlobe::PaintSurface paint)
    : QOpenGLWidget(&parent), paint_(std::move(paint))
{
    setObjectName("globeOpenGL");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setFormat(globeFormat());
}

MapGlobeSurface::~MapGlobeSurface()
{
    if (context())
        disconnect(context(), nullptr, this, nullptr);
    release();
}

void MapGlobeSurface::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    QTimer::singleShot(0, this, [this] {
        if (isVisible() && !isValid())
            fallBack();
    });
}

void MapGlobeSurface::initializeGL()
{
    if (!supportsGlobe(*context())) {
        QTimer::singleShot(0, this, [this] { fallBack(); });
        return;
    }
    auto shader = std::make_unique<QOpenGLShaderProgram>();
    const QByteArray version = context()->isOpenGLES() ? "#version 300 es\nprecision highp float;\n"
                                                       : "#version 330 core\n";
    if (!shader->addShaderFromSourceCode(QOpenGLShader::Vertex, version + vertexSource)
        || !shader->addShaderFromSourceCode(QOpenGLShader::Fragment, version + fragmentSource)
        || !shader->link() || !shader->bind()) {
        QTimer::singleShot(0, this, [this] { fallBack(); });
        return;
    }

    std::array<QVector2D, 19> samples;
    for (int i = 0; i < int(samples.size()); ++i) {
        const auto sample = map_reference_project(map_reference_unproject({0, 0}).x + 1.0, i * 5.0);
        samples[i] = QVector2D(sample.x, sample.y);
    }
    shader->setUniformValueArray("referenceBands", samples.data(), int(samples.size()));
    shader->setUniformValue("atlas", 0);
    shader->setUniformValue("detailAtlas", 1);
    shader->release();

    gl_ = context()->extraFunctions();
    gl_->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximumTextureSize_);
    gl_->glGenVertexArrays(1, &vao_);
    gl_->glGenTextures(1, &texture_);
    gl_->glGenTextures(1, &detailTexture_);
    program_ = std::move(shader);
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &MapGlobeSurface::release, Qt::DirectConnection);
}

void MapGlobeSurface::release()
{
    if (!gl_)
        return;
    makeCurrent();
    if (QOpenGLContext::currentContext() == context()) {
        gl_->glDeleteTextures(1, &texture_);
        gl_->glDeleteTextures(1, &detailTexture_);
        gl_->glDeleteVertexArrays(1, &vao_);
    }
    program_.reset();
    gl_ = nullptr;
    texture_ = detailTexture_ = vao_ = 0;
    atlasKey_ = detailKey_ = 0;
    atlasSize_ = {};
    doneCurrent();
}

void MapGlobeSurface::fallBack()
{
    hide();
    parentWidget()->update();
}

void MapGlobeSurface::paintGL()
{
    QPainter painter(this);
    paint_(painter, this);
}

void MapGlobeSurface::uploadAtlas(const QVector<QImage>& atlas)
{
    for (const auto& level : atlas) {
        if (level.isNull() || qMax(level.width(), level.height()) > maximumTextureSize_)
            continue;
        if (atlasKey_ != level.cacheKey()) {
            uploadTexture(level);
            gl_->glGenerateMipmap(GL_TEXTURE_2D);
            gl_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            atlasKey_ = level.cacheKey();
        }
        atlasSize_ = level.size();
        return;
    }
    atlasSize_ = {};
}

void MapGlobeSurface::uploadTexture(const QImage& image)
{
    gl_->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width(), image.height(), 0,
                      GL_RGBA, GL_UNSIGNED_BYTE, image.constBits());
    gl_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

bool MapGlobeSurface::render(QPainter& painter, QPointF center, double radius, MapGlobeProjection view,
                            MapGlobeDirection sun, double contrast, const QVector<QImage>& atlas,
                            const MapGlobeDetail* detail)
{
    if (!program_ || size().isEmpty())
        return false;

    const QSize pixels = size() * devicePixelRatioF();
    const QVector2D pixelSize(width() / float(pixels.width()), height() / float(pixels.height()));
    const float visualMeridian = map_reference_unproject({0, 0}).x;
    painter.beginNativePainting();
    gl_->glViewport(0, 0, pixels.width(), pixels.height());
    gl_->glActiveTexture(GL_TEXTURE0);
    gl_->glBindTexture(GL_TEXTURE_2D, texture_);
    uploadAtlas(atlas);
    const bool hasDetail = detail && !detail->image.isNull()
        && qMax(detail->image.width(), detail->image.height()) <= maximumTextureSize_;
    if (hasDetail) {
        gl_->glActiveTexture(GL_TEXTURE1);
        gl_->glBindTexture(GL_TEXTURE_2D, detailTexture_);
        if (detailKey_ != detail->image.cacheKey()) {
            uploadTexture(detail->image);
            detailKey_ = detail->image.cacheKey();
        }
    }
    program_->bind();
    program_->setUniformValue("pixelSize", pixelSize);
    program_->setUniformValue("framebufferHeight", float(pixels.height()));
    program_->setUniformValue("center", QVector2D(center));
    program_->setUniformValue("radius", float(radius));
    program_->setUniformValue("view", QVector3D(view.longitude - visualMeridian, view.sin_latitude, view.cos_latitude));
    program_->setUniformValue("sun", QVector3D(sun.x, sun.y, sun.depth));
    program_->setUniformValue("contrast", float(contrast));
    program_->setUniformValue("hasAtlas", !atlasSize_.isEmpty());
    program_->setUniformValue("hasDetail", hasDetail);
    if (hasDetail) {
        const auto bounds = detail->bounds;
        program_->setUniformValue("detailBounds", QVector4D(bounds.x(), bounds.y(), bounds.width(), bounds.height()));
    }
    if (!atlasSize_.isEmpty()) {
        const double texelsPerPixel = atlasSize_.width() * pixelSize.x() / (fullTurnRadians * radius);
        program_->setUniformValue("atlasScale", QVector2D(1.0 / globeAtlasWidth, 1.0 / globeAtlasHeight));
        program_->setUniformValue("baseLod", float(qMax(0.0, std::log2(texelsPerPixel / 1.65) - 0.35)));
    }
    gl_->glEnable(GL_BLEND);
    gl_->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl_->glBindVertexArray(vao_);
    gl_->glDrawArrays(GL_TRIANGLES, 0, 3);
    gl_->glBindVertexArray(0);
    program_->release();
    if (hasDetail) {
        gl_->glBindTexture(GL_TEXTURE_2D, 0);
        gl_->glActiveTexture(GL_TEXTURE0);
    }
    gl_->glBindTexture(GL_TEXTURE_2D, 0);
    gl_->glDisable(GL_BLEND);
    painter.endNativePainting();
    return true;
}
