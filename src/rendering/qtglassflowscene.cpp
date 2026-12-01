// 基于 QtGlassFlow 修改，增加背景输入、按需刷新与桌面集成。采用 GPL v3，见项目根目录 LICENSE。

#include "qtglassflowscene.h"
#include "renderdiagnostics.h"
#include "rendering/glpixeltransfer.h"
#include "app/appsettings.h"
#include "rendering/graphicsquality.h"
#include "platform/visualaccessibility.h"

#include <QFile>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QShowEvent>
#include <QHideEvent>
#include <QTimer>
#include <QVector2D>
#include <QVector4D>
#include <QtMath>
#include <QTransform>
#include <QPainterPath>
#include <QDebug>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLPaintDevice>
#include <QSurfaceFormat>
#include <cmath>

namespace {
static const char *kBlitVertSrc =
    "#version 120\n"
    "attribute vec2 a_position;\n"
    "attribute vec2 a_texcoord;\n"
    "varying vec2 v_texcoord;\n"
    "void main() { gl_Position = vec4(a_position, 0.0, 1.0); v_texcoord = a_texcoord; }\n";

static const char *kBlitFragSrc =
    "#version 120\n"
    "varying vec2 v_texcoord;\n"
    "uniform sampler2D u_texture;\n"
    "uniform bool u_flipY;\n"
    "void main() { vec2 uv = v_texcoord; if (u_flipY) uv.y = 1.0 - uv.y;"
    "gl_FragColor = texture2D(u_texture, uv); }\n";

static const float kQuadVerts[] = {
    -1.0f, -1.0f, 0.0f, 0.0f,
     1.0f, -1.0f, 1.0f, 0.0f,
     1.0f,  1.0f, 1.0f, 1.0f,
    -1.0f, -1.0f, 0.0f, 0.0f,
     1.0f,  1.0f, 1.0f, 1.0f,
    -1.0f,  1.0f, 0.0f, 1.0f
};

}

QtGlassFlowScene::QtGlassFlowScene(QWidget *parent)
    : QOpenGLWidget(parent),
      m_sceneFbo(nullptr), m_blurPingFbo(nullptr),
      m_blitShader(nullptr), m_blurShader(nullptr), m_glassShader(nullptr),
      m_quadVbo(QOpenGLBuffer::VertexBuffer), m_quadInitialized(false),
      m_bgTexture(0), m_bgWidth(0), m_bgHeight(0), m_bgDirty(false),
      m_bgImageAlreadyFlipped(false),
      m_glassRenderingEnabled(true), m_glassOpacity(1.0f),
      m_blurCacheDirty(true),
      // 渲染器内部默认使用原生分辨率，应用可根据保存的画质设置覆盖。
      m_renderScale(1.0f), m_connectionsDirty(true),
      m_fPower(LiquidGlassStyle::kRefractionPower),
      m_blurRadius(LiquidGlassStyle::kBlurRadius),
      m_blurIterations(LiquidGlassStyle::kBlurIterations),
      m_noiseAmount(LiquidGlassStyle::kNoiseAmount), m_attractionDist(0.0f),
      m_globalPower(LiquidGlassStyle::kShapePower), m_timer(nullptr), m_refreshInterval(16),
      m_externalInteraction(false),
      m_animationEnabled(false),
      m_dragIndex(-1)
{
    connect(VisualAccessibility::instance(), &VisualAccessibility::changed, this, [this] {
        if (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled) {
            m_bgDirty = !m_bgImage.isNull();
            m_blurCacheDirty = true;
            emit materialAccessibilityChanged();
            update();
        }
    });
    AppSettings settings;
    m_darkModeEnabled = settings.value(QStringLiteral("appearance/darkMode"), false).toBool();
    m_imageAntialiasingEnabled = settings.value(QStringLiteral("appearance/imageAntialiasing"), true).toBool();
    reloadMaterialFromSettings();
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    QSurfaceFormat fmt = format();
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setProfile(QSurfaceFormat::CompatibilityProfile);
    fmt.setVersion(2, 1);
    fmt.setAlphaBufferSize(8);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    // QOpenGLWidget 的结果由 Qt 与 DWM 合成，此处额外等待垂直同步会降低实时背景帧率。
    fmt.setSwapInterval(0);
    setFormat(fmt);
    // 每次完整重绘透明帧缓冲，避免 Qt 重组后暴露已清空纹理；下层读取使用独立快照缓存。
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    connect(this, &QOpenGLWidget::frameSwapped, this, [this]() {
        if (isVisible() && !window()->isMinimized() && m_continuousRendering && !m_renderingSuspended
            && m_refreshInterval < 64)
            update();
    });
}

QtGlassFlowScene::~QtGlassFlowScene()
{
    cleanupGL();
}

void QtGlassFlowScene::cleanupGL()
{
    if (!context())
        return;
    RenderDiagnostics::write("gl.context.destroy", QString("surface=0x%1 context=0x%2 frames=%3")
        .arg(quintptr(this), 0, 16).arg(quintptr(context()), 0, 16).arg(m_frameRevision));
    disconnect(context(), &QOpenGLContext::aboutToBeDestroyed,
               this, &QtGlassFlowScene::cleanupGL);
    makeCurrent();
    m_textRenderer.clear();
    destroyFBOs();
    delete m_snapshotFbo;
    m_snapshotFbo = nullptr;
    delete m_antialiasingFbo;
    m_antialiasingFbo = nullptr;
    m_antialiasingUnavailable = false;
    m_surfaceSnapshot = {};
    m_frameRevision = 0;
    m_snapshotRevision = 0;
    if (m_bgTexture) {
        glDeleteTextures(1, &m_bgTexture);
        m_bgTexture = 0;
    }
    delete m_blitShader;
    m_blurPrograms.clear();
    m_failedBlurPrograms.clear();
    m_uploadedKernelProgram = nullptr;
    delete m_blurShader;
    delete m_controlDownsampleShader;
    m_controlDownsampleShader = nullptr;
    m_controlFloatUnavailable = m_controlMipsUnavailable = false;
    delete m_glassShader;
    m_blitShader = nullptr;
    m_blurShader = nullptr;
    m_glassShader = nullptr;
    m_bgWidth = m_bgHeight = 0;
    m_bgDirty = true;
    m_gpuReady = false;
    m_quadInitialized = false;
    if (m_quadVbo.isCreated())
        m_quadVbo.destroy();
    doneCurrent();
}

int QtGlassFlowScene::addGlassObject(const QPointF &pos, const QSizeF &size,
                                     float power)
{
    GlassObject object;
    object.position = pos;
    object.size = size;
    object.powerFactor = power;
    m_objects.append(object);
    m_connectionsDirty = true;
    m_blurCacheDirty = true;
    update();
    return m_objects.size() - 1;
}

void QtGlassFlowScene::setGlassObjectGeometry(int index, const QPointF &pos,
                                              const QSizeF &size)
{
    if (index < 0 || index >= m_objects.size())
        return;
    if (m_objects[index].position == pos && m_objects[index].size == size)
        return;
    if (m_objects[index].size != size && m_liquidGlassSurface != LiquidGlassStyle::Surface::ContextMenu
        && m_liquidGlassSurface != LiquidGlassStyle::Surface::Dock)
        m_blurCacheDirty = true;
    m_objects[index].position = pos;
    m_objects[index].size = size;
    m_connectionsDirty = true;
    update();
}

void QtGlassFlowScene::setGlassObjectOpacity(int index, float opacity)
{
    if (index < 0 || index >= m_objects.size()) return;
    const float next = std::isfinite(opacity) ? qBound(0.f, opacity, 1.f) : 1.f;
    if (m_objects[index].opacity == next) return;
    m_objects[index].opacity = next; update();
}

void QtGlassFlowScene::setTopmostGlassObject(int index)
{
    const int next = index >= 0 && index < m_objects.size() ? index : -1;
    if (m_topmostGlassObject == next) return;
    m_topmostGlassObject = next; update();
}

void QtGlassFlowScene::setGlassObjectCornerRadius(int index, float radius, bool squareWhenZero)
{
    if (index < 0 || index >= m_objects.size())
        return;
    const float boundedRadius = qMax(0.0f, radius);
    auto& object = m_objects[index];
    const bool squareCorners = squareWhenZero && boundedRadius == 0.0f;
    if (object.cornerRadius == boundedRadius && object.squareCorners == squareCorners)
        return;
    object.cornerRadius = boundedRadius;
    object.squareCorners = squareCorners;
    if (m_liquidGlassSurface != LiquidGlassStyle::Surface::ContextMenu
        && m_liquidGlassSurface != LiquidGlassStyle::Surface::Dock)
        m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setGlassObjectContinuousCorners(int index, bool enabled)
{
    if (index < 0 || index >= m_objects.size() || m_objects[index].continuousCorners == enabled)
        return;
    m_objects[index].continuousCorners = enabled;
    update();
}

void QtGlassFlowScene::setGlassObjectFill(int index, const QColor& top, const QColor& bottom,
                                          const QColor& rim, float rimWidth,
                                          const QRectF& clipRect, float clipRadius)
{
    if (index < 0 || index >= m_objects.size() || !std::isfinite(rimWidth) || !std::isfinite(clipRadius))
        return;
    const float width = qMax(0.0f, rimWidth);
    auto& fill = m_objects[index].fill;
    const float radius = qMax(0.0f, clipRadius);
    if (fill && fill->top == top && fill->bottom == bottom && fill->rim == rim && fill->rimWidth == width
        && fill->clipRect == clipRect && fill->clipRadius == radius)
        return;
    fill = ObjectFill{top, bottom, rim, width, clipRect, radius};
    update();
}

void QtGlassFlowScene::setGlassObjectRotation(int index, float degrees)
{
    if (index < 0 || index >= m_objects.size() || !std::isfinite(degrees)) return;
    const float rotation = std::remainder(degrees, 360.0f);
    if (m_objects[index].rotation == rotation) return;
    m_objects[index].rotation = rotation;
    m_connectionsDirty = true;
    update();
}
void QtGlassFlowScene::setGlassObjectPointer(int index, PointerSide side, float offset,
                                            float width, float depth, float overlap)
{
    if (index < 0 || index >= m_objects.size() || !std::isfinite(offset)
        || !std::isfinite(width) || !std::isfinite(depth) || !std::isfinite(overlap)) return;
    auto& object = m_objects[index];
    width = qMax(0.0f, width); depth = qMax(0.0f, depth); overlap = qMax(0.0f, overlap);
    if (width == 0 || depth == 0) side = PointerSide::None;
    if (object.pointerSide == side && object.pointerOffset == offset && object.pointerWidth == width
        && object.pointerDepth == depth && object.pointerOverlap == overlap) return;
    object.pointerSide = side; object.pointerOffset = offset; object.pointerWidth = width;
    object.pointerDepth = depth; object.pointerOverlap = overlap;
    m_connectionsDirty = true;
    update();
}
void QtGlassFlowScene::setGlassObjectVisible(int index, bool visible)
{
    if (index < 0 || index >= m_objects.size())
        return;
    if (m_objects[index].visible == visible)
        return;
    m_objects[index].visible = visible;
    m_blurCacheDirty = true;
    if (!visible && m_dragIndex == index) {
        m_dragIndex = -1;
        syncTimerCadence();
    }
    m_connectionsDirty = true;
    update();
}

void QtGlassFlowScene::setBackgroundImage(const QImage &image)
{
    setBackgroundImageInternal(image, false);
}

void QtGlassFlowScene::setBackgroundImage(const QImage &image, const QRect &sourceRect)
{
    setBackgroundImageInternal(image, false, sourceRect);
}

void QtGlassFlowScene::setBackgroundImageFlipped(const QImage &image)
{
    setBackgroundImageInternal(image, true);
}

void QtGlassFlowScene::setBackgroundImageInternal(const QImage &image,
                                                   bool alreadyFlipped, const QRect &sourceRect)
{
    if (image.isNull())
        return;
    const bool pixelsChanged = m_bgImage.cacheKey() != image.cacheKey()
                            || m_bgImageAlreadyFlipped != alreadyFlipped;
    if (!pixelsChanged && m_backgroundSourceRect == sourceRect)
        return;
    m_backgroundSourceRect = sourceRect;
    if (pixelsChanged) {
        m_bgImage = image;
        m_bgImageAlreadyFlipped = alreadyFlipped;
        m_bgDirty = true;
        m_blurCacheDirty = true;
    }
    update();
}

void QtGlassFlowScene::setGlassRenderingEnabled(bool enabled)
{
    if (m_glassRenderingEnabled == enabled)
        return;
    m_glassRenderingEnabled = enabled;
    update();
}

void QtGlassFlowScene::setGlassOpacity(float opacity)
{
    const float next = qBound(0.05f, opacity, 1.0f);
    if (qFuzzyCompare(m_glassOpacity, next))
        return;
    m_glassOpacity = next;
    update();
}

void QtGlassFlowScene::setGlassPresentationOpacity(float opacity)
{
    const float next = qBound(0.0f, opacity, 1.0f);
    if (qFuzzyCompare(m_glassPresentationOpacity, next))
        return;
    m_glassPresentationOpacity = next;
    update();
}

void QtGlassFlowScene::setLiquidGlassTransparency(float transparency)
{
    const float next = std::isfinite(transparency)
        ? qBound(0.0f, transparency, 1.0f) : LiquidGlassStyle::kDefaultTransparency;
    if (qFuzzyCompare(1.0f + m_liquidGlassTransparency, 1.0f + next))
        return;
    m_liquidGlassTransparency = next;
    if (m_liquidGlassSurface != LiquidGlassStyle::Surface::Standard
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass) {
        m_blurCacheDirty = true;
        update();
    }
}

void QtGlassFlowScene::setLiquidGlassSurface(LiquidGlassStyle::Surface surface)
{
    if (m_liquidGlassSurface == surface)
        return;
    m_liquidGlassSurface = surface;
    m_bgDirty = !m_bgImage.isNull();
    reloadShellAppearance();
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setControlCenterCompositionEnabled(bool enabled)
{
    if (m_controlCenterCompositionEnabled == enabled) return;
    m_controlCenterCompositionEnabled = enabled;
    m_bgDirty = !m_bgImage.isNull(); m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setNotificationObjectMaterial(int index, float subdued, bool card)
{
    auto& object = m_objects[index];
    if (object.notificationSubdued == subdued && object.notificationCard == card)
        return;
    object.notificationSubdued = subdued;
    object.notificationCard = card;
    update();
}

void QtGlassFlowScene::setNotificationCompositionEnabled(bool enabled)
{
    if (m_notificationCompositionEnabled == enabled)
        return;
    m_notificationCompositionEnabled = enabled;
    m_bgDirty = !m_bgImage.isNull();
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setAppKitMenuCompositionEnabled(bool enabled)
{
    if (m_appKitMenuCompositionEnabled == enabled)
        return;
    m_appKitMenuCompositionEnabled = enabled;
    m_bgDirty = !m_bgImage.isNull();
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setDarkModeEnabled(bool enabled)
{
    if (m_darkModeEnabled == enabled)
        return;
    m_darkModeEnabled = enabled;
    // 亮暗模式改变样式的洗色与描边强度；可调参数由用户持有，不在这里重设。
    const LiquidGlassStyle::StyleOptics optics =
        LiquidGlassStyle::optics(m_materialStyle, enabled, m_lightSurface);
    m_frost = optics.frost;
    m_saturation = optics.saturation;
    m_hairline = optics.hairline;
    m_milk = optics.milk;
    // 只更新材质参数，背景纹理与模糊结果继续复用。
    update();
    emit darkModeChanged();
}

void QtGlassFlowScene::setRefreshInterval(int intervalMs)
{
    // 根据高刷新率显示器缩短间隔，最终呈现由 Qt 和 DWM 合并调度。
    m_refreshInterval = qBound(2, intervalMs, 1000);
    syncTimerCadence();
}

void QtGlassFlowScene::setInteractionActive(bool active)
{
    if (m_externalInteraction == active)
        return;
    m_externalInteraction = active;
    syncTimerCadence();
}

void QtGlassFlowScene::setAnimationEnabled(bool enabled)
{
    if (m_animationEnabled == enabled)
        return;
    m_animationEnabled = enabled;
    syncTimerCadence();
}

void QtGlassFlowScene::setRenderingSuspended(bool suspended)
{
    if (m_renderingSuspended == suspended)
        return;
    m_renderingSuspended = suspended;
    RenderDiagnostics::write(QString("render.suspend/0x%1").arg(quintptr(this), 0, 16),
        QString("suspended=%1 visible=%2 frame=%3").arg(suspended).arg(isVisible()).arg(m_frameRevision), 1000);
    syncTimerCadence();
    if (!suspended)
        update();
}

void QtGlassFlowScene::setContinuousRenderingEnabled(bool enabled)
{
    if (m_continuousRendering == enabled)
        return;
    m_continuousRendering = enabled;
    syncTimerCadence();
}

void QtGlassFlowScene::syncTimerCadence()
{
    if (!m_timer)
        return;
    const bool interacting = m_externalInteraction || m_dragIndex >= 0
                             || m_continuousRendering;
    // 静态组件由输入或数据变化触发重绘；动画和交互期间才运行场景定时器。
    if (!isVisible() || window()->isMinimized() || m_renderingSuspended
        || (!interacting && !m_animationEnabled)) {
        m_timer->stop();
        return;
    }

    const int interval = interacting ? m_refreshInterval
                                     : qMax(m_refreshInterval, 64);
    // 空闲动画使用粗略定时器节能，指针交互仍使用精确定时器。
    m_timer->setTimerType(interacting ? Qt::PreciseTimer : Qt::CoarseTimer);
    if (m_timer->interval() != interval)
        m_timer->setInterval(interval);
    if (!m_timer->isActive())
        m_timer->start();
}

void QtGlassFlowScene::setRenderScale(float scale)
{
    const float next = qBound(0.5f, scale, 1.5f);
    if (qFuzzyCompare(m_renderScale, next))
        return;
    m_renderScale = next;
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
}

QtGlassFlowScene::MaterialConfiguration QtGlassFlowScene::savedMaterialConfiguration(bool darkMode)
{
    AppSettings settings;
    // 样式先于参数恢复：预设提供默认值，用户保存过的材质参数仍然优先。
    const LiquidGlassStyle::Style style = LiquidGlassStyle::styleFromIndex(
        settings.value(QStringLiteral("material/style"),
                       LiquidGlassStyle::styleIndex(LiquidGlassStyle::kDefaultStyle)).toInt());
    const float transparency = settings.value(QString::fromLatin1(LiquidGlassStyle::kTransparencySetting),
        LiquidGlassStyle::kDefaultTransparency).toFloat();
    MaterialParameters material = styleParameters(style, darkMode);
    material.opacity = settings.value(QStringLiteral("material/opacity"), material.opacity).toFloat();
    material.refraction = settings.value(QStringLiteral("material/refraction"), material.refraction).toFloat();
    material.blurRadius = settings.value(QStringLiteral("material/blurRadius"), material.blurRadius).toFloat();
    material.blurIterations = settings.value(QStringLiteral("material/blurIterations"), material.blurIterations).toInt();
    material.noise = settings.value(QStringLiteral("material/noise"), material.noise).toFloat();
    return {style, std::isfinite(transparency) ? qBound(0.0f, transparency, 1.0f)
        : LiquidGlassStyle::kDefaultTransparency, normalizedMaterialParameters(material)};
}

void QtGlassFlowScene::reloadMaterialFromSettings()
{
    const auto saved = savedMaterialConfiguration(m_darkModeEnabled);
    setMaterialStyle(saved.style);
    setLiquidGlassTransparency(saved.transparency);
    setMaterialParameters(saved.parameters);
    reloadShellAppearance();
}

void QtGlassFlowScene::reloadMaterialFromSettings(bool darkMode, bool lightSurface)
{
    setDarkModeEnabled(darkMode);
    setLightSurface(lightSurface);
    reloadMaterialFromSettings();
}

void QtGlassFlowScene::setUserTint(const QColor& color, float amount)
{
    amount=qBound(0.f,amount,1.f);
    if(m_userTint==color && qFuzzyCompare(1+m_userTintAmount,1+amount))return;
    m_userTint=color; m_userTintAmount=amount; update();
}
void QtGlassFlowScene::setWallpaperTintEnabled(bool enabled)
{
    if(m_wallpaperTintEnabled==enabled)return;m_wallpaperTintEnabled=enabled;update();
}
void QtGlassFlowScene::reloadShellAppearance()
{
    AppSettings settings;const int style=settings.value("shell/iconStyle",0).toInt();
    const bool card=m_liquidGlassSurface==LiquidGlassStyle::Surface::DesktopCard;
    if(card&&(style==1||m_appliedIconStyle==1))setDarkModeEnabled(style==1 || settings.value("appearance/darkMode").toBool());
    if(card&&(style==2||m_appliedIconStyle==2))setLiquidGlassTransparency(style==2 ? 1.f : settings.value("material/transparency",1.).toFloat());
    static const QStringList colors={"#0a84ff","#0a84ff","#af52de","#ff4fa3","#ff453a","#ff9f0a","#ffd60a","#30d158","#8e8e93"};
    setUserTint(QColor(colors.value(settings.value("shell/accent",0).toInt(),colors[0])),card&&style==3?.68f:0.f);
    setWallpaperTintEnabled(settings.value("shell/wallpaperTint",true).toBool());m_appliedIconStyle=style;
}

QtGlassFlowScene::MaterialParameters QtGlassFlowScene::materialParameters() const
{
    return {m_glassOpacity, m_fPower, m_blurRadius, m_blurIterations, m_noiseAmount};
}

QtGlassFlowScene::MaterialParameters QtGlassFlowScene::styleParameters(LiquidGlassStyle::Style style,
                                                                     bool darkMode)
{
    const LiquidGlassStyle::StyleOptics optics = LiquidGlassStyle::optics(style, darkMode);
    return {optics.opacity, optics.refraction, optics.blurRadius,
            optics.blurIterations, optics.noise};
}

void QtGlassFlowScene::setMaterialStyle(LiquidGlassStyle::Style style)
{
    const LiquidGlassStyle::StyleOptics optics =
        LiquidGlassStyle::optics(style, m_darkModeEnabled, m_lightSurface);
    if (m_materialStyle != style && m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock)
        m_bgDirty = !m_bgImage.isNull();
    m_materialStyle = style;
    m_frost = optics.frost;
    m_saturation = optics.saturation;
    m_hairline = optics.hairline;
    m_milk = optics.milk;
    // 表面模型变了，旧的模糊核与合成帧都不能再用。
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setHairlineAmount(float amount)
{
    const float next = qBound(0.0f, amount, 1.0f);
    if (qFuzzyCompare(m_hairline + 1.0f, next + 1.0f))
        return;
    m_hairline = next;
    update();
}

void QtGlassFlowScene::setLightSurface(bool light)
{
    if (m_lightSurface == light)
        return;
    m_lightSurface = light;
    const LiquidGlassStyle::StyleOptics optics =
        LiquidGlassStyle::optics(m_materialStyle, m_darkModeEnabled, m_lightSurface);
    m_frost = optics.frost;
    m_saturation = optics.saturation;
    m_hairline = optics.hairline;
    m_milk = optics.milk;
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
}


QtGlassFlowScene::MaterialParameters QtGlassFlowScene::normalizedMaterialParameters(const MaterialParameters& parameters)
{
    const MaterialParameters defaults;
    const auto bounded = [](float value, float minimum, float maximum, float fallback) {
        return std::isfinite(value) ? qBound(minimum, value, maximum) : fallback;
    };
    return {bounded(parameters.opacity, 0.05f, 1.0f, defaults.opacity),
            bounded(parameters.refraction, 0.0f, 3.0f, defaults.refraction),
            bounded(parameters.blurRadius, 0.0f, 32.0f, defaults.blurRadius),
            qBound(1, parameters.blurIterations, 8),
            bounded(parameters.noise, 0.0f, 0.1f, defaults.noise)};
}

void QtGlassFlowScene::setMaterialParameters(const MaterialParameters& parameters)
{
    const auto normalized = normalizedMaterialParameters(parameters);
    setGlassOpacity(normalized.opacity);
    setRefractionPower(normalized.refraction);
    setBlurRadius(normalized.blurRadius);
    setBlurIterations(normalized.blurIterations);
    setNoiseAmount(normalized.noise);
}

void QtGlassFlowScene::setPowerFactor(float value) { m_globalPower = value; update(); }
void QtGlassFlowScene::setRefractionPower(float value)
{
    if ((m_fPower == 0.0f) != (value == 0.0f))
        m_blurCacheDirty = true;
    m_fPower = value;
    update();
}

void QtGlassFlowScene::setBlurRadius(float value)
{
    const float next = qMax(0.0f, value);
    if (qFuzzyCompare(m_blurRadius, next))
        return;
    m_blurRadius = next;
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setBlurIterations(int value)
{
    const int next = qMax(1, value);
    if (m_blurIterations == next)
        return;
    m_blurIterations = next;
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setNoiseAmount(float value) { m_noiseAmount = value; update(); }
void QtGlassFlowScene::setAttractionDistance(float value)
{
    const float next = qMax(0.0f, value);
    if (qFuzzyCompare(m_attractionDist, next))
        return;
    m_attractionDist = next;
    m_connectionsDirty = true;
    update();
}

bool QtGlassFlowScene::compileProgram(QOpenGLShaderProgram *program,
                                      const QString &vertPath,
                                      const QString &fragPath, const QByteArray &fragmentDefine)
{
    if (!program->addCacheableShaderFromSourceFile(QOpenGLShader::Vertex, vertPath)) {
        qWarning() << "vertex shader compile failed:" << vertPath << program->log();
        return false;
    }
    bool fragmentAdded = false;
    if (fragmentDefine.isEmpty()) {
        fragmentAdded = program->addCacheableShaderFromSourceFile(QOpenGLShader::Fragment, fragPath);
    } else {
        QFile shader(fragPath);
        if (shader.open(QIODevice::ReadOnly)) {
            QByteArray source = shader.readAll();
            source.insert(source.indexOf('\n') + 1, "#define " + fragmentDefine + "\n");
            fragmentAdded = program->addCacheableShaderFromSourceCode(QOpenGLShader::Fragment, source);
        }
    }
    if (!fragmentAdded) {
        qWarning() << "fragment shader compile failed:" << fragPath << program->log();
        return false;
    }
    program->bindAttributeLocation("a_position", 0);
    program->bindAttributeLocation("a_texcoord", 1);
    if (!program->link()) {
        qWarning() << "shader link failed:" << program->log();
        return false;
    }
    return true;
}

void QtGlassFlowScene::initQuad()
{
    if (m_quadInitialized)
        return;
    m_quadVbo.create();
    m_quadVbo.bind();
    m_quadVbo.setUsagePattern(QOpenGLBuffer::StaticDraw);
    m_quadVbo.allocate(kQuadVerts, sizeof(kQuadVerts));
    m_quadVbo.release();
    m_quadInitialized = true;
}

void QtGlassFlowScene::bindFullscreenQuad(QOpenGLShaderProgram *program)
{
    m_quadVbo.bind();
    constexpr int stride = 4 * sizeof(float);
    program->enableAttributeArray(0);
    program->enableAttributeArray(1);
    program->setAttributeBuffer(0, GL_FLOAT, 0, 2, stride);
    program->setAttributeBuffer(1, GL_FLOAT, 2 * sizeof(float), 2, stride);
}

void QtGlassFlowScene::releaseFullscreenQuad(QOpenGLShaderProgram* program)
{
    program->disableAttributeArray(0);
    program->disableAttributeArray(1);
    m_quadVbo.release();
}

void QtGlassFlowScene::drawFullscreenQuad(QOpenGLShaderProgram* program)
{
    bindFullscreenQuad(program);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    releaseFullscreenQuad(program);
}

QOpenGLShaderProgram* QtGlassFlowScene::blurProgram(int sampleCount)
{
    // 小核沿用通用程序，固定采样变体用于有实测收益的较大高斯核。
    if (sampleCount < 16 || m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        || m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock)
        return m_blurShader;
    if (auto* cached = m_blurPrograms.object(sampleCount))
        return cached;
    if (m_failedBlurPrograms.contains(sampleCount))
        return m_blurShader;
    QFile fragmentFile(QStringLiteral(":/qtglassflow/shaders/blur_fragment.glsl"));
    if (!fragmentFile.open(QIODevice::ReadOnly))
        return m_blurShader;
    QByteArray fragment = fragmentFile.readAll();
    fragment.replace("#version 120", "#version 120\n#define BLUR_SAMPLE_COUNT " + QByteArray::number(sampleCount));
    auto* program = new QOpenGLShaderProgram;
    const bool compiled = program->addCacheableShaderFromSourceFile(QOpenGLShader::Vertex,
        QStringLiteral(":/qtglassflow/shaders/blur_vertex.glsl"))
        && program->addCacheableShaderFromSourceCode(QOpenGLShader::Fragment, fragment);
    program->bindAttributeLocation("a_position", 0);
    program->bindAttributeLocation("a_texcoord", 1);
    if (!compiled || !program->link()) {
        // 旧驱动不接受固定循环变体时继续使用原始程序，不改变画质参数。
        RenderDiagnostics::write("gl.blur-specialization.failed", program->log(), 10000);
        m_failedBlurPrograms.insert(sampleCount);
        delete program;
        return m_blurShader;
    }
    m_blurPrograms.insert(sampleCount, program);
    return program;
}

void QtGlassFlowScene::initializeGL()
{
    QElapsedTimer initializationClock;
    initializationClock.start();
    initializeOpenGLFunctions();
    if (RenderDiagnostics::enabled()) {
        const auto string = [this](GLenum name) {
            const auto* bytes = glGetString(name);
            return bytes ? QString::fromUtf8(reinterpret_cast<const char*>(bytes)) : QStringLiteral("unavailable");
        };
        const QSurfaceFormat actual = context()->format();
        RenderDiagnostics::write("gl.context.create", QString("surface=0x%1 hwnd=0x%2 context=0x%3 vendor=%4 renderer=%5 GL=%6 GLSL=%7 format=%8.%9 alpha=%10 samples=%11 DPR=%12 renderScale=%13")
            .arg(quintptr(this), 0, 16).arg(quintptr(effectiveWinId()), 0, 16).arg(quintptr(context()), 0, 16)
            .arg(string(GL_VENDOR), string(GL_RENDERER), string(GL_VERSION), string(GL_SHADING_LANGUAGE_VERSION))
            .arg(actual.majorVersion()).arg(actual.minorVersion()).arg(actual.alphaBufferSize())
            .arg(actual.samples()).arg(devicePixelRatioF()).arg(m_renderScale));
        m_diagnosticsClock.start();
        m_diagnosticsFrames = 0;
    }
    connect(context(), &QOpenGLContext::aboutToBeDestroyed,
            this, &QtGlassFlowScene::cleanupGL, Qt::DirectConnection);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    m_blitShader = new QOpenGLShaderProgram(this);
    m_blitShader->addCacheableShaderFromSourceCode(QOpenGLShader::Vertex, kBlitVertSrc);
    m_blitShader->addCacheableShaderFromSourceCode(QOpenGLShader::Fragment, kBlitFragSrc);
    m_blitShader->bindAttributeLocation("a_position", 0);
    m_blitShader->bindAttributeLocation("a_texcoord", 1);
    if (!m_blitShader->link())
        qWarning() << "blit shader link failed:" << m_blitShader->log();

    const qint64 blitNs = initializationClock.nsecsElapsed();
    m_blurShader = new QOpenGLShaderProgram(this);
    compileProgram(m_blurShader, QStringLiteral(":/qtglassflow/shaders/blur_vertex.glsl"),
                   QStringLiteral(":/qtglassflow/shaders/blur_fragment.glsl"));
    const qint64 blurNs = initializationClock.nsecsElapsed();
    m_glassShader = new QOpenGLShaderProgram(this);
    QByteArray surfaceDefine;
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu)
        surfaceDefine = QByteArrayLiteral("CONTEXT_MENU");
    else if (m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock)
        surfaceDefine = QByteArrayLiteral("DOCK_SHELF");
    compileProgram(m_glassShader, QStringLiteral(":/qtglassflow/shaders/scene_vertex.glsl"),
                   QStringLiteral(":/qtglassflow/shaders/scene_fragment.glsl"), surfaceDefine);
    const qint64 glassNs = initializationClock.nsecsElapsed();
    m_gpuReady = m_blitShader->isLinked() && m_blurShader->isLinked() && m_glassShader->isLinked();
    RenderDiagnostics::write("gl.shaders", QString("surface=0x%1 ready=%2 blit=%3 blur=%4 glass=%5")
        .arg(quintptr(this), 0, 16).arg(m_gpuReady).arg(m_blitShader->isLinked())
        .arg(m_blurShader->isLinked()).arg(m_glassShader->isLinked()));
    RenderDiagnostics::write("gl.initialize.timing", QString("blit_ms=%1 blur_ms=%2 glass_ms=%3 total_ms=%4")
        .arg(blitNs / 1e6).arg((blurNs - blitNs) / 1e6).arg((glassNs - blurNs) / 1e6)
        .arg(initializationClock.nsecsElapsed() / 1e6));
    initQuad();
    if (m_gpuReady && !m_bgImage.isNull())
        loadBackgroundTexture();

    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setTimerType(Qt::PreciseTimer);
        connect(m_timer, &QTimer::timeout, this, [this]() {
            if (isVisible())
                update();
        });
    }
    // 由 syncTimerCadence 统一管理定时器，避免静态组件意外以零间隔循环重绘。
    syncTimerCadence();
    reportGlErrors("initialize");
}

void QtGlassFlowScene::reportGlErrors(const char* stage)
{
    if (!RenderDiagnostics::enabled())
        return;
    for (int index = 0; index < 16; ++index) {
        const GLenum error = glGetError();
        if (error == GL_NO_ERROR)
            break;
        RenderDiagnostics::write(QString("gl.error/0x%1/%2").arg(quintptr(this), 0, 16).arg(stage),
            QString("code=0x%1 frame=%2 defaultFbo=%3 size=%4x%5 DPR=%6 scale=%7")
                .arg(error, 0, 16).arg(m_frameRevision).arg(defaultFramebufferObject())
                .arg(width()).arg(height()).arg(devicePixelRatioF()).arg(m_renderScale), 1000);
    }
}

float QtGlassFlowScene::backdropRenderScale() const
{
    const bool dockGlass = m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock
                        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    if (dockGlass)
        return LiquidGlassStyle::kDockBackdropScale;
    if (m_controlCenterCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass)
        return LiquidGlassStyle::kControlCenterBackdropScale;
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu && m_appKitMenuCompositionEnabled)
        return LiquidGlassStyle::menuBackdropScale(m_materialStyle, m_renderScale);
    return m_renderScale;
}

static float blurSigma(float radius, float scale)
{
    return qBound(0.01f, radius * scale * 1.95f, 192.0f);
}

static int blurKernelRadius(float sigma)
{
    return qCeil(sigma * 3.0f);
}

float QtGlassFlowScene::galleryBlurRadius() const
{
    return m_blurRadius + float(ShellAppearance::number("widget.galleryClearBlur"))
        + (1.0f - m_liquidGlassTransparency) * float(ShellAppearance::number("widget.galleryFrostBlur"));
}

bool QtGlassFlowScene::centerUsesOpaqueMaterial() const
{
    if (!centerCompositionEnabled() || m_materialStyle != LiquidGlassStyle::Style::LiquidGlass)
        return false;
    const QVariant override = qApp->property("desktopReduceTransparency");
    return override.isValid() ? override.toBool() : VisualAccessibility::instance()->state().reduceTransparency;
}

int QtGlassFlowScene::backdropSamplingMargin() const
{
    if (centerUsesOpaqueMaterial())
        return 0;
    const bool control = m_controlCenterCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu;
    const bool notification = m_notificationCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu;
    const bool gallery = m_liquidGlassSurface == LiquidGlassStyle::Surface::Gallery;
    if ((m_liquidGlassSurface != LiquidGlassStyle::Surface::Dock && !control && !notification && !gallery)
        || m_materialStyle != LiquidGlassStyle::Style::LiquidGlass) return 0;
    const float scale = backdropRenderScale();
    if (gallery) {
        const int kernel = blurKernelRadius(blurSigma(galleryBlurRadius(), scale));
        return qCeil((kernel * m_blurIterations + 1) / (devicePixelRatioF() * scale));
    }
    if (notification) {
        // Reserve the resolved range even before the notice rows are laid out.
        const float texelsPerPoint = float(devicePixelRatioF()) * scale;
        const auto optics = LiquidGlassStyle::notificationGlassOptics(m_fPower, m_darkModeEnabled,
            1.f, VisualAccessibility::instance()->state().reduceMotion);
        const qreal blur = LiquidGlassStyle::controlCenterBlurSupport(
            optics.blurRadius * texelsPerPoint) / texelsPerPoint;
        return qCeil(blur + (optics.refractionHeight > 0 ? qAbs(optics.refractionAmount) : 0));
    }
    const float blur = control ? LiquidGlassStyle::kControlCenterBlurRadius * m_blurRadius / LiquidGlassStyle::kBlurRadius : m_blurRadius;
    const int radius = blurKernelRadius(blurSigma(blur, scale));
    float refractionExtent = 0;
    for (const GlassObject &object : m_objects) {
        if (!object.visible || object.size.isEmpty()) continue;
        const float depth = float(qMin(object.size.width(), object.size.height()));
        if (control) {
            const auto optics = LiquidGlassStyle::controlCenterOptics(depth, depth, m_fPower);
            refractionExtent = qMax(refractionExtent, qMax(qAbs(optics.innerAmount), qAbs(optics.outerAmount)));
        } else {
            const auto optics = LiquidGlassStyle::dockRefraction(depth, m_fPower, m_darkModeEnabled);
            refractionExtent = qMax(refractionExtent, qMax(qAbs(optics.innerAmount), qAbs(optics.outerAmount)));
        }
    }
    qreal blurExtent = (radius * m_blurIterations + 1) / (devicePixelRatioF() * scale);
    if (control && m_blurIterations > 0) {
        const float nativeRadius = LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, float(devicePixelRatioF()), VisualAccessibility::instance()->state().reduceMotion);
        const qreal nativeSupport = LiquidGlassStyle::controlCenterBlurSupport(nativeRadius);
        // Keep enough source pixels for the native blur pyramid.
        blurExtent = qMax(blurExtent, (nativeSupport + 1) / (devicePixelRatioF() * scale));
    }
    return qCeil(blurExtent + refractionExtent);
}

QSize QtGlassFlowScene::backdropPixelSize(const QSize &nativeSize) const
{
    const float scale = backdropRenderScale();
    if (!m_backgroundSourceRect.isEmpty()
        && (m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock || m_controlCenterCompositionEnabled
            || m_notificationCompositionEnabled)
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass) {
        // Round at the capture resolution, even at fractional display scaling.
        const qreal sourceScale = devicePixelRatioF() * scale;
        return QSize(qMax(1, qRound(m_backgroundSourceRect.width() * sourceScale)),
                     qMax(1, qRound(m_backgroundSourceRect.height() * sourceScale)));
    }
    QSize sourceSize = nativeSize;
    if (!m_backgroundSourceRect.isEmpty()) {
        const qreal dpr = devicePixelRatioF();
        sourceSize = QSize(qRound(m_backgroundSourceRect.width() * dpr),
                           qRound(m_backgroundSourceRect.height() * dpr));
    }
    return QSize(qMax(1, qRound(sourceSize.width() * scale)),
                 qMax(1, qRound(sourceSize.height() * scale)));
}

void QtGlassFlowScene::resizeGL(int w, int h)
{
    Q_UNUSED(w);
    Q_UNUSED(h);
    const qreal dpr = devicePixelRatioF();
    const int nativePixelWidth = qMax(1, qRound(width() * dpr));
    const int nativePixelHeight = qMax(1, qRound(height() * dpr));
    const QSize backdropSize = backdropPixelSize(QSize(nativePixelWidth, nativePixelHeight));
    if (m_gpuReady)
        createFBOs(backdropSize.width(), backdropSize.height());
    m_blurCacheDirty = true;
    glViewport(0, 0, nativePixelWidth, nativePixelHeight);
}

void QtGlassFlowScene::showEvent(QShowEvent *event)
{
    QOpenGLWidget::showEvent(event);
    // 重新显示后从 CPU 背景重建缓存，避免沿用驱动在窗口重组期间丢弃的纹理内容。
    m_bgDirty = !m_bgImage.isNull();
    m_blurCacheDirty = true;
    update();
    // 窗口重新显示时恢复所需刷新节奏，静态组件继续按需重绘。
    syncTimerCadence();
}

void QtGlassFlowScene::hideEvent(QHideEvent *event)
{
    if (m_timer)
        m_timer->stop();
    QOpenGLWidget::hideEvent(event);
}

bool QtGlassFlowScene::createFBOs(int w, int h)
{
    const QSize size(w, h);
    const bool nativeControl = m_controlCenterCompositionEnabled
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool floatTexture = context()->format().majorVersion() >= 3
        || context()->hasExtension(QByteArrayLiteral("GL_ARB_texture_float"));
    const GLenum storage = nativeControl && floatTexture && !m_controlFloatUnavailable ? GL_RGBA16F : GL_RGBA8;
    if (m_sceneFbo && m_blurPingFbo && m_sceneFbo->isValid() && m_blurPingFbo->isValid()
        && m_sceneFbo->size() == size && m_blurPingFbo->size() == size
        && m_sceneFbo->format().internalTextureFormat() == storage)
        return true;
    destroyFBOs();
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
    format.setInternalTextureFormat(storage);
    m_sceneFbo = new QOpenGLFramebufferObject(w, h, format);
    m_blurPingFbo = new QOpenGLFramebufferObject(w, h, format);
    RenderDiagnostics::write("gl.fbo.create", QString("surface=0x%1 size=%2x%3 scene=%4 ping=%5 valid=%6/%7")
        .arg(quintptr(this), 0, 16).arg(w).arg(h).arg(m_sceneFbo->handle())
        .arg(m_blurPingFbo->handle())
        .arg(m_sceneFbo->isValid()).arg(m_blurPingFbo->isValid()));
    if (!m_sceneFbo->isValid() || !m_blurPingFbo->isValid()) {
        if (storage == GL_RGBA16F) {
            m_controlFloatUnavailable = true;
            reportGlErrors("control-float-fallback");
            return createFBOs(w, h);
        }
        destroyFBOs();
        m_blurCacheDirty = true;
        // 瞬时分配失败后自动重试，合并后备定时器，避免静态组件永久停留在纯色帧。
        if (!m_fboRetryQueued) {
            m_fboRetryQueued = true;
            QTimer::singleShot(1000, this, [this]() {
                m_fboRetryQueued = false;
                if (isVisible()) update();
            });
        }
        return false;
    }
    const auto setLinear = [this](QOpenGLFramebufferObject *fbo) {
        glBindTexture(GL_TEXTURE_2D, fbo->texture());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    };
    setLinear(m_sceneFbo);
    setLinear(m_blurPingFbo);
    m_blurCacheDirty = true;
    reportGlErrors("fbo-create");
    return true;
}

void QtGlassFlowScene::destroyFBOs()
{
    qDeleteAll(m_controlBlurFbos); m_controlBlurFbos.clear();
    m_controlMipsReady = m_controlMipsUnavailable = false;
    delete m_sceneFbo; m_sceneFbo = nullptr;
    delete m_blurPingFbo; m_blurPingFbo = nullptr;
}

void QtGlassFlowScene::loadBackgroundTexture()
{
    QImage image = m_bgImage;
    if (image.isNull())
        return;
    // 上传原始共享像素，在背景绘制阶段处理方向；常用 BGRA 格式无需每帧转换或翻转。
    // Native refraction paths reconstruct the inner sample from premultiplied RGB.
    if ((m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock || m_controlCenterCompositionEnabled
            || m_notificationCompositionEnabled)
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass
        && image.hasAlphaChannel() && image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    GLenum uploadFormat = GL_RGBA;
    GLenum uploadType = GL_UNSIGNED_BYTE;
    if (image.format() == QImage::Format_RGB32
        || image.format() == QImage::Format_ARGB32
        || image.format() == QImage::Format_ARGB32_Premultiplied) {
        uploadFormat = GL_BGRA;
        // Windows 小端平台的 QImage 32 位格式采用 BGRA 字节布局，可直接上传。
        uploadType = GL_UNSIGNED_BYTE;
    } else if (image.format() != QImage::Format_RGBA8888) {
        image = image.convertToFormat(QImage::Format_RGBA8888);
    }
    // 外部图像的行跨度可能不规则，仅在 GL 像素行长度无法表达时重新打包。
    if (image.bytesPerLine() % 4)
        image = image.copy();
    PixelTransferScope transfer(this, true, int(image.bytesPerLine() / 4));
    GLint activeTexture = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    glActiveTexture(GL_TEXTURE0);
    GLint textureBinding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureBinding);
    if (!m_bgTexture)
        glGenTextures(1, &m_bgTexture);
    glBindTexture(GL_TEXTURE_2D, m_bgTexture);
    // GDI DIBs wrapped as RGB32 can leave the unused fourth byte zero.
    // Use opaque texture storage so refraction never interprets BGRX as transparency.
    const bool opaque = !image.hasAlphaChannel();
    const bool sameStorage = m_bgWidth == image.width() && m_bgHeight == image.height()
        && m_bgTextureOpaque == opaque;
    if (sameStorage) {
        // 实时背景更新复用纹理存储，避免每帧分配造成驱动停顿。
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width(), image.height(),
                        uploadFormat, uploadType, image.constBits());
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, opaque ? GL_RGB8 : GL_RGBA8, image.width(), image.height(), 0,
                     uploadFormat, uploadType, image.constBits());
    }
    if (!sameStorage) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    reportGlErrors("texture-upload");
    glBindTexture(GL_TEXTURE_2D, GLuint(textureBinding));
    glActiveTexture(GLenum(activeTexture));
    m_bgTextureOpaque = opaque;
    m_bgWidth = image.width();
    m_bgHeight = image.height();
    m_bgDirty = false;
    m_blurCacheDirty = true;
}

void QtGlassFlowScene::renderBackgroundToFbo()
{
    if (!m_sceneFbo)
        return;
    m_sceneFbo->bind();
    glViewport(0, 0, m_sceneFbo->width(), m_sceneFbo->height());
    if (m_bgTexture) {
        glDisable(GL_BLEND);
        m_blitShader->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_bgTexture);
        m_blitShader->setUniformValue("u_texture", 0);
        m_blitShader->setUniformValue("u_flipY", !m_bgImageAlreadyFlipped);
        drawFullscreenQuad(m_blitShader);
        glBindTexture(GL_TEXTURE_2D, 0);
        m_blitShader->release();
    } else {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    m_sceneFbo->release();
}

bool QtGlassFlowScene::runGlassBlurPyramid(float radiusTexels)
{
    m_controlMipsReady = false;
    if (m_controlMipsUnavailable || !m_sceneFbo)
        return false;
    GLint textureUnits = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &textureUnits);
    if (textureUnits < LiquidGlassStyle::kControlCenterMaxBlurLevels + 2) {
        m_controlMipsUnavailable = true;
        return false;
    }
    if (!m_controlDownsampleShader) {
        m_controlDownsampleShader = new QOpenGLShaderProgram(this);
        if (!compileProgram(m_controlDownsampleShader, QStringLiteral(":/qtglassflow/shaders/blur_vertex.glsl"),
                            QStringLiteral(":/qtglassflow/shaders/control_downsample_fragment.glsl"))) {
            m_controlMipsUnavailable = true;
            return false;
        }
    }
    if (!m_controlDownsampleShader->isLinked()) {
        m_controlMipsUnavailable = true;
        return false;
    }
    const int requested = LiquidGlassStyle::controlCenterBlurLevels(radiusTexels);
    QVector<QSize> sizes;
    QSize size = m_sceneFbo->size();
    for (int level = 0; level < requested && size != QSize(1, 1); ++level) {
        size = QSize(qMax(1, size.width() / 2), qMax(1, size.height() / 2));
        sizes.append(size);
    }
    while (m_controlBlurFbos.size() > sizes.size()) delete m_controlBlurFbos.takeLast();
    for (int level = 0; level < sizes.size(); ++level) {
        if (level < m_controlBlurFbos.size() && m_controlBlurFbos[level]->size() != sizes[level]) {
            qDeleteAll(m_controlBlurFbos); m_controlBlurFbos.clear();
        }
        if (level < m_controlBlurFbos.size()) continue;
        auto *fbo = new QOpenGLFramebufferObject(sizes[level], m_sceneFbo->format());
        if (!fbo->isValid()) {
            delete fbo;
            qDeleteAll(m_controlBlurFbos); m_controlBlurFbos.clear();
            m_controlMipsUnavailable = true;
            return false;
        }
        m_controlBlurFbos.append(fbo);
        glBindTexture(GL_TEXTURE_2D, fbo->texture());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    auto *program = m_controlDownsampleShader;
    program->bind();
    program->setUniformValue("u_texture", 0);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_BLEND);
    bindFullscreenQuad(program);
    auto *source = m_sceneFbo;
    for (auto *target : std::as_const(m_controlBlurFbos)) {
        target->bind();
        glViewport(0, 0, target->width(), target->height());
        glBindTexture(GL_TEXTURE_2D, source->texture());
        program->setUniformValue("u_texelSize", QVector2D(1.f / source->width(), 1.f / source->height()));
        glDrawArrays(GL_TRIANGLES, 0, 6);
        source = target;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    releaseFullscreenQuad(program);
    program->release();
    m_controlMipsReady = true;
    return true;
}

void QtGlassFlowScene::runBlurPass(float backdropScale)
{
    if (!m_sceneFbo || !m_blurPingFbo)
        return;
    // 高画质逐像素覆盖高斯核，并利用线性过滤合并相邻采样；低画质降低密度与 FBO 分辨率。
    float scattering = 1.0f;
    const auto surface = m_materialStyle == LiquidGlassStyle::Style::LiquidGlass
        ? m_liquidGlassSurface : LiquidGlassStyle::Surface::Standard;
    if (surface == LiquidGlassStyle::Surface::Standard && m_fPower != 0.0f) {
        for (const GlassObject& object : std::as_const(m_objects)) {
            if (!object.visible)
                continue;
            const float curvature = LiquidGlassStyle::curvature(
                float(qMin(object.size.width(), object.size.height()) * .5), object.cornerRadius);
            scattering = qMax(scattering, 1.0f + (1.0f - curvature) * 2.4f);
        }
    }
    // 模糊半径上限提高到 32、次数到 8 后 sigma 会远超原来的 42；采样表固定 64 项，
    // 因此步长随半径放大，保证合并后每对采样合计不超过 63 项。
    float radiusAtTransparency = m_blurRadius * scattering;
    if (m_controlCenterCompositionEnabled && surface == LiquidGlassStyle::Surface::ContextMenu)
        radiusAtTransparency = LiquidGlassStyle::kControlCenterBlurRadius * m_blurRadius / LiquidGlassStyle::kBlurRadius;
    const float frost = 1.0f - m_liquidGlassTransparency;
    if (surface == LiquidGlassStyle::Surface::DesktopCard)
        radiusAtTransparency += frost * 8.2f;
    if (surface == LiquidGlassStyle::Surface::Gallery)
        radiusAtTransparency = galleryBlurRadius();
    const float sigma = blurSigma(radiusAtTransparency, backdropScale);
    const int radius = blurKernelRadius(sigma);
    const int baseStride = surface == LiquidGlassStyle::Surface::Dock || m_controlCenterCompositionEnabled ? 1
                         : m_renderScale < .7f ? 4 : m_renderScale < .9f ? 3
                         : m_renderScale < 1.2f ? 2 : 1;
    const int stride = qMax(baseStride, qCeil(radius / 126.0));
    if (!qFuzzyCompare(m_blurKernelSigma, sigma) || m_blurKernelStride != stride) {
        m_blurKernelSigma = sigma;
        m_blurKernelStride = stride;
        m_blurKernelSamples.clear();
        float total = 1.0f;
        for (int first = 1; first <= radius; first += 2 * stride) {
            const int second = first + stride;
            const float a = std::exp(-float(first * first) / (2 * sigma * sigma));
            const float b = second <= radius
                ? std::exp(-float(second * second) / (2 * sigma * sigma)) : 0.0f;
            const float weight = a + b;
            if (weight < 1e-8f)
                break;
            m_blurKernelSamples.append(QVector2D((first * a + second * b) / weight, weight));
            total += 2 * weight;
        }
        for (auto& sample : m_blurKernelSamples)
            sample.setY(sample.y() / total);
        m_blurKernelCenterWeight = 1.0f / total;
    }
    auto* program = blurProgram(int(m_blurKernelSamples.size()));
    program->bind();
    program->setUniformValue("u_resolution", QVector2D(float(m_sceneFbo->width()), float(m_sceneFbo->height())));
    // 连续背景帧只更换纹理内容；核参数未变化时不重复向驱动提交权重表。
    if (m_uploadedKernelProgram != program || m_uploadedKernelSigma != m_blurKernelSigma
        || m_uploadedKernelStride != m_blurKernelStride) {
        program->setUniformValue("u_centerWeight", m_blurKernelCenterWeight);
        program->setUniformValue("u_sampleCount", int(m_blurKernelSamples.size()));
        if (!m_blurKernelSamples.isEmpty())
            program->setUniformValueArray("u_samples", m_blurKernelSamples.constData(),
                                         int(m_blurKernelSamples.size()));
        m_uploadedKernelProgram = program;
        m_uploadedKernelSigma = m_blurKernelSigma;
        m_uploadedKernelStride = m_blurKernelStride;
    }
    program->setUniformValue("u_texture", 0);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_BLEND);
    bindFullscreenQuad(program);
    // 同尺寸的水平、垂直通道共用视口和顶点绑定，目标 FBO 直接切换。
    glViewport(0, 0, m_sceneFbo->width(), m_sceneFbo->height());
    GLuint source = m_sceneFbo->texture();
    for (int i = 0; i < m_blurIterations; ++i) {
        m_blurPingFbo->bind();
        glBindTexture(GL_TEXTURE_2D, source);
        program->setUniformValue("u_direction", QVector2D(1, 0));
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 水平通道已读完原背景，垂直通道写回场景纹理，两个同格式 FBO 即可完成全部迭代。
        m_sceneFbo->bind();
        glBindTexture(GL_TEXTURE_2D, m_blurPingFbo->texture());
        program->setUniformValue("u_direction", QVector2D(0, 1));
        glDrawArrays(GL_TRIANGLES, 0, 6);
        source = m_sceneFbo->texture();
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    releaseFullscreenQuad(program);
    program->release();
}

QPointF QtGlassFlowScene::widgetToNdc(const QPointF &point) const
{
    const float w = float(width());
    const float h = float(height());
    if (w <= 0 || h <= 0)
        return QPointF();
    return QPointF(point.x() / w * 2.0 - 1.0, 1.0 - point.y() / h * 2.0);
}

QSizeF QtGlassFlowScene::widgetSizeToNdc(const QSizeF &size) const
{
    const float w = float(width());
    const float h = float(height());
    if (w <= 0 || h <= 0)
        return QSizeF();
    return QSizeF(size.width() / w * 2.0, size.height() / h * 2.0);
}

void QtGlassFlowScene::setGlassClipRect(const QRectF &rect)
{
    if (m_glassClipRect == rect)
        return;
    m_glassClipRect = rect;
    update();
}

void QtGlassFlowScene::setGlassObjectClipRect(int index, const QRectF &rect)
{
    if (index < 0 || index >= m_objects.size() || m_objects[index].viewport == rect)
        return;
    m_objects[index].viewport = rect;
    update();
}

void QtGlassFlowScene::renderGlassObject(int index)
{
    if (index < 0 || index >= m_objects.size() || !m_objects[index].visible || m_objects[index].opacity <= 0.f)
        return;
    const GlassObject &object = m_objects[index];

    // 将片元绘制限制在当前对象及相连对象的并集，额外扩展一像素以保留边缘覆盖率。
    QRectF drawBounds(object.position, object.size);
    if (object.pointerSide != PointerSide::None) {
        const auto center = drawBounds.center();
        if (object.pointerSide == PointerSide::Bottom || object.pointerSide == PointerSide::Top) {
            const qreal y = object.pointerSide == PointerSide::Bottom ? drawBounds.bottom() : drawBounds.top() - object.pointerDepth;
            drawBounds = drawBounds.united(QRectF(center.x()+object.pointerOffset-object.pointerWidth/2,
                y,object.pointerWidth,object.pointerDepth));
        } else {
            const qreal x = object.pointerSide == PointerSide::Right ? drawBounds.right() : drawBounds.left() - object.pointerDepth;
            drawBounds = drawBounds.united(QRectF(x,center.y()+object.pointerOffset-object.pointerWidth/2,
                object.pointerDepth,object.pointerWidth));
        }
    }
    if (object.rotation != 0) {
        const QPointF center = QRectF(object.position,object.size).center();
        QTransform rotation; rotation.translate(center.x(),center.y()); rotation.rotate(object.rotation);
        rotation.translate(-center.x(),-center.y()); drawBounds=rotation.mapRect(drawBounds);
    }
    for (const Connection &connection : std::as_const(m_connections)) {
        if (connection.objA != index && connection.objB != index)
            continue;
        const int other = connection.objA == index ? connection.objB : connection.objA;
        if (other >= 0 && other < m_objects.size() && m_objects[other].visible)
            drawBounds = drawBounds.united(QRectF(m_objects[other].position,
                                                   m_objects[other].size));
    }
    const qreal deviceScale = devicePixelRatioF();
    const int nativeWidth = qMax(1, qRound(width() * deviceScale));
    const int nativeHeight = qMax(1, qRound(height() * deviceScale));
    qreal padding = m_liquidGlassSurface == LiquidGlassStyle::Surface::DesktopCard
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass ? 3.0 : 1.5;
    if (m_controlCenterCompositionEnabled && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass) {
        const auto specular = LiquidGlassStyle::controlCenterSpecular(float(deviceScale));
        padding = qMax(padding, (2 * specular.heightPixels + .5) / deviceScale);
    }
    drawBounds.adjust(-padding, -padding, padding, padding);
    if (m_glassClipRect)
        drawBounds = drawBounds.intersected(*m_glassClipRect);
    if (object.viewport)
        drawBounds = drawBounds.intersected(*object.viewport);
    if (drawBounds.isEmpty())
        return;
    const int left = qMax(0, qFloor(drawBounds.left() * deviceScale));
    const int top = qMax(0, qFloor(drawBounds.top() * deviceScale));
    const int right = qMin(nativeWidth, qCeil(drawBounds.right() * deviceScale));
    const int bottom = qMin(nativeHeight, qCeil(drawBounds.bottom() * deviceScale));
    if (right <= left || bottom <= top)
        return;
    glEnable(GL_SCISSOR_TEST);
    glScissor(left, nativeHeight - bottom, right - left, bottom - top);

    const QPointF centerWidget(object.position.x() + object.size.width() * .5,
                               object.position.y() + object.size.height() * .5);
    const QPointF centerNdc = widgetToNdc(centerWidget);
    const QSizeF fullNdc = widgetSizeToNdc(object.size);
    const QSizeF halfNdc(fullNdc.width() * .5, fullNdc.height() * .5);
    const float power = object.powerFactor > 0 ? object.powerFactor : m_globalPower;
    m_glassShader->bind();
    m_glassShader->setUniformValue("u_blurredTex", 0);
    QVector4D backdropTransform(1, 1, 0, 0);
    if (!m_backgroundSourceRect.isEmpty()) {
        const float sourceWidth = float(m_backgroundSourceRect.width());
        const float sourceHeight = float(m_backgroundSourceRect.height());
        // The source rectangle is in top-left widget coordinates and texture UV starts at the bottom left.
        backdropTransform = QVector4D(width() / sourceWidth, height() / sourceHeight,
            -m_backgroundSourceRect.x() / sourceWidth,
            (m_backgroundSourceRect.y() + m_backgroundSourceRect.height() - height()) / sourceHeight);
    }
    m_glassShader->setUniformValue("u_backdropTransform", backdropTransform);
    m_glassShader->setUniformValue("u_objCenter", QVector2D(centerNdc.x(), centerNdc.y()));
    m_glassShader->setUniformValue("u_objHalfSize", QVector2D(halfNdc.width(), halfNdc.height()));
    const float dpr = float(devicePixelRatioF());
    m_glassShader->setUniformValue("u_objHalfSizePx", QVector2D(float(object.size.width()) * dpr * .5f,
                                                                   float(object.size.height()) * dpr * .5f));
    m_glassShader->setUniformValue("u_cornerRadiusPx", float(object.cornerRadius * dpr));
    const bool separateGalleryBottom = m_liquidGlassSurface == LiquidGlassStyle::Surface::Gallery
        && m_galleryBottomRadius >= 0.0;
    m_glassShader->setUniformValue("u_bottomCornerRadiusPx",
        float(separateGalleryBottom ? m_galleryBottomRadius : object.cornerRadius) * dpr);
    m_glassShader->setUniformValue("u_squareCorners", object.squareCorners || separateGalleryBottom);
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu) {
        const bool menuComposition = m_appKitMenuCompositionEnabled
            && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        m_glassShader->setUniformValue("u_appKitMenuComposition", menuComposition);
        const bool opaque = centerUsesOpaqueMaterial();
        m_glassShader->setUniformValue("u_centerOpaque", opaque);
        if (opaque) {
            const auto &access = VisualAccessibility::instance()->state();
            const QColor color = access.highContrastTheme ? access.surface
                : (m_darkModeEnabled ? QColor(45, 45, 45) : QColor(246, 246, 246));
            m_glassShader->setUniformValue("u_centerOpaqueColor", color);
        }
        const bool notificationComposition = m_notificationCompositionEnabled
            && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        m_glassShader->setUniformValue("u_notificationComposition", notificationComposition);
        if (notificationComposition) {
            const QColor tint = ShellAppearance::color("notificationPanel.glassTint", m_darkModeEnabled);
            const QColor rim = ShellAppearance::color("notificationPanel.glassRim", m_darkModeEnabled);
            const float rimWidth = ShellAppearance::number("notificationPanel.glassRimWidth");
            const float saturation = ShellAppearance::number("notificationPanel.glassSaturation");
            m_glassShader->setUniformValue("u_notificationTint", tint);
            m_glassShader->setUniformValue("u_notificationRim", rim);
            m_glassShader->setUniformValue("u_notificationOptics", QVector2D(rimWidth, saturation));
            const float subdued = float(ShellAppearance::number("notificationPanel.subduedStrength"));
            m_glassShader->setUniformValue("u_notificationSubdued", subdued * object.notificationSubdued);
            const auto optics = LiquidGlassStyle::notificationGlassOptics(m_fPower, m_darkModeEnabled,
                object.notificationSubdued, VisualAccessibility::instance()->state().reduceMotion);
            const float texelsPerPoint = dpr * backdropRenderScale();
            m_glassShader->setUniformValue("u_notificationCard", object.notificationCard);
            m_glassShader->setUniformValue("u_notificationFace", QVector4D(optics.black, optics.white,
                optics.tintOpacity, optics.fillBlurAmount));
            m_glassShader->setUniformValue("u_notificationBlurFillRadius", optics.fillBlurRadius * texelsPerPoint);
            m_glassShader->setUniformValue("u_controlRefraction", QVector4D(optics.refractionHeight * dpr,
                0, optics.refractionAmount * dpr, 0));
            m_glassShader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, optics.refractionOpacity, 0));
            m_glassShader->setUniformValue("u_controlBlurRadius",
                (object.notificationCard ? optics.blurRadius : 4.f) * texelsPerPoint);
            m_glassShader->setUniformValue("u_controlBlurAlpha", QVector4D(1, 0, 0, 0));
            m_glassShader->setUniformValue("u_controlBlurDistances", QVector4D());
            m_glassShader->setUniformValue("u_controlSpecular",
                QVector4D(.5f * dpr, -.5f * dpr, float(std::cos(1.8500490071139892)), .4f));
            m_glassShader->setUniformValue("u_controlSpecularBias", -.25f);
        }
        const bool controlComposition = m_controlCenterCompositionEnabled && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        m_glassShader->setUniformValue("u_controlCenterComposition", controlComposition);
        if (controlComposition) {
            float outerDepth = float(qMin(object.size.width(), object.size.height())), largestArea = 0;
            for (const auto &candidate : m_objects) {
                const float area = float(candidate.size.width() * candidate.size.height());
                if (candidate.visible && area > largestArea) {
                    largestArea = area;
                    outerDepth = float(qMin(candidate.size.width(), candidate.size.height()));
                }
            }
            const auto &access = VisualAccessibility::instance()->state();
            const auto optics = LiquidGlassStyle::controlCenterAccessibleOptics(float(qMin(object.size.width(), object.size.height())),
                outerDepth, m_fPower, m_darkModeEnabled, access.increasedContrast, access.reduceMotion);
            m_glassShader->setUniformValue("u_controlContrastInk", QVector4D(access.ink.redF(), access.ink.greenF(), access.ink.blueF(), 1));
            m_glassShader->setUniformValue("u_controlContrastWidth", access.increasedContrast ? 1.f : 0.f);
            m_glassShader->setUniformValue("u_controlRefraction", QVector4D(optics.innerHeight * dpr, optics.outerHeight * dpr,
                optics.innerAmount * dpr, optics.outerAmount * dpr));
            m_glassShader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, optics.outerOpacity, 0));
            m_glassShader->setUniformValue("u_controlYcc", QVector4D(optics.black, optics.white, optics.saturation, 1));
            const auto specular = LiquidGlassStyle::controlCenterSpecular(dpr);
            m_glassShader->setUniformValue("u_controlSpecular", QVector4D(specular.heightPixels,
                specular.effectOffsetPixels, specular.spreadCosine, specular.amount));
            m_glassShader->setUniformValue("u_controlSpecularBias", specular.colorBias);
            m_glassShader->setUniformValue("u_controlOriginalTex", 1);
            m_glassShader->setUniformValue("u_controlOriginalFlipY", !m_bgImageAlreadyFlipped);
            const float radius = m_blurIterations > 0 ? LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, dpr, access.reduceMotion) : 0.f;
            m_glassShader->setUniformValue("u_controlBlurRadius", radius);
            const auto &alpha = LiquidGlassStyle::kControlCenterBlurOpacities;
            m_glassShader->setUniformValue("u_controlBlurAlpha", QVector4D(alpha[0], alpha[0]-alpha[1], alpha[1]-alpha[2], alpha[2]-alpha[3]));
            const auto &distance = LiquidGlassStyle::kControlCenterBlurDistances;
            m_glassShader->setUniformValue("u_controlBlurDistances", QVector4D(distance[0]*dpr, distance[1]*dpr, distance[2]*dpr, distance[3]*dpr));
        }
        if (controlComposition || notificationComposition) {
            m_glassShader->setUniformValue("u_controlMipsEnabled", m_controlMipsReady);
            m_glassShader->setUniformValue("u_controlMaxLod", float(m_controlBlurFbos.size()));
            GLint units[LiquidGlassStyle::kControlCenterMaxBlurLevels];
            for (int i = 0; i < LiquidGlassStyle::kControlCenterMaxBlurLevels; ++i)
                units[i] = m_controlBlurFbos.isEmpty() ? 0 : 2 + qMin(i, int(m_controlBlurFbos.size()) - 1);
            m_glassShader->setUniformValueArray("u_controlMips[0]", units, LiquidGlassStyle::kControlCenterMaxBlurLevels);
        }
        if (menuComposition) {
            const auto composition = LiquidGlassStyle::menuBackdropComposition(m_darkModeEnabled);
            m_glassShader->setUniformValue("u_menuBackdropSaturation", composition.saturation);
            m_glassShader->setUniformValue("u_menuBackdropFill", QVector4D(composition.fillRed,
                composition.fillGreen, composition.fillBlue, composition.fillAlpha));
            m_glassShader->setUniformValue("u_menuBackdropLimit", composition.brightnessLimit);
            const QColor rim = ShellAppearance::color("menu.materialRim", m_darkModeEnabled);
            m_glassShader->setUniformValue("u_menuMaterialRim", QVector4D(rim.redF(), rim.greenF(), rim.blueF(), rim.alphaF()));
            m_glassShader->setUniformValue("u_menuMaterialRimWidth", float(ShellAppearance::number("menu.materialRimWidth") * dpr));
        }
        m_glassShader->setUniformValue("u_continuousCorners",
            object.continuousCorners && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass);
        m_glassShader->setUniformValue("u_objectFillEnabled", object.fill.has_value());
        if (object.fill) {
            const auto rgba = [](const QColor& c) {
                return QVector4D(c.redF(), c.greenF(), c.blueF(), c.alphaF());
            };
            m_glassShader->setUniformValue("u_objectFillTop", rgba(object.fill->top));
            m_glassShader->setUniformValue("u_objectFillBottom", rgba(object.fill->bottom));
            m_glassShader->setUniformValue("u_objectFillRim", rgba(object.fill->rim));
            m_glassShader->setUniformValue("u_objectFillRimWidth", object.fill->rimWidth * dpr);
            m_glassShader->setUniformValue("u_objectFillOpacity", m_glassPresentationOpacity * object.opacity);
            QVector4D clip;
            if (!object.fill->clipRect.isEmpty()) {
                // Menu foreground layers and their host clip are axis aligned.
                const auto offset = object.fill->clipRect.center() - centerWidget;
                clip = QVector4D(offset.x() * dpr, -offset.y() * dpr,
                    object.fill->clipRect.width() * dpr * .5f, object.fill->clipRect.height() * dpr * .5f);
            }
            m_glassShader->setUniformValue("u_objectFillClip", clip);
            m_glassShader->setUniformValue("u_objectFillClipRadius", object.fill->clipRadius * dpr);
        }
    }
    const float radians = qDegreesToRadians(object.rotation);
    m_glassShader->setUniformValue("u_objectRotation", QVector2D(std::cos(radians),std::sin(radians)));
    m_glassShader->setUniformValue("u_pointerSide",int(object.pointerSide));
    const float pointerSign = object.pointerSide == PointerSide::Left || object.pointerSide == PointerSide::Right ? -1 : 1;
    m_glassShader->setUniformValue("u_pointer",QVector4D(object.pointerOffset*dpr*pointerSign,
        object.pointerWidth*dpr,object.pointerDepth*dpr,object.pointerOverlap*dpr));
    m_glassShader->setUniformValue("u_curvature", LiquidGlassStyle::curvature(
        float(qMin(object.size.width(), object.size.height()) * .5), object.cornerRadius));
    m_glassShader->setUniformValue("u_powerFactor", power);
    m_glassShader->setUniformValue("u_fPower", m_fPower);
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass) {
        const float depth = float(qMin(object.size.width(), object.size.height()));
        const auto refraction = LiquidGlassStyle::dockRefraction(depth, m_fPower, m_darkModeEnabled);
        m_glassShader->setUniformValue("u_dockRefraction", QVector4D(
            refraction.innerHeight * dpr, refraction.outerHeight * dpr,
            refraction.innerAmount * dpr, refraction.outerAmount * dpr));
        // The fragment SDF is in device pixels; convert native logical-point
        // thresholds with the lobes (26B131, DesignLibrary 0x195eec61c).
        m_glassShader->setUniformValue("u_dockRefractionMix", QVector4D(
            refraction.outerDistance0 * dpr, refraction.outerDistance1 * dpr,
            refraction.outerOpacity, 0.0f));
    }
    // 降低高画质抖动强度，最高画质关闭抖动，避免确定性像素图案形成细网格。
    const float ditherWeight = qBound(0.0f, (1.5f - m_renderScale) / 0.9f, 1.0f);
    const float dither = qMin(m_noiseAmount, 1.0f / 255.0f) * ditherWeight;
    m_glassShader->setUniformValue("u_noise", dither);
    m_glassShader->setUniformValue("u_edgeAaScale",
                                   qBound(0.85f, 0.65f + m_renderScale * 0.45f, 1.30f));
    m_glassShader->setUniformValue("u_opacity", m_glassOpacity * m_glassPresentationOpacity * object.opacity);
    m_glassShader->setUniformValue("u_liquidGlassSurface", int(m_liquidGlassSurface));
    m_glassShader->setUniformValue("u_liquidGlassTransparency", m_liquidGlassTransparency);
    m_glassShader->setUniformValue("u_darkMode", m_darkModeEnabled);
    m_glassShader->setUniformValue("u_devicePixelRatio", dpr);
    m_glassShader->setUniformValue("u_materialStyle", LiquidGlassStyle::styleIndex(m_materialStyle));
    m_glassShader->setUniformValue("u_frost", m_frost);
    m_glassShader->setUniformValue("u_saturation", m_saturation);
    m_glassShader->setUniformValue("u_hairline", m_hairline);
    m_glassShader->setUniformValue("u_milk", m_milk);
    m_glassShader->setUniformValue("u_lightSurface", m_lightSurface);
    m_glassShader->setUniformValue("u_wallpaperTintEnabled", m_wallpaperTintEnabled);
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::DesktopCard) {
        static const QVector3D lightTone(ShellAppearance::number("widget.desktopClearLuminance.light"),
                                         ShellAppearance::number("widget.desktopClearLift.light"),
                                         ShellAppearance::number("widget.desktopClearChroma.light"));
        static const QVector3D darkTone(ShellAppearance::number("widget.desktopClearLuminance.dark"),
                                        ShellAppearance::number("widget.desktopClearLift.dark"),
                                        ShellAppearance::number("widget.desktopClearChroma.dark"));
        m_glassShader->setUniformValue("u_desktopClearTone", m_darkModeEnabled ? darkTone : lightTone);
    }
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::DesktopCard && m_darkModeEnabled) {
        static const float sideReduction = ShellAppearance::number("widget.desktopDarkClearSideReflectionReduction");
        m_glassShader->setUniformValue("u_desktopDarkSideReflectionReduction", sideReduction);
        static const QVector4D reflection = [] {
            const QColor reduction = ShellAppearance::sourceColor("widget.desktopDarkOuterReflectionReduction");
            return QVector4D(reduction.redF(), reduction.greenF(), reduction.blueF(),
                             ShellAppearance::number("widget.desktopDarkOuterReflectionWidth"));
        }();
        m_glassShader->setUniformValue("u_desktopDarkOuterReflection", reflection);
    }
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::Gallery && m_darkModeEnabled) {
        m_glassShader->setUniformValue("u_galleryDarkClearUpperTint",
            ShellAppearance::sourceColor("widget.galleryDarkClearUpperTint"));
        m_glassShader->setUniformValue("u_galleryDarkClearLowerTint",
            ShellAppearance::sourceColor("widget.galleryDarkClearLowerTint"));
    }
    m_glassShader->setUniformValue("u_userTint", QVector4D(m_userTint.redF(),m_userTint.greenF(),m_userTint.blueF(),m_userTintAmount));

    QVector<QVector2D> centers, halves;
    QVector<float> powers, strengths;
    for (const Connection &connection : std::as_const(m_connections)) {
        if (connection.objA != index && connection.objB != index)
            continue;
        const int other = connection.objA == index ? connection.objB : connection.objA;
        if (other < 0 || other >= m_objects.size() || !m_objects[other].visible)
            continue;
        const GlassObject &otherObject = m_objects[other];
        const QPointF center(otherObject.position.x() + otherObject.size.width() * .5,
                             otherObject.position.y() + otherObject.size.height() * .5);
        const QPointF ndc = widgetToNdc(center);
        const QSizeF hs = widgetSizeToNdc(otherObject.size);
        centers.append(QVector2D(ndc.x(), ndc.y()));
        halves.append(QVector2D(hs.width() * .5f, hs.height() * .5f));
        powers.append(otherObject.powerFactor > 0 ? otherObject.powerFactor : m_globalPower);
        strengths.append(connection.strength);
        if (centers.size() >= 8)
            break;
    }
    const int count = centers.size();
    m_glassShader->setUniformValue("u_numConnections", count);
    if (count > 0) {
        m_glassShader->setUniformValueArray("u_connCenterB", centers.constData(), count);
        m_glassShader->setUniformValueArray("u_connHalfSizeB", halves.constData(), count);
        m_glassShader->setUniformValueArray("u_connPowerB", powers.constData(), count, 1);
        m_glassShader->setUniformValueArray("u_connStrength", strengths.constData(), count, 1);
    }
    const bool controlOriginal = m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled)
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    if (controlOriginal) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m_bgTexture);
        if (m_controlMipsReady) {
            for (int i = 0; i < m_controlBlurFbos.size(); ++i) {
                glActiveTexture(GL_TEXTURE2 + i);
                glBindTexture(GL_TEXTURE_2D, m_controlBlurFbos[i]->texture());
            }
        }
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_sceneFbo ? m_sceneFbo->texture() : 0);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawFullscreenQuad(m_glassShader);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (controlOriginal) {
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);
        if (m_controlMipsReady) {
            for (int i = 0; i < m_controlBlurFbos.size(); ++i) {
                glActiveTexture(GL_TEXTURE2 + i); glBindTexture(GL_TEXTURE_2D, 0);
            }
        }
        glActiveTexture(GL_TEXTURE0);
    }
    m_glassShader->release();
    glDisable(GL_SCISSOR_TEST);
}

void QtGlassFlowScene::updateConnections()
{
    if (!m_connectionsDirty)
        return;
    m_connections.clear();
    if (m_attractionDist <= 0) {
        m_connectionsDirty = false;
        return;
    }
    for (int i = 0; i < m_objects.size(); ++i) {
        if (!m_objects[i].visible || m_objects[i].rotation != 0 || m_objects[i].pointerSide != PointerSide::None)
            continue;
        for (int j = i + 1; j < m_objects.size(); ++j) {
            if (!m_objects[j].visible || m_objects[j].rotation != 0 || m_objects[j].pointerSide != PointerSide::None)
                continue;
            const QPointF a(m_objects[i].position.x() + m_objects[i].size.width() * .5,
                            m_objects[i].position.y() + m_objects[i].size.height() * .5);
            const QPointF b(m_objects[j].position.x() + m_objects[j].size.width() * .5,
                            m_objects[j].position.y() + m_objects[j].size.height() * .5);
            const float dx = float(a.x() - b.x());
            const float dy = float(a.y() - b.y());
            const float distance = std::sqrt(dx * dx + dy * dy);
            const float ra = float(qMin(m_objects[i].size.width(), m_objects[i].size.height()) * .5);
            const float rb = float(qMin(m_objects[j].size.width(), m_objects[j].size.height()) * .5);
            const float gap = distance - ra - rb;
            if (gap < m_attractionDist)
                m_connections.append({i, j, qBound(0.0f, 1.0f - gap / m_attractionDist, 1.0f)});
        }
    }
    m_connectionsDirty = false;
}

void QtGlassFlowScene::setImageAntialiasingEnabled(bool enabled)
{
    if (m_imageAntialiasingEnabled == enabled)
        return;
    m_imageAntialiasingEnabled = enabled;
    update();
}

bool QtGlassFlowScene::prepareAntialiasingTarget(const QSize& nativeSize)
{
    if (!m_imageAntialiasingEnabled) {
        delete m_antialiasingFbo;
        m_antialiasingFbo = nullptr;
        return false;
    }
    if (m_antialiasingUnavailable)
        return false;
    if (m_antialiasingFbo && m_antialiasingFbo->size() == nativeSize)
        return true;
    delete m_antialiasingFbo;
    m_antialiasingFbo = nullptr;
    if (QOpenGLFramebufferObject::hasOpenGLFramebufferBlit()) {
        GLint maximum = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maximum);
        for (int samples = qMin(8, maximum); samples >= 2; samples /= 2) {
            QOpenGLFramebufferObjectFormat format;
            format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
            format.setInternalTextureFormat(GL_RGBA8);
            format.setSamples(samples);
            auto* target = new QOpenGLFramebufferObject(nativeSize, format);
            if (target->isValid() && target->format().samples() >= 2) {
                m_antialiasingFbo = target;
                return true;
            }
            delete target;
        }
    }
    // 不支持多重采样的驱动保留原生绘制，后续帧不重复申请失败的目标。
    m_antialiasingUnavailable = true;
    RenderDiagnostics::write("render.image-aa.unavailable", QStringLiteral("MSAA unavailable"));
    return false;
}

void QtGlassFlowScene::paintGL()
{
    QElapsedTimer frameCosts;
    const bool finishStages = m_measureFrameStages && qEnvironmentVariableIsSet("WIDGET_PROFILE_SYNC_GPU");
    if (m_measureFrameStages) frameCosts.start();
    // 暂停只停止自动调度；Qt 主动请求绘制时仍须完整重建帧，避免呈现失效 FBO 内容。
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glBlendEquation(GL_FUNC_ADD);
    const qreal dpr = devicePixelRatioF();
    const int nativePixelWidth = qMax(1, qRound(width() * dpr));
    const int nativePixelHeight = qMax(1, qRound(height() * dpr));
    const QSize nativeSize(nativePixelWidth, nativePixelHeight);
    const float backdropScale = backdropRenderScale();
    const QSize backdropSize = backdropPixelSize(nativeSize);
    const bool nativeControl = m_controlCenterCompositionEnabled
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool nativeNotification = m_notificationCompositionEnabled
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool requiresBackdrop = m_liquidGlassSurface == LiquidGlassStyle::Surface::Gallery ||
        (m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu &&
         (m_controlCenterCompositionEnabled || m_appKitMenuCompositionEnabled || nativeNotification));
    const bool opaqueCenter = centerUsesOpaqueMaterial();
    const bool targetsReady = m_gpuReady && (opaqueCenter || createFBOs(backdropSize.width(), backdropSize.height()));

    if (m_glassRenderingEnabled && targetsReady && !opaqueCenter && (!requiresBackdrop || !m_bgImage.isNull())) {
        if (m_bgDirty)
            loadBackgroundTexture();
        updateConnections();
        if (finishStages) glFinish();
        if (m_measureFrameStages) m_lastFrameStagesNs[0] = frameCosts.nsecsElapsed();
        if (m_blurCacheDirty) {
            renderBackgroundToFbo();
            m_controlMipsReady = false;
            if (nativeControl) {
                const float radius = m_blurIterations > 0
                    ? LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, float(dpr),
                        VisualAccessibility::instance()->state().reduceMotion) : 0.f;
                runGlassBlurPyramid(radius);
            } else if (nativeNotification) {
                const auto optics = LiquidGlassStyle::notificationGlassOptics(m_fPower, m_darkModeEnabled, 1.f);
                runGlassBlurPyramid(optics.blurRadius * float(dpr) * backdropScale);
            } else
                runBlurPass(backdropScale);
            m_blurCacheDirty = false;
        }
    }

    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[1] = frameCosts.nsecsElapsed();
    const bool multisampled = prepareAntialiasingTarget(nativeSize);
    glBindFramebuffer(GL_FRAMEBUFFER, multisampled ? m_antialiasingFbo->handle()
                                                 : defaultFramebufferObject());
    if (multisampled)
        glEnable(GL_MULTISAMPLE);
    // 最终帧缓冲保持屏幕原生分辨率，背景与模糊缓存使用材质的采样倍率。
    glViewport(0, 0, nativePixelWidth, nativePixelHeight);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (m_glassRenderingEnabled && targetsReady
        && (opaqueCenter || ((!requiresBackdrop || m_bgTexture)
                             && (!(nativeControl || nativeNotification) || m_controlMipsReady)))) {
        for (int i = 0; i < m_objects.size(); ++i)
            if (i != m_topmostGlassObject) renderGlassObject(i);
        renderGlassObject(m_topmostGlassObject);
    }
    glDisable(GL_BLEND);
    reportGlErrors("glass-paint");
    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[2] = frameCosts.nsecsElapsed();

    // 多重采样只增加几何覆盖率，文字仍在原生像素上生成和混合，不经过缩放。
    QOpenGLPaintDevice device(nativeSize);
    device.setDevicePixelRatio(dpr);
    // QWidget::grab and child invalidations install a system clip on the
    // widget paint engine. The GL target is rebuilt in full above, so its ink
    // must use an independent paint device in both AA paths.
    QPaintDevice* overlayDevice = &device;
    m_textRenderer.begin(overlayDevice, nativeSize);
    GraphicsQuality::Scope imageQuality(m_imageAntialiasingEnabled);
    QPainter painter(overlayDevice);
    painter.setRenderHint(QPainter::Antialiasing, m_imageAntialiasingEnabled);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_imageAntialiasingEnabled);
    painter.setRenderHint(QPainter::TextAntialiasing,
                          !(painter.font().styleStrategy() & QFont::NoAntialias));
    paintOverlay(painter);
    painter.end();
    m_textRenderer.end();
    if (multisampled) {
        glDisable(GL_SCISSOR_TEST);
        auto* gl = context()->extraFunctions();
        gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, m_antialiasingFbo->handle());
        gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, defaultFramebufferObject());
        gl->glBlitFramebuffer(0, 0, nativePixelWidth, nativePixelHeight,
                              0, 0, nativePixelWidth, nativePixelHeight,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    }
    reportGlErrors("overlay-paint");
    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[3] = frameCosts.nsecsElapsed();
    ++m_frameRevision;
    if (RenderDiagnostics::enabled() && m_diagnosticsClock.elapsed() >= 5000) {
        const qint64 elapsed = m_diagnosticsClock.restart();
        RenderDiagnostics::write("render.heartbeat", QString("surface=0x%1 hwnd=0x%2 frame=%3 fps=%4 suspended=%5 visible=%6 geometry=%7,%8,%9x%10 DPR=%11 scale=%12 defaultFbo=%13 captureCache=%14 snapshotReads=%15")
            .arg(quintptr(this), 0, 16).arg(quintptr(effectiveWinId()), 0, 16).arg(m_frameRevision)
            .arg((m_frameRevision - m_diagnosticsFrames) * 1000.0 / qMax<qint64>(1, elapsed), 0, 'f', 1)
            .arg(m_renderingSuspended).arg(isVisible()).arg(x()).arg(y()).arg(width()).arg(height())
            .arg(devicePixelRatioF()).arg(m_renderScale).arg(defaultFramebufferObject())
            .arg(!m_blurCacheDirty).arg(m_snapshotReadbacks));
        m_diagnosticsFrames = m_frameRevision;
    }
    if (m_measureFrameStages) m_lastFrameStagesNs[4] = frameCosts.nsecsElapsed();
    emit frameRendered();
}

QImage QtGlassFlowScene::surfaceSnapshot(bool nativeResolution)
{
    if (!isValid() || m_frameRevision == 0)
        return {};
    const QSize expectedNative(qRound(width() * devicePixelRatioF()), qRound(height() * devicePixelRatioF()));
    if (m_snapshotRevision == m_frameRevision && !m_surfaceSnapshot.isNull()
        && (!nativeResolution || m_surfaceSnapshot.size() == expectedNative))
        return m_surfaceSnapshot;

    QOpenGLContext* previous = QOpenGLContext::currentContext();
    QSurface* previousSurface = previous ? previous->surface() : nullptr;
    // makeCurrent 会绑定默认 FBO；已处于此上下文时先保留调用者的离屏目标。
    if (previous != context())
        makeCurrent();
    if (QOpenGLContext::currentContext() != context())
    {
        RenderDiagnostics::write("gl.make-current.failed", QString("surface=0x%1 contextValid=%2")
            .arg(quintptr(this), 0, 16).arg(context() && context()->isValid()), 1000);
        return m_surfaceSnapshot;
    }
    const QSize native(qRound(width() * devicePixelRatioF()), qRound(height() * devicePixelRatioF()));
    // 快照不放大原生帧缓冲；超采样只用于玻璃与背景处理，避免重叠卡片重复缩放。
    const QSize reduced(qMax(1, qRound(native.width() * (nativeResolution ? 1.0f : qMin(1.0f, m_renderScale)))),
                        qMax(1, qRound(native.height() * (nativeResolution ? 1.0f : qMin(1.0f, m_renderScale)))));
    QSize readSize = native;
    const bool canBlit = QOpenGLFramebufferObject::hasOpenGLFramebufferBlit();
    GLint readFramebuffer = 0, drawFramebuffer = 0;
    glGetIntegerv(canBlit ? GL_READ_FRAMEBUFFER_BINDING : GL_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (canBlit)
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    if (canBlit) {
        if (!m_snapshotFbo || m_snapshotFbo->size() != reduced) {
            delete m_snapshotFbo;
            m_snapshotFbo = new QOpenGLFramebufferObject(reduced);
        }
        if (m_snapshotFbo->isValid()) {
            auto* gl = context()->extraFunctions();
            gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, defaultFramebufferObject());
            gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_snapshotFbo->handle());
            gl->glBlitFramebuffer(0, 0, native.width(), native.height(),
                                  0, 0, reduced.width(), reduced.height(), GL_COLOR_BUFFER_BIT, GL_LINEAR);
            glBindFramebuffer(GL_FRAMEBUFFER, m_snapshotFbo->handle());
            readSize = reduced;
        }
    }
    QImage pixels(readSize, QImage::Format_RGBA8888_Premultiplied);
    {
        PixelTransferScope transfer(this, false);
        glReadPixels(0, 0, readSize.width(), readSize.height(), GL_RGBA, GL_UNSIGNED_BYTE, pixels.bits());
        reportGlErrors("snapshot-read");
    }
    if (canBlit) {
        auto* gl = context()->extraFunctions();
        gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(readFramebuffer));
        gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(drawFramebuffer));
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(readFramebuffer));
    }
    doneCurrent();
    if (previous && previousSurface)
        previous->makeCurrent(previousSurface);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    pixels = pixels.flipped(Qt::Vertical);
#else
    pixels = pixels.mirrored(false, true);
#endif
    if (pixels.size() != reduced)
        pixels = pixels.scaled(reduced, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    m_surfaceSnapshot = std::move(pixels);
    m_snapshotRevision = m_frameRevision;
    ++m_snapshotReadbacks;
    return m_surfaceSnapshot;
}

void QtGlassFlowScene::paintOverlay(QPainter &painter)
{
    Q_UNUSED(painter);
}

bool QtGlassFlowScene::hitTest(int index, const QPointF &point) const
{
    if (index < 0 || index >= m_objects.size())
        return false;
    const GlassObject &object = m_objects[index];
    if (!object.visible || object.size.width() <= 0 || object.size.height() <= 0)
        return false;
    if (object.rotation != 0 || object.pointerSide != PointerSide::None) {
        const QRectF bounds(object.position,object.size);
        QTransform rotation; rotation.translate(bounds.center().x(),bounds.center().y());
        rotation.rotate(object.rotation); rotation.translate(-bounds.center().x(),-bounds.center().y());
        const QPointF local=rotation.inverted().map(point);
        QPainterPath panel;
        panel.addRoundedRect(bounds,object.cornerRadius,object.cornerRadius);
        if (panel.contains(local)) return true;
        if (object.pointerSide == PointerSide::None) return false;
        const qreal half=object.pointerWidth/2, offset=object.pointerOffset;
        QPolygonF triangle;
        if (object.pointerSide == PointerSide::Bottom)
            triangle << QPointF(bounds.center().x()+offset-half,bounds.bottom()-object.pointerOverlap)
                     << QPointF(bounds.center().x()+offset+half,bounds.bottom()-object.pointerOverlap)
                     << QPointF(bounds.center().x()+offset,bounds.bottom()+object.pointerDepth);
        else if (object.pointerSide == PointerSide::Top)
            triangle << QPointF(bounds.center().x()+offset-half,bounds.top()+object.pointerOverlap)
                     << QPointF(bounds.center().x()+offset+half,bounds.top()+object.pointerOverlap)
                     << QPointF(bounds.center().x()+offset,bounds.top()-object.pointerDepth);
        else if (object.pointerSide == PointerSide::Left)
            triangle << QPointF(bounds.left()+object.pointerOverlap,bounds.center().y()+offset-half)
                     << QPointF(bounds.left()+object.pointerOverlap,bounds.center().y()+offset+half)
                     << QPointF(bounds.left()-object.pointerDepth,bounds.center().y()+offset);
        else if (object.pointerSide == PointerSide::Right)
            triangle << QPointF(bounds.right()-object.pointerOverlap,bounds.center().y()+offset-half)
                     << QPointF(bounds.right()-object.pointerOverlap,bounds.center().y()+offset+half)
                     << QPointF(bounds.right()+object.pointerDepth,bounds.center().y()+offset);
        return triangle.containsPoint(local,Qt::OddEvenFill);
    }
    const double cx = object.position.x() + object.size.width() * .5;
    const double cy = object.position.y() + object.size.height() * .5;
    const double lx = (point.x() - cx) / (object.size.width() * .5);
    const double ly = (point.y() - cy) / (object.size.height() * .5);
    const double n = object.powerFactor > 0 ? object.powerFactor : m_globalPower;
    return std::pow(std::abs(lx), n) + std::pow(std::abs(ly), n) <= 1.0;
}

void QtGlassFlowScene::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        for (int i = m_objects.size() - 1; i >= 0; --i) {
            if (hitTest(i, event->position())) {
                m_dragIndex = i;
                m_objects[i].dragOffset = event->position() - m_objects[i].position;
                syncTimerCadence();
                update();
                return;
            }
        }
    }
    QOpenGLWidget::mousePressEvent(event);
}

void QtGlassFlowScene::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragIndex >= 0 && m_dragIndex < m_objects.size()) {
        GlassObject &object = m_objects[m_dragIndex];
        QPointF position = event->position() - object.dragOffset;
        position.setX(qBound<qreal>(0, position.x(), width() - object.size.width()));
        position.setY(qBound<qreal>(0, position.y(), height() - object.size.height()));
        object.position = position;
        m_connectionsDirty = true;
        update();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void QtGlassFlowScene::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_dragIndex >= 0
        && m_dragIndex < m_objects.size()) {
        m_dragIndex = -1;
        syncTimerCadence();
        update();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}
