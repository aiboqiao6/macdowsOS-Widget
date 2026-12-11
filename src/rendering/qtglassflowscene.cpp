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
#include <QChronoTimer>
#include <QScreen>
#include <QWindow>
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
#include <algorithm>
#include <array>
#include <cmath>

namespace {
// DOCKTileLayer lays out the Trash SDF in a centered 128-point frame with 152 points of padding.
constexpr qreal kDockTrashSdfExtent = (128. + 2. * 152.) / 128.;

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
    "uniform vec3 u_bottomFade;\n"
    "uniform bool u_panelBackdrop;\n"
    "uniform float u_panelLeft;\n"
    "uniform sampler2D u_panelSource;\n"
    "uniform vec4 u_backdropTransform;\n"
    "uniform vec2 u_texel;\n"
    "void main() {\n"
    "  vec2 uv = v_texcoord; if (u_flipY) uv.y = 1.0 - uv.y;\n"
    "  vec4 color = texture2D(u_texture, uv);\n"
    "  if (u_bottomFade.y > 0.0) {\n"
    "    float amount = (1.0 - smoothstep(u_bottomFade.x, u_bottomFade.x + u_bottomFade.y, gl_FragCoord.y)) * u_bottomFade.z;\n"
    "    if (amount > 0.0) {\n"
    "      vec2 stepUV = u_texel * (4.0 * amount);\n"
    "      vec4 surround = texture2D(u_texture, uv + vec2(stepUV.x, 0.0)) + texture2D(u_texture, uv - vec2(stepUV.x, 0.0))\n"
    "                    + texture2D(u_texture, uv + vec2(0.0, stepUV.y)) + texture2D(u_texture, uv - vec2(0.0, stepUV.y));\n"
    "      color = mix(color, surround * 0.25, amount * 0.72) * (1.0 - amount);\n"
    "    }\n"
    "  }\n"
    "  if (u_panelBackdrop && v_texcoord.x >= u_panelLeft) {\n"
    "    vec2 backdropUV = v_texcoord * u_backdropTransform.xy + u_backdropTransform.zw;\n"
    "    color += texture2D(u_panelSource, clamp(backdropUV, 0.0, 1.0)) * (1.0 - color.a);\n"
    "  }\n"
    "  gl_FragColor = color;\n"
    "}\n";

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
      m_globalPower(LiquidGlassStyle::kShapePower), m_timer(nullptr), m_refreshInterval(0),
      m_externalInteraction(false),
      m_animationEnabled(false),
      m_dragIndex(-1)
{
    connect(VisualAccessibility::instance(), &VisualAccessibility::changed, this, [this] {
        if (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled || m_spotlightCompositionEnabled
            || m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock) {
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
    fmt.setSwapInterval(1);
    setFormat(fmt);
    // 每次完整重绘透明帧缓冲，避免 Qt 重组后暴露已清空纹理；下层读取使用独立快照缓存。
    setUpdateBehavior(QOpenGLWidget::PartialUpdate);
    connect(this, &QOpenGLWidget::aboutToCompose, this, [this] {
        if (!m_frameComplete || m_composingRevision == m_frameRevision)
            return;
        m_composingRevision = m_frameRevision;
        emit frameComposing();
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
    delete m_foregroundFbo;
    m_foregroundFbo = nullptr;
    m_surfaceSnapshot = {};
    m_frameRevision = 0;
    m_composingRevision = 0;
    m_snapshotRevision = 0;
    if (m_bgTexture) {
        glDeleteTextures(1, &m_bgTexture);
        m_bgTexture = 0;
    }
    if (m_dockTrashSdfTexture) {
        glDeleteTextures(1, &m_dockTrashSdfTexture);
        m_dockTrashSdfTexture = 0;
    }
    delete m_blitShader;
    m_blurPrograms.clear();
    m_failedBlurPrograms.clear();
    m_uploadedKernelProgram = nullptr;
    delete m_blurShader;
    delete m_controlDownsampleShader;
    m_controlDownsampleShader = nullptr;
    delete m_glassShader;
    m_desktopCardShader.reset();
    m_frameComplete = false;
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
    const bool menuBackground = index == 0 && m_appKitMenuCompositionEnabled;
    if (m_objects[index].size != size && (menuBackground
        || (m_liquidGlassSurface != LiquidGlassStyle::Surface::ContextMenu
            && m_liquidGlassSurface != LiquidGlassStyle::Surface::Dock
            && m_liquidGlassSurface != LiquidGlassStyle::Surface::DesktopCard)))
        m_blurCacheDirty = true;
    m_objects[index].position = pos;
    m_objects[index].size = size;
    m_connectionsDirty = true;
    update();
}

void QtGlassFlowScene::setGlassObjectDesktopCardMaterial(int index, const QtGlassFlowScene* source)
{
    if (index < 0 || index >= m_objects.size() || m_objects[index].desktopCardMaterial == source)
        return;
    m_objects[index].desktopCardMaterial = source;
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
    const bool backdropPyramid = (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled)
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    if (!backdropPyramid)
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

void QtGlassFlowScene::setDockTrashGlass(const QRectF& tile, float opacity)
{
    if (tile.isEmpty() || opacity <= 0.f) {
        setGlassObjectVisible(m_dockTrashGlassObject, false);
        return;
    }
    if (m_dockTrashGlassObject < 0)
        m_dockTrashGlassObject = addGlassObject(tile.topLeft(), tile.size());
    else
        setGlassObjectGeometry(m_dockTrashGlassObject, tile.topLeft(), tile.size());
    setGlassObjectOpacity(m_dockTrashGlassObject, opacity);
    setGlassObjectVisible(m_dockTrashGlassObject, true);
}

void QtGlassFlowScene::setDockLabelGlass(bool cartouche, float anchorOffset)
{
    const auto kind = cartouche ? LiquidGlassStyle::DockGlassKind::CartoucheLabel
                               : LiquidGlassStyle::DockGlassKind::RoundLabel;
    setLiquidGlassSurface(LiquidGlassStyle::Surface::Dock);
    if (m_dockGlassKind != kind) {
        m_dockGlassKind = kind;
        m_blurCacheDirty = true;
    }
    m_dockLabelAnchorOffset = anchorOffset;
    update();
}

void QtGlassFlowScene::setControlCenterCompositionEnabled(bool enabled)
{
    if (m_controlCenterCompositionEnabled == enabled) return;
    m_controlCenterCompositionEnabled = enabled;
    m_bgDirty = !m_bgImage.isNull(); m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setNotificationObjectMaterial(int index, float subdued, bool card, bool compact)
{
    auto& object = m_objects[index];
    if (object.notificationSubdued == subdued && object.notificationCard == card
        && object.notificationCompact == compact)
        return;
    object.notificationSubdued = subdued;
    object.notificationCard = card;
    object.notificationCompact = compact;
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

void QtGlassFlowScene::setSpotlightCompositionEnabled(bool enabled)
{
    if (m_spotlightCompositionEnabled == enabled)
        return;
    m_spotlightCompositionEnabled = enabled;
    reloadMaterialFromSettings();
    m_blurCacheDirty = true;
    update();
}


void QtGlassFlowScene::setSpotlightTransitionBlur(float points)
{
    if (qFuzzyCompare(1.f + points, 1.f + m_spotlightTransitionBlur))
        return;
    m_spotlightTransitionBlur = points;
    m_blurCacheDirty = true;
    update();
}

void QtGlassFlowScene::setSpotlightShapeSmoothness(float points)
{
    if (m_spotlightShapeSmoothness == points)
        return;
    m_spotlightShapeSmoothness = points;
    update();
}

void QtGlassFlowScene::setDarkModeEnabled(bool enabled)
{
    if (m_darkModeEnabled == enabled)
        return;
    m_darkModeEnabled = enabled;
    updateSurfaceOptics();
    // 只更新材质参数，背景纹理与模糊结果继续复用。
    update();
    emit darkModeChanged();
}

void QtGlassFlowScene::setRefreshInterval(int intervalMs)
{
    m_refreshInterval = qBound(0, intervalMs, 1000);
    syncTimerCadence();
}

std::chrono::nanoseconds QtGlassFlowScene::displayFrameInterval(const QScreen* screen)
{
    const qreal rate = screen ? screen->refreshRate() : 60.;
    return std::chrono::nanoseconds(qRound64(1.e9 / (qIsFinite(rate) && rate > 1 ? rate : 60.)));
}

int QtGlassFlowScene::refreshInterval() const
{
    return m_refreshInterval > 0 ? m_refreshInterval
        : qMax(1, int(std::chrono::duration_cast<std::chrono::milliseconds>(displayFrameInterval(screen())).count()));
}

void QtGlassFlowScene::trackDisplayCadence()
{
    auto* handle = window()->windowHandle();
    const auto bindScreen = [this](QScreen* display) {
        disconnect(m_screenRefreshChanged);
        if (display) {
            m_screenRefreshChanged = connect(display, &QScreen::refreshRateChanged, this, [this] {
                syncTimerCadence();
                emit displayCadenceChanged();
            });
        }
        syncTimerCadence();
        emit displayCadenceChanged();
    };
    if (m_cadenceWindow != handle) {
        disconnect(m_windowScreenChanged);
        m_cadenceWindow = handle;
        if (handle)
            m_windowScreenChanged = connect(handle, &QWindow::screenChanged, this, bindScreen);
    }
    bindScreen(handle ? handle->screen() : screen());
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

    const auto interval = !interacting && m_refreshInterval > 0
        ? std::chrono::nanoseconds(std::chrono::milliseconds(m_refreshInterval))
        : displayFrameInterval(screen());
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

namespace {
QString materialProfile(LiquidGlassStyle::Style style)
{
    return style == LiquidGlassStyle::Style::LiquidGlass
        ? QStringLiteral("material/liquidGlass/") : QStringLiteral("material/frostedGlass/");
}

void writeMaterialProfile(AppSettings& settings, const QString& key,
                          const QtGlassFlowScene::MaterialParameters& parameters)
{
    settings.setValue(key + QStringLiteral("opacity"), parameters.opacity);
    settings.setValue(key + QStringLiteral("refraction"), parameters.refraction);
    settings.setValue(key + QStringLiteral("blurRadius"), parameters.blurRadius);
    settings.setValue(key + QStringLiteral("blurIterations"), parameters.blurIterations);
    settings.setValue(key + QStringLiteral("noise"), parameters.noise);
    const auto writeOptional = [&](const QString& name, const std::optional<float>& value) {
        settings.setValue(key + name, value ? QVariant(*value) : QVariant{});
    };
    writeOptional(QStringLiteral("saturation"), parameters.saturation);
    writeOptional(QStringLiteral("frost"), parameters.frost);
    writeOptional(QStringLiteral("edge"), parameters.edge);
}
}

QtGlassFlowScene::MaterialConfiguration QtGlassFlowScene::savedMaterialConfiguration(
    bool darkMode, std::optional<LiquidGlassStyle::Style> requestedStyle)
{
    AppSettings settings;
    const auto active = LiquidGlassStyle::styleFromIndex(
        settings.value(QStringLiteral("material/style"),
                       LiquidGlassStyle::styleIndex(LiquidGlassStyle::kDefaultStyle)).toInt());
    const auto style = requestedStyle.value_or(active);
    const QString profile = materialProfile(style);
    const bool hasProfile = settings.contains(profile + QStringLiteral("opacity"));
    const QString key = hasProfile ? profile : QStringLiteral("material/");
    MaterialParameters material = styleParameters(style, darkMode);
    if (hasProfile || style == active) {
        material.opacity = settings.value(key + QStringLiteral("opacity"), material.opacity).toFloat();
        material.refraction = settings.value(key + QStringLiteral("refraction"), material.refraction).toFloat();
        material.blurRadius = settings.value(key + QStringLiteral("blurRadius"), material.blurRadius).toFloat();
        material.blurIterations = settings.value(key + QStringLiteral("blurIterations"), material.blurIterations).toInt();
        material.noise = settings.value(key + QStringLiteral("noise"), material.noise).toFloat();
        const auto optional = [&](const QString& name) -> std::optional<float> {
            bool ok = false;
            const QVariant saved = settings.value(key + name);
            const float value = saved.toFloat(&ok);
            return ok && !saved.isNull() ? std::optional<float>(value) : std::nullopt;
        };
        material.saturation = optional(QStringLiteral("saturation"));
        material.frost = optional(QStringLiteral("frost"));
        material.edge = optional(QStringLiteral("edge"));
    }
    const float transparency = settings.value(QString::fromLatin1(LiquidGlassStyle::kTransparencySetting),
        LiquidGlassStyle::kDefaultTransparency).toFloat();
    return {style, std::isfinite(transparency) ? qBound(0.0f, transparency, 1.0f)
        : LiquidGlassStyle::kDefaultTransparency, normalizedMaterialParameters(material)};
}

bool QtGlassFlowScene::saveMaterialConfiguration(bool darkMode, const MaterialConfiguration& configuration)
{
    AppSettings settings;
    const auto old = savedMaterialConfiguration(darkMode);
    if (old.style != configuration.style && !settings.contains(materialProfile(old.style) + QStringLiteral("opacity")))
        writeMaterialProfile(settings, materialProfile(old.style), old.parameters);
    const auto parameters = normalizedMaterialParameters(configuration.parameters);
    writeMaterialProfile(settings, materialProfile(configuration.style), parameters);
    // Keep the active settings readable by existing installations.
    writeMaterialProfile(settings, QStringLiteral("material/"), parameters);
    settings.setValue(QStringLiteral("material/style"), LiquidGlassStyle::styleIndex(configuration.style));
    settings.setValue(QString::fromLatin1(LiquidGlassStyle::kTransparencySetting), configuration.transparency);
    return settings.sync();
}

void QtGlassFlowScene::applyMaterialConfiguration(const MaterialConfiguration& configuration)
{
    setMaterialStyle(configuration.style);
    setLiquidGlassTransparency(m_spotlightCompositionEnabled ? LiquidGlassStyle::kDefaultTransparency : configuration.transparency);
    setMaterialParameters(configuration.parameters);
}

void QtGlassFlowScene::reloadMaterialFromSettings()
{
    applyMaterialConfiguration(savedMaterialConfiguration(m_darkModeEnabled));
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
    return {m_glassOpacity, m_fPower, m_blurRadius, m_blurIterations, m_noiseAmount,
            m_materialSaturation, m_materialFrost, m_materialEdge};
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
    if (m_materialStyle == style)
        return;
    m_bgDirty = !m_bgImage.isNull();
    m_materialStyle = style;
    updateSurfaceOptics();
    // 表面模型变了，旧的模糊核与合成帧都不能再用。
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
    emit materialStyleChanged();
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
    updateSurfaceOptics();
    m_blurKernelSigma = -1.0f;
    m_blurKernelSamples.clear();
    m_blurCacheDirty = true;
    update();
}


void QtGlassFlowScene::updateSurfaceOptics()
{
    const auto optics = LiquidGlassStyle::optics(m_materialStyle, m_darkModeEnabled, m_lightSurface);
    const bool frosted = m_materialStyle == LiquidGlassStyle::Style::Ios18Blur;
    m_frost = frosted ? m_materialFrost.value_or(optics.frost) : optics.frost;
    m_saturation = m_materialSaturation.value_or(optics.saturation);
    m_hairline = frosted ? qMin(1.f, m_materialEdge.value_or(optics.hairline)) : optics.hairline;
    m_highlightStrength = frosted ? 1.f : m_materialEdge.value_or(1.f);
    m_milk = optics.milk;
}

QtGlassFlowScene::MaterialParameters QtGlassFlowScene::normalizedMaterialParameters(const MaterialParameters& parameters)
{
    const MaterialParameters defaults;
    const auto bounded = [](float value, float minimum, float maximum, float fallback) {
        return std::isfinite(value) ? qBound(minimum, value, maximum) : fallback;
    };
    const auto optional = [](std::optional<float> value, float maximum) -> std::optional<float> {
        if (!value || !std::isfinite(*value))
            return std::nullopt;
        return qBound(0.f, *value, maximum);
    };
    return {bounded(parameters.opacity, 0.05f, 1.0f, defaults.opacity),
            bounded(parameters.refraction, 0.0f, 3.0f, defaults.refraction),
            bounded(parameters.blurRadius, 0.0f, 32.0f, defaults.blurRadius),
            qBound(1, parameters.blurIterations, 8),
            bounded(parameters.noise, 0.0f, 0.1f, defaults.noise),
            optional(parameters.saturation, 2.f), optional(parameters.frost, 1.f),
            optional(parameters.edge, 2.f)};
}

void QtGlassFlowScene::setMaterialParameters(const MaterialParameters& parameters)
{
    const auto normalized = normalizedMaterialParameters(parameters);
    setGlassOpacity(normalized.opacity);
    setRefractionPower(normalized.refraction);
    setBlurRadius(normalized.blurRadius);
    setBlurIterations(normalized.blurIterations);
    setNoiseAmount(normalized.noise);
    m_materialSaturation = normalized.saturation;
    m_materialFrost = normalized.frost;
    m_materialEdge = normalized.edge;
    updateSurfaceOptics();
    update();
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
        m_timer = new QChronoTimer(this);
        m_timer->setTimerType(Qt::PreciseTimer);
        connect(m_timer, &QChronoTimer::timeout, this, [this]() {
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
    if (m_materialStyle == LiquidGlassStyle::Style::Ios18Blur)
        return m_renderScale;
    if (m_spotlightCompositionEnabled)
        return LiquidGlassStyle::kSpotlightBackdropScale;
    if (m_notificationCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu)
        return LiquidGlassStyle::kNotificationBackdropScale;
    const bool dockGlass = m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock
                        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    if (dockGlass)
        return LiquidGlassStyle::kDockBackdropScale;
    if (m_controlCenterCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass)
        return LiquidGlassStyle::kControlCenterBackdropScale;
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu && m_appKitMenuCompositionEnabled)
        return LiquidGlassStyle::kMenuBackdropScale;
    return m_renderScale;
}

float QtGlassFlowScene::requiredBackdropScale() const
{
    float scale = backdropRenderScale();
    for (const auto& object : m_objects) {
        if (object.visible && object.opacity > 0 && object.desktopCardMaterial)
            scale = qMax(scale, object.desktopCardMaterial->backdropRenderScale());
    }
    return scale;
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

LiquidGlassStyle::DockGlassOptics QtGlassFlowScene::dockGlassOptics() const
{
    const auto &access = VisualAccessibility::instance()->state();
    return LiquidGlassStyle::dockGlassOptics(m_fPower, m_blurRadius, m_liquidGlassTransparency,
        m_darkModeEnabled, access.increasedContrast, m_dockGlassKind);
}

int QtGlassFlowScene::backdropSamplingMargin() const
{
    if (m_materialStyle == LiquidGlassStyle::Style::Ios18Blur)
        return 0;
    const bool control = m_controlCenterCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu;
    const bool notification = m_notificationCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu;
    const bool gallery = m_liquidGlassSurface == LiquidGlassStyle::Surface::Gallery;
    if (m_appKitMenuCompositionEnabled && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && !m_objects.isEmpty()) {
        const QSizeF size = m_objects.first().size;
        const auto optics = LiquidGlassStyle::menuGlassOptics(float(qMin(size.width(), size.height())), m_darkModeEnabled);
        const float refraction = m_fPower / LiquidGlassStyle::kRefractionPower;
        return qCeil(qMax(optics.bleedRadius, optics.outerAmount * refraction)
            + LiquidGlassStyle::kMenuGlassFillBlurRadius * nativeBlurAdjustment());
    }
    if (m_spotlightCompositionEnabled) {
        const qreal texelsPerPoint = devicePixelRatioF() * backdropRenderScale();
        const float refraction = m_fPower / LiquidGlassStyle::kRefractionPower;
        return qCeil(60. * refraction + LiquidGlassStyle::controlCenterBlurSupport(
            LiquidGlassStyle::glassBlurRadiusTexels(
                qMax(LiquidGlassStyle::kSpotlightFillBlurRadius, LiquidGlassStyle::kSpotlightBlurRadius + m_spotlightTransitionBlur),
                texelsPerPoint * nativeBlurAdjustment())) / texelsPerPoint);
    }
    if ((m_liquidGlassSurface != LiquidGlassStyle::Surface::Dock && !control && !notification && !gallery)
        || m_materialStyle != LiquidGlassStyle::Style::LiquidGlass) return 0;
    const float scale = backdropRenderScale();
    if (m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock) {
        const float texelsPerPoint = float(devicePixelRatioF()) * scale;
        const auto optics = dockGlassOptics();
        const float inputRadius = qMax(optics.blurRadius, optics.blurFillRadius);
        const float radius = LiquidGlassStyle::glassBlurRadiusTexels(inputRadius, texelsPerPoint * nativeBlurAdjustment(true));
        const float blur = LiquidGlassStyle::controlCenterBlurSupport(radius);
        const float displacement = qMax(qAbs(optics.innerAmount), qAbs(optics.outerAmount));
        return qCeil((blur + 1.f) / texelsPerPoint + displacement);
    }
    if (gallery) {
        const int kernel = blurKernelRadius(blurSigma(galleryBlurRadius(), scale));
        return qCeil((kernel * m_blurIterations + 1) / (devicePixelRatioF() * scale));
    }
    if (notification) {
        // Reserve the resolved range even before the notice rows are laid out.
        const float texelsPerPoint = float(devicePixelRatioF()) * scale;
        const auto optics = LiquidGlassStyle::notificationGlassOptics(m_fPower, m_darkModeEnabled,
            1.f);
        const qreal blur = LiquidGlassStyle::controlCenterBlurSupport(
            LiquidGlassStyle::glassBlurRadiusTexels(optics.blurRadius, texelsPerPoint * nativeBlurAdjustment())) / texelsPerPoint;
        return qCeil(blur + (optics.refractionHeight > 0 ? qAbs(optics.refractionAmount) : 0));
    }
    float refractionExtent = 0;
    for (const GlassObject &object : m_objects) {
        if (!object.visible || object.size.isEmpty()) continue;
        const float depth = float(qMin(object.size.width(), object.size.height()));
        const auto optics = LiquidGlassStyle::controlCenterOptics(depth, depth, m_fPower);
        refractionExtent = qMax(refractionExtent, qMax(qAbs(optics.innerAmount), qAbs(optics.outerAmount)));
    }
    const float dpr = float(devicePixelRatioF());
    const float radius = m_blurIterations > 0 ? LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, dpr) : 0.f;
    const float blurSupport = LiquidGlassStyle::controlCenterBlurSupport(radius * nativeBlurAdjustment(true));
    return qCeil(refractionExtent + (blurSupport + 1.f) / (dpr * scale));
}

QVector4D QtGlassFlowScene::backdropTransform() const
{
    if (m_backgroundSourceRect.isEmpty())
        return QVector4D(1, 1, 0, 0);
    const float sourceWidth = float(m_backgroundSourceRect.width());
    const float sourceHeight = float(m_backgroundSourceRect.height());
    // The source rectangle uses top-left coordinates and the texture starts at the bottom left.
    return QVector4D(width() / sourceWidth, height() / sourceHeight,
        -m_backgroundSourceRect.x() / sourceWidth,
        (m_backgroundSourceRect.y() + m_backgroundSourceRect.height() - height()) / sourceHeight);
}

QSize QtGlassFlowScene::backdropPixelSize(const QSize &nativeSize) const
{
    const float scale = backdropRenderScale();
    if (!m_backgroundSourceRect.isEmpty()
        && (m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock || m_controlCenterCompositionEnabled
            || m_notificationCompositionEnabled || m_spotlightCompositionEnabled || m_appKitMenuCompositionEnabled)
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
    m_frameComplete = false;
    const qreal dpr = devicePixelRatioF();
    const int nativePixelWidth = qMax(1, qRound(width() * dpr));
    const int nativePixelHeight = qMax(1, qRound(height() * dpr));
    m_blurCacheDirty = true;
    glViewport(0, 0, nativePixelWidth, nativePixelHeight);
}

void QtGlassFlowScene::showEvent(QShowEvent *event)
{
    m_frameComplete = false;
    QOpenGLWidget::showEvent(event);
    trackDisplayCadence();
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
    const GLenum storage = nativeControl ? GL_RGBA16F : GL_RGBA8;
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
    m_controlMipsReady = false;
    delete m_sceneFbo; m_sceneFbo = nullptr;
    delete m_blurPingFbo; m_blurPingFbo = nullptr;
    m_cardBackdrop.reset();
    m_cardBackdropPing.reset();
}

void QtGlassFlowScene::loadBackgroundTexture()
{
    QImage image = m_bgImage;
    if (image.isNull())
        return;
    // 上传原始共享像素，在背景绘制阶段处理方向；常用 BGRA 格式无需每帧转换或翻转。
    // Native refraction paths reconstruct the inner sample from premultiplied RGB.
    if ((m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock || m_controlCenterCompositionEnabled
            || m_notificationCompositionEnabled || m_spotlightCompositionEnabled)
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

void QtGlassFlowScene::renderBackgroundToFbo(QOpenGLFramebufferObject* target)
{
    if (!target || !m_bgTexture)
        return;
    target->bind();
    glViewport(0, 0, target->width(), target->height());
    glDisable(GL_BLEND);
    m_blitShader->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_bgTexture);
    m_blitShader->setUniformValue("u_texture", 0);
    m_blitShader->setUniformValue("u_flipY", !m_bgImageAlreadyFlipped);
    drawFullscreenQuad(m_blitShader);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_blitShader->release();
    target->release();
}

float QtGlassFlowScene::nativeBlurAdjustment(bool radiusAlreadyApplied) const
{
    // Independent Gaussian passes accumulate variance. Preserve the native
    // recipe at the liquid preset and scale the mip sampling radius from it.
    const float passes = m_blurIterations / float(LiquidGlassStyle::kBlurIterations);
    const float radius = radiusAlreadyApplied ? 1.f : m_blurRadius / LiquidGlassStyle::kBlurRadius;
    return std::sqrt(qMax(0.f, passes * radius));
}

bool QtGlassFlowScene::runGlassBlurPyramid(float radiusTexels)
{
    m_controlMipsReady = false;
    if (!m_sceneFbo)
        return false;
    GLint textureUnits = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &textureUnits);
    if (textureUnits < LiquidGlassStyle::kControlCenterMaxBlurLevels + 2) {
        return false;
    }
    if (!m_controlDownsampleShader) {
        m_controlDownsampleShader = new QOpenGLShaderProgram(this);
        if (!compileProgram(m_controlDownsampleShader, QStringLiteral(":/qtglassflow/shaders/blur_vertex.glsl"),
                            QStringLiteral(":/qtglassflow/shaders/control_downsample_fragment.glsl"))) {
            return false;
        }
    }
    if (!m_controlDownsampleShader->isLinked()) {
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

int QtGlassFlowScene::blurSampleStride(float scale)
{
    return scale < .7f ? 4 : scale < .9f ? 3 : scale < 1.2f ? 2 : 1;
}

float QtGlassFlowScene::desktopCardBlurSigma(float scale, float dpr) const
{
    const bool liquid = m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const float frost = (1.f - m_liquidGlassTransparency) * LiquidGlassStyle::kFrostBlurRadius;
    return blurSigma(m_blurRadius + (liquid ? frost : 0.f), scale * (liquid ? 1.f : dpr));
}

void QtGlassFlowScene::runBlurPass(float backdropScale)
{
    if (!m_sceneFbo || !m_blurPingFbo)
        return;
    // 高画质逐像素覆盖高斯核，并利用线性过滤合并相邻采样；低画质降低密度与 FBO 分辨率。
    float scattering = 1.0f;
    const bool liquid = m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const auto surface = liquid ? m_liquidGlassSurface : LiquidGlassStyle::Surface::Standard;
    if (liquid && surface == LiquidGlassStyle::Surface::Standard && m_fPower != 0.0f) {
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
    if (liquid && m_controlCenterCompositionEnabled && surface == LiquidGlassStyle::Surface::ContextMenu)
        radiusAtTransparency = LiquidGlassStyle::kControlCenterBlurRadius * m_blurRadius / LiquidGlassStyle::kBlurRadius;
    if (surface == LiquidGlassStyle::Surface::Gallery)
        radiusAtTransparency = galleryBlurRadius();
    const float dpr = float(devicePixelRatioF());
    const float sigma = m_liquidGlassSurface == LiquidGlassStyle::Surface::DesktopCard
        ? desktopCardBlurSigma(backdropScale, dpr)
        : blurSigma(radiusAtTransparency, backdropScale * (liquid ? 1.f : dpr));
    const int baseStride = surface == LiquidGlassStyle::Surface::Dock
        || (liquid && m_controlCenterCompositionEnabled) ? 1 : blurSampleStride(m_renderScale);
    blurBackdrop(m_sceneFbo, m_blurPingFbo, sigma, baseStride, m_blurIterations);
}

void QtGlassFlowScene::blurBackdrop(QOpenGLFramebufferObject* target, QOpenGLFramebufferObject* ping,
                                    float sigma, int baseStride, int iterations)
{
    const int radius = blurKernelRadius(sigma);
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
    program->setUniformValue("u_resolution", QVector2D(float(target->width()), float(target->height())));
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
    glViewport(0, 0, target->width(), target->height());
    GLuint source = target->texture();
    for (int i = 0; i < iterations; ++i) {
        ping->bind();
        glBindTexture(GL_TEXTURE_2D, source);
        program->setUniformValue("u_direction", QVector2D(1, 0));
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 水平通道已读完原背景，垂直通道写回场景纹理，两个同格式 FBO 即可完成全部迭代。
        target->bind();
        glBindTexture(GL_TEXTURE_2D, ping->texture());
        program->setUniformValue("u_direction", QVector2D(0, 1));
        glDrawArrays(GL_TRIANGLES, 0, 6);
        source = target->texture();
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    releaseFullscreenQuad(program);
    program->release();
}

void QtGlassFlowScene::prepareDesktopCardBackdrop(const QSize& nativeSize, bool backdropChanged)
{
    const auto card = std::find_if(m_objects.cbegin(), m_objects.cend(), [](const GlassObject& object) {
        return object.visible && object.opacity > 0 && object.desktopCardMaterial;
    });
    if (card == m_objects.cend()) {
        m_cardBackdrop.reset();
        m_cardBackdropPing.reset();
        return;
    }
    if (!m_bgTexture)
        return;
    if (!m_desktopCardShader) {
        m_desktopCardShader = std::make_unique<QOpenGLShaderProgram>();
        compileProgram(m_desktopCardShader.get(), QStringLiteral(":/qtglassflow/shaders/scene_vertex.glsl"),
                       QStringLiteral(":/qtglassflow/shaders/scene_fragment.glsl"));
    }
    const auto& material = *card->desktopCardMaterial;
    const float scale = material.backdropRenderScale();
    const qreal dpr = devicePixelRatioF();
    const QSizeF physicalSize = m_backgroundSourceRect.isEmpty()
        ? QSizeF(nativeSize) : QSizeF(m_backgroundSourceRect.size()) * dpr;
    const QSize size = (QSizeF(physicalSize.toSize()) * scale).toSize().expandedTo(QSize(1, 1));
    const float sigma = material.desktopCardBlurSigma(scale, float(dpr));
    if (!m_cardBackdrop || m_cardBackdrop->size() != size) {
        m_cardBackdrop = std::make_unique<QOpenGLFramebufferObject>(size);
        m_cardBackdropPing = std::make_unique<QOpenGLFramebufferObject>(size);
        if (!m_cardBackdrop->isValid() || !m_cardBackdropPing->isValid()) {
            m_cardBackdrop.reset();
            m_cardBackdropPing.reset();
            return;
        }
        for (auto* target : {m_cardBackdrop.get(), m_cardBackdropPing.get()}) {
            glBindTexture(GL_TEXTURE_2D, target->texture());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        backdropChanged = true;
    }
    if (backdropChanged || m_cardBackdropSigma != sigma
        || m_cardBackdropIterations != material.m_blurIterations) {
        m_cardBackdropSigma = sigma;
        m_cardBackdropIterations = material.m_blurIterations;
        renderBackgroundToFbo(m_cardBackdrop.get());
        blurBackdrop(m_cardBackdrop.get(), m_cardBackdropPing.get(), sigma,
                     blurSampleStride(material.m_renderScale), m_cardBackdropIterations);
    }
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

bool QtGlassFlowScene::loadDockTrashSdf()
{
    if (m_dockTrashSdfTexture)
        return true;
    static const QImage field = QImage(QStringLiteral(":/dock/trash-sdf.png"))
        .convertToFormat(QImage::Format_RGBA64);
    if (field.isNull())
        return false;

    glGenTextures(1, &m_dockTrashSdfTexture);
    if (!m_dockTrashSdfTexture)
        return false;
    GLint binding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
    glBindTexture(GL_TEXTURE_2D, m_dockTrashSdfTexture);
    const PixelTransferScope transfer(this, true, int(field.bytesPerLine() / sizeof(QRgba64)));
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16, field.width(), field.height(), 0,
                 GL_RGBA, GL_UNSIGNED_SHORT, field.constBits());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, GLuint(binding));
    reportGlErrors("dock-trash-sdf");
    return true;
}

void QtGlassFlowScene::renderGlassObject(int index)
{
    if (index < 0 || index >= m_objects.size() || !m_objects[index].visible || m_objects[index].opacity <= 0.f)
        return;
    const bool fusedSpotlight = m_spotlightCompositionEnabled && m_spotlightShapeSmoothness > 0.f;
    if (fusedSpotlight && index != 0)
        return;
    const GlassObject &object = m_objects[index];
    const auto* desktopCard = object.desktopCardMaterial.data();
    auto* shader = desktopCard ? m_desktopCardShader.get() : m_glassShader;
    if (!shader || (desktopCard && (!m_cardBackdrop || !shader->isLinked())))
        return;
    const auto& material = desktopCard ? *desktopCard : *this;
    const auto surface = desktopCard ? LiquidGlassStyle::Surface::DesktopCard : m_liquidGlassSurface;
    const bool nativeDock = surface == LiquidGlassStyle::Surface::Dock
        && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool trashSdf = index == m_dockTrashGlassObject;
    if (trashSdf && (!nativeDock || !loadDockTrashSdf()))
        return;

    // 将片元绘制限制在当前对象及相连对象的并集，额外扩展一像素以保留边缘覆盖率。
    QRectF drawBounds(object.position, object.size);
    // The last row of the Trash silhouette extends just below the icon square.
    if (trashSdf)
        drawBounds.setBottom(drawBounds.bottom() + .01 * object.size.height());
    if (m_dockGlassKind == LiquidGlassStyle::DockGlassKind::CartoucheLabel)
        drawBounds.setBottom(drawBounds.bottom() + LiquidGlassStyle::kDockLabelCartoucheReserve);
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
    if (fusedSpotlight)
        drawBounds = rect(); // The smooth union can extend outside the input shapes.
    const qreal deviceScale = devicePixelRatioF();
    const int nativeWidth = qMax(1, qRound(width() * deviceScale));
    const int nativeHeight = qMax(1, qRound(height() * deviceScale));
    qreal padding = surface == LiquidGlassStyle::Surface::DesktopCard
        && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass ? 3.0 : 1.5;
    if (surface == LiquidGlassStyle::Surface::ContextMenu
        && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass) {
        if (m_appKitMenuCompositionEnabled && !object.fill)
            padding = LiquidGlassStyle::kMenuShadowGutter;
        else if (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled || m_spotlightCompositionEnabled)
            padding = qMax(padding, 2.0 + .5 / deviceScale);
    }
    if (surface == LiquidGlassStyle::Surface::Dock
        && m_dockGlassKind != LiquidGlassStyle::DockGlassKind::Shelf
        && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass)
        padding = LiquidGlassStyle::kDockLabelShadowMargin;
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
    shader->bind();
    shader->setUniformValue("u_blurredTex", 0);
    shader->setUniformValue("u_originalBackdrop", trashSdf ? 0 : 1);
    shader->setUniformValue("u_originalBackdropFlipY", !trashSdf && !m_bgImageAlreadyFlipped);
    const bool contextBackdrop = surface == LiquidGlassStyle::Surface::ContextMenu
        && (m_controlCenterCompositionEnabled || m_notificationCompositionEnabled
            || m_spotlightCompositionEnabled || m_appKitMenuCompositionEnabled)
        && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool usePyramid = nativeDock || contextBackdrop;
    shader->setUniformValue("u_backdropTransform", backdropTransform());
    shader->setUniformValue("u_objCenter", QVector2D(centerNdc.x(), centerNdc.y()));
    shader->setUniformValue("u_objHalfSize", QVector2D(halfNdc.width(), halfNdc.height()));
    const float dpr = float(devicePixelRatioF());
    shader->setUniformValue("u_objHalfSizePx", QVector2D(float(object.size.width()) * dpr * .5f,
                                                                   float(object.size.height()) * dpr * .5f));
    shader->setUniformValue("u_cornerRadiusPx", float(object.cornerRadius * dpr));
    const bool separateGalleryBottom = surface == LiquidGlassStyle::Surface::Gallery
        && m_galleryBottomRadius >= 0.0;
    shader->setUniformValue("u_bottomCornerRadiusPx",
        float(separateGalleryBottom ? m_galleryBottomRadius : object.cornerRadius) * dpr);
    shader->setUniformValue("u_squareCorners", object.squareCorners || separateGalleryBottom);
    if (surface == LiquidGlassStyle::Surface::ContextMenu) {
        const bool menuComposition = m_appKitMenuCompositionEnabled
            && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        shader->setUniformValue("u_appKitMenuComposition", menuComposition);
        if (contextBackdrop) {
            if (m_sceneFbo)
                shader->setUniformValue("u_glassBackdropTexel", QVector2D(
                    1.f / m_sceneFbo->width(), 1.f / m_sceneFbo->height()));
        }
        const auto &access = VisualAccessibility::instance()->state();
        QVector3D panelKeyFill;
        float panelRingShadow = 0.f;
        const bool notificationComposition = m_notificationCompositionEnabled
            && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        shader->setUniformValue("u_notificationComposition", notificationComposition);
        if (notificationComposition) {
            const QColor tint = ShellAppearance::color("notificationPanel.glassTint", material.m_darkModeEnabled);
            const float saturation = ShellAppearance::number("notificationPanel.glassSaturation");
            shader->setUniformValue("u_notificationTint", tint);
            shader->setUniformValue("u_notificationSaturation", saturation);
            const float subdued = float(ShellAppearance::number("notificationPanel.subduedStrength"));
            shader->setUniformValue("u_notificationSubdued", subdued * object.notificationSubdued);
            const auto optics = LiquidGlassStyle::notificationGlassOptics(material.m_fPower, material.m_darkModeEnabled,
                object.notificationSubdued,
                object.notificationCompact ? float(qMin(object.size.width(), object.size.height())) : 0.f);
            const float texelsPerPoint = dpr * backdropRenderScale() * material.nativeBlurAdjustment();
            shader->setUniformValue("u_notificationCard", object.notificationCard);
            // The notification medium recipe uses a masked 5 pt ring with
            // 4 pt stroke width and 8 pt vertical displacement.
            if (object.notificationCard && !object.notificationCompact)
                panelRingShadow = .06f;
            shader->setUniformValue("u_notificationFace", QVector4D(optics.black, optics.white,
                optics.tintOpacity, optics.fillBlurAmount));
            shader->setUniformValue("u_notificationBlurFillRadius",
                LiquidGlassStyle::glassBlurRadiusTexels(optics.fillBlurRadius, texelsPerPoint));
            shader->setUniformValue("u_controlRefraction", QVector4D(optics.refractionHeight * dpr,
                0, optics.refractionAmount * dpr, 0));
            shader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, optics.refractionOpacity, 0));
            shader->setUniformValue("u_glassBlurRadius",
                LiquidGlassStyle::glassBlurRadiusTexels(object.notificationCard ? optics.blurRadius : 4.f, texelsPerPoint));
            shader->setUniformValue("u_glassBlurAlpha", QVector4D(1, 0, 0, 0));
            shader->setUniformValue("u_glassBlurDistances", QVector4D());
            const float specularSpread = material.m_darkModeEnabled ? 1.308996939f : 1.850049007f;
            shader->setUniformValue("u_controlSpecular",
                QVector4D(.5f * dpr, -.5f * dpr, std::cos(specularSpread), .4f));
            shader->setUniformValue("u_controlSpecularBias", -.25f);
        }
        shader->setUniformValue("u_spotlightComposition", m_spotlightCompositionEnabled);
        uploadSpotlightShapeSet(dpr);
        if (m_spotlightCompositionEnabled) {
            const auto face = LiquidGlassStyle::spotlightFace(material.m_darkModeEnabled);
            const float texelsPerPoint = dpr * backdropRenderScale() * material.nativeBlurAdjustment();
            shader->setUniformValue("u_spotlightFace", QVector4D(face.black, face.white, face.saturation, face.maximumLuma));
            shader->setUniformValue("u_notificationBlurFillRadius",
                LiquidGlassStyle::glassBlurRadiusTexels(LiquidGlassStyle::kSpotlightFillBlurRadius, texelsPerPoint));
            const float refraction = material.m_fPower / LiquidGlassStyle::kRefractionPower;
            shader->setUniformValue("u_controlRefraction", QVector4D(20.f * dpr, 0, -60.f * dpr * refraction, 0));
            shader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, 0, 0));
            shader->setUniformValue("u_glassBlurRadius", LiquidGlassStyle::glassBlurRadiusTexels(
                LiquidGlassStyle::kSpotlightBlurRadius + m_spotlightTransitionBlur, texelsPerPoint));
            shader->setUniformValue("u_glassBlurAlpha", QVector4D(.8f, 0, -.2f, 0));
            shader->setUniformValue("u_glassBlurDistances", QVector4D());
            shader->setUniformValue("u_controlSpecular", QVector4D(.5f * dpr, -.5f * dpr, -.5f, .5f));
            shader->setUniformValue("u_controlSpecularBias", -.1875f);
        }
        const bool controlComposition = m_controlCenterCompositionEnabled && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
        shader->setUniformValue("u_controlCenterComposition", controlComposition);
        if (controlComposition) {
            const float depth = float(qMin(object.size.width(), object.size.height()));
            float outerDepth = depth, largestArea = 0;
            for (const auto &candidate : m_objects) {
                const float area = float(candidate.size.width() * candidate.size.height());
                if (candidate.visible && area > largestArea) {
                    largestArea = area;
                    outerDepth = float(qMin(candidate.size.width(), candidate.size.height()));
                }
            }
            const auto optics = LiquidGlassStyle::controlCenterAccessibleOptics(depth, outerDepth,
                material.m_fPower, material.m_darkModeEnabled, access.increasedContrast);
            const auto highlight = LiquidGlassStyle::controlCenterKeyFill(depth, access.increasedContrast);
            panelKeyFill = QVector3D(std::cos(highlight.spread),
                std::cos(highlight.spread * .65f), highlight.alpha);
            shader->setUniformValue("u_controlContrastInk", QVector4D(access.ink.redF(), access.ink.greenF(), access.ink.blueF(), 1));
            shader->setUniformValue("u_controlContrastWidth", access.increasedContrast ? 1.f : 0.f);
            shader->setUniformValue("u_controlRefraction", QVector4D(optics.innerHeight * dpr, optics.outerHeight * dpr,
                optics.innerAmount * dpr, optics.outerAmount * dpr));
            shader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, optics.outerOpacity, 0));
            shader->setUniformValue("u_controlYcc", QVector4D(optics.black, optics.white, optics.saturation, 1));
            const auto specular = LiquidGlassStyle::controlCenterSpecular(dpr);
            shader->setUniformValue("u_controlSpecular", QVector4D(specular.heightPixels,
                specular.effectOffsetPixels, specular.spreadCosine, specular.amount));
            shader->setUniformValue("u_controlSpecularBias", specular.colorBias);
            const float radius = m_blurIterations > 0 ? LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, dpr) : 0.f;
            shader->setUniformValue("u_glassBlurRadius", radius * material.nativeBlurAdjustment(true));
            const auto &alpha = LiquidGlassStyle::kControlCenterBlurOpacities;
            shader->setUniformValue("u_glassBlurAlpha", QVector4D(alpha[0], alpha[0]-alpha[1], alpha[1]-alpha[2], alpha[2]-alpha[3]));
            const auto &distance = LiquidGlassStyle::kControlCenterBlurDistances;
            shader->setUniformValue("u_glassBlurDistances", QVector4D(distance[0]*dpr, distance[1]*dpr, distance[2]*dpr, distance[3]*dpr));
        }
        if (menuComposition && !object.fill) {
            panelRingShadow = .06f;
            const float depth = float(qMin(object.size.width(), object.size.height()));
            const auto optics = LiquidGlassStyle::menuGlassOptics(depth, material.m_darkModeEnabled);
            const float texelsPerPoint = dpr * backdropRenderScale() * material.nativeBlurAdjustment();
            const float refraction = material.m_fPower / LiquidGlassStyle::kRefractionPower;
            shader->setUniformValue("u_controlRefraction", QVector4D(optics.innerHeight * dpr,
                optics.outerHeight * dpr, optics.innerAmount * dpr * refraction, optics.outerAmount * dpr * refraction));
            shader->setUniformValue("u_controlRefractionMix", QVector4D(-dpr, 0, .6f, 0));
            shader->setUniformValue("u_spotlightFace", QVector4D(optics.face.black,
                optics.face.white, optics.face.saturation, optics.face.maximumLuma));
            const float blur = optics.blurOpacity;
            shader->setUniformValue("u_glassBlurAlpha", QVector4D(blur, .5f * blur,
                .5f * blur - .5f, -.5f));
            shader->setUniformValue("u_glassBlurDistances", QVector4D(-optics.blurReach * dpr, -dpr, 0, 0));
            shader->setUniformValue("u_glassBlurRadius",
                LiquidGlassStyle::glassBlurRadiusTexels(LiquidGlassStyle::kMenuGlassBlurRadius, texelsPerPoint));
            shader->setUniformValue("u_notificationBlurFillRadius",
                LiquidGlassStyle::glassBlurRadiusTexels(LiquidGlassStyle::kMenuGlassFillBlurRadius, texelsPerPoint));
            shader->setUniformValue("u_menuBleed", QVector3D(optics.bleedRadius * dpr,
                LiquidGlassStyle::menuBleedRadiusTexels(optics, texelsPerPoint), optics.bleedOpacity));
            shader->setUniformValue("u_menuShadow", QVector2D(optics.shadowOpacity, LiquidGlassStyle::kMenuShadowGutter));
            const float spread = material.m_darkModeEnabled ? 1.308996939f : 1.850049007f;
            shader->setUniformValue("u_controlSpecular",
                QVector4D(.5f * dpr, -.5f * dpr, std::cos(spread), .4f));
            shader->setUniformValue("u_controlSpecularBias", -.25f);
            panelKeyFill = QVector3D(std::cos(optics.highlightSpread),
                std::cos(optics.highlightSpread * .65f), access.increasedContrast ? .75f : 1.f);
        }
        shader->setUniformValue("u_panelKeyFill", panelKeyFill);
        shader->setUniformValue("u_panelRingShadow", panelRingShadow);
        shader->setUniformValue("u_continuousCorners",
            object.continuousCorners && material.m_materialStyle == LiquidGlassStyle::Style::LiquidGlass);
        shader->setUniformValue("u_objectFillEnabled", object.fill.has_value());
        if (object.fill) {
            const auto rgba = [](const QColor& c) {
                return QVector4D(c.redF(), c.greenF(), c.blueF(), c.alphaF());
            };
            shader->setUniformValue("u_objectFillTop", rgba(object.fill->top));
            shader->setUniformValue("u_objectFillBottom", rgba(object.fill->bottom));
            shader->setUniformValue("u_objectFillRim", rgba(object.fill->rim));
            shader->setUniformValue("u_objectFillRimWidth", object.fill->rimWidth * dpr);
            shader->setUniformValue("u_objectFillOpacity", m_glassPresentationOpacity * object.opacity);
            QVector4D clip;
            if (!object.fill->clipRect.isEmpty()) {
                // Menu foreground layers and their host clip are axis aligned.
                const auto offset = object.fill->clipRect.center() - centerWidget;
                clip = QVector4D(offset.x() * dpr, -offset.y() * dpr,
                    object.fill->clipRect.width() * dpr * .5f, object.fill->clipRect.height() * dpr * .5f);
            }
            shader->setUniformValue("u_objectFillClip", clip);
            shader->setUniformValue("u_objectFillClipRadius", object.fill->clipRadius * dpr);
        }
    }
    const float radians = qDegreesToRadians(object.rotation);
    shader->setUniformValue("u_objectRotation", QVector2D(std::cos(radians),std::sin(radians)));
    shader->setUniformValue("u_pointerSide",int(object.pointerSide));
    const float pointerSign = object.pointerSide == PointerSide::Left || object.pointerSide == PointerSide::Right ? -1 : 1;
    shader->setUniformValue("u_pointer",QVector4D(object.pointerOffset*dpr*pointerSign,
        object.pointerWidth*dpr,object.pointerDepth*dpr,object.pointerOverlap*dpr));
    shader->setUniformValue("u_curvature", LiquidGlassStyle::curvature(
        float(qMin(object.size.width(), object.size.height()) * .5), object.cornerRadius));
    shader->setUniformValue("u_powerFactor", power);
    shader->setUniformValue("u_fPower", material.m_fPower);
    if (nativeDock) {
        const auto optics = dockGlassOptics();
        shader->setUniformValue("u_dockTrashSdf", 1);
        shader->setUniformValue("u_dockTrashSdfExtentPx",
            trashSdf ? float(object.size.width() * kDockTrashSdfExtent) * dpr : 0.f);
        const float texelsPerPoint = dpr * backdropRenderScale() * material.nativeBlurAdjustment(true);
        const float fillRadius = LiquidGlassStyle::glassBlurRadiusTexels(optics.blurFillRadius, texelsPerPoint);
        const float blurRadius = LiquidGlassStyle::glassBlurRadiusTexels(optics.blurRadius, texelsPerPoint);
        shader->setUniformValue("u_dockRefraction", QVector4D(
            optics.innerHeight * dpr, optics.outerHeight * dpr,
            optics.innerAmount * dpr, optics.outerAmount * dpr));
        shader->setUniformValue("u_dockOuterOpacity", optics.outerOpacity);
        shader->setUniformValue("u_dockFace", QVector4D(
            optics.face.black, optics.face.white, optics.face.saturation, optics.face.maximumLuma));
        shader->setUniformValue("u_dockFill", QVector2D(optics.face.fillLuma, optics.face.fillOpacity));
        shader->setUniformValue("u_dockBlurFillRadius", fillRadius);
        shader->setUniformValue("u_dockSpecularSpread", optics.specularSpreadCosine);
        shader->setUniformValue("u_dockHighlight", QVector3D(
            std::cos(optics.highlightSpread), std::cos(optics.highlightSpread * .65f),
            trashSdf ? 0.f : optics.highlightOpacity));
        shader->setUniformValue("u_dockShadowOpacity",
            QVector2D(optics.shadowOpacity, optics.ringShadowOpacity));
        if (fillRadius > 0.f && m_sceneFbo)
            shader->setUniformValue("u_dockBackdropTexel",
                QVector2D(1.f / m_sceneFbo->width(), 1.f / m_sceneFbo->height()));
        shader->setUniformValue("u_glassBlurRadius", blurRadius);
        const auto &w = optics.blurOpacities;
        shader->setUniformValue("u_glassBlurAlpha", QVector4D(w[0], w[0]-w[1], w[1]-w[2], w[2]-w[3]));
        const auto &d = optics.blurDistances;
        shader->setUniformValue("u_glassBlurDistances", QVector4D(d[0]*dpr, d[1]*dpr, d[2]*dpr, d[3]*dpr));
        const bool cartouche = m_dockGlassKind == LiquidGlassStyle::DockGlassKind::CartoucheLabel;
        shader->setUniformValue("u_dockCartouche", QVector4D(
            m_dockLabelAnchorOffset * dpr, LiquidGlassStyle::kDockLabelCartoucheInset * dpr,
            LiquidGlassStyle::kDockLabelCartoucheSide * .5f * dpr, LiquidGlassStyle::kDockLabelCartoucheRadius * dpr));
        shader->setUniformValue("u_dockCartoucheSmoothness",
            cartouche ? LiquidGlassStyle::kDockLabelCartoucheSmoothness * dpr : 0.f);
    }
    if (usePyramid) {
        const int levels = m_controlMipsReady ? int(m_controlBlurFbos.size()) : 0;
        shader->setUniformValue("u_glassMaxLod", float(levels));
        GLint units[LiquidGlassStyle::kControlCenterMaxBlurLevels];
        for (int i = 0; i < LiquidGlassStyle::kControlCenterMaxBlurLevels; ++i)
            units[i] = levels ? 2 + qMin(i, levels - 1) : 0;
        shader->setUniformValueArray("u_glassMips[0]", units, LiquidGlassStyle::kControlCenterMaxBlurLevels);
    }
    // 降低高画质抖动强度，最高画质关闭抖动，避免确定性像素图案形成细网格。
    const float ditherWeight = qBound(0.0f, (1.5f - material.m_renderScale) / 0.9f, 1.0f);
    const float dither = (material.m_noiseAmount / LiquidGlassStyle::kNoiseAmount) * (ditherWeight / 255.f);
    shader->setUniformValue("u_noise", dither);
    shader->setUniformValue("u_edgeAaScale",
                                   qBound(0.85f, 0.65f + material.m_renderScale * 0.45f, 1.30f));
    shader->setUniformValue("u_opacity", material.m_glassOpacity * m_glassPresentationOpacity * object.opacity);
    shader->setUniformValue("u_liquidGlassSurface", int(surface));
    shader->setUniformValue("u_liquidGlassTransparency", material.m_liquidGlassTransparency);
    shader->setUniformValue("u_darkMode", material.m_darkModeEnabled);
    shader->setUniformValue("u_devicePixelRatio", dpr);
    shader->setUniformValue("u_materialStyle", LiquidGlassStyle::styleIndex(material.m_materialStyle));
    shader->setUniformValue("u_frost", material.m_frost);
    shader->setUniformValue("u_saturation", material.m_saturation);
    shader->setUniformValue("u_highlightStrength", material.m_highlightStrength);
    shader->setUniformValue("u_hairline", material.m_hairline);
    shader->setUniformValue("u_milk", material.m_milk);
    shader->setUniformValue("u_lightSurface", material.m_lightSurface);
    shader->setUniformValue("u_wallpaperTintEnabled", material.m_wallpaperTintEnabled);
    if (surface == LiquidGlassStyle::Surface::DesktopCard) {
        static const QVector3D lightTone(ShellAppearance::number("widget.desktopClearLuminance.light"),
                                         ShellAppearance::number("widget.desktopClearLift.light"),
                                         ShellAppearance::number("widget.desktopClearChroma.light"));
        static const QVector3D darkTone(ShellAppearance::number("widget.desktopClearLuminance.dark"),
                                        ShellAppearance::number("widget.desktopClearLift.dark"),
                                        ShellAppearance::number("widget.desktopClearChroma.dark"));
        shader->setUniformValue("u_desktopClearTone", material.m_darkModeEnabled ? darkTone : lightTone);
    }
    if (surface == LiquidGlassStyle::Surface::DesktopCard && material.m_darkModeEnabled) {
        static const float sideReduction = ShellAppearance::number("widget.desktopDarkClearSideReflectionReduction");
        shader->setUniformValue("u_desktopDarkSideReflectionReduction", sideReduction);
        static const QVector4D reflection = [] {
            const QColor reduction = ShellAppearance::sourceColor("widget.desktopDarkOuterReflectionReduction");
            return QVector4D(reduction.redF(), reduction.greenF(), reduction.blueF(),
                             ShellAppearance::number("widget.desktopDarkOuterReflectionWidth"));
        }();
        shader->setUniformValue("u_desktopDarkOuterReflection", reflection);
    }
    if (surface == LiquidGlassStyle::Surface::Gallery && material.m_darkModeEnabled) {
        shader->setUniformValue("u_galleryDarkClearUpperTint",
            ShellAppearance::sourceColor("widget.galleryDarkClearUpperTint"));
        shader->setUniformValue("u_galleryDarkClearLowerTint",
            ShellAppearance::sourceColor("widget.galleryDarkClearLowerTint"));
    }
    shader->setUniformValue("u_userTint", QVector4D(material.m_userTint.redF(),material.m_userTint.greenF(),material.m_userTint.blueF(),material.m_userTintAmount));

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
    shader->setUniformValue("u_numConnections", count);
    if (count > 0) {
        shader->setUniformValueArray("u_connCenterB", centers.constData(), count);
        shader->setUniformValueArray("u_connHalfSizeB", halves.constData(), count);
        shader->setUniformValueArray("u_connPowerB", powers.constData(), count, 1);
        shader->setUniformValueArray("u_connStrength", strengths.constData(), count, 1);
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, trashSdf ? m_dockTrashSdfTexture : m_bgTexture);
    if (usePyramid && m_controlMipsReady) {
        for (int i = 0; i < m_controlBlurFbos.size(); ++i) {
            glActiveTexture(GL_TEXTURE2 + i);
            glBindTexture(GL_TEXTURE_2D, m_controlBlurFbos[i]->texture());
        }
    }
    glActiveTexture(GL_TEXTURE0);
    const auto* backdrop = desktopCard ? m_cardBackdrop.get() : m_sceneFbo;
    glBindTexture(GL_TEXTURE_2D, backdrop ? backdrop->texture() : 0);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawFullscreenQuad(shader);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (usePyramid && m_controlMipsReady) {
        for (int i = 0; i < m_controlBlurFbos.size(); ++i) {
            glActiveTexture(GL_TEXTURE2 + i);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
    }
    glActiveTexture(GL_TEXTURE0);
    shader->release();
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
        if (i == m_dockTrashGlassObject || !m_objects[i].visible || m_objects[i].rotation != 0
            || m_objects[i].pointerSide != PointerSide::None)
            continue;
        for (int j = i + 1; j < m_objects.size(); ++j) {
            if (j == m_dockTrashGlassObject || !m_objects[j].visible || m_objects[j].rotation != 0
                || m_objects[j].pointerSide != PointerSide::None)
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

void QtGlassFlowScene::setPresentationAntialiasingBypassed(bool bypassed)
{
    if (m_presentationAntialiasingBypassed == bypassed)
        return;
    m_presentationAntialiasingBypassed = bypassed;
    update();
}

bool QtGlassFlowScene::prepareAntialiasingTarget(const QSize& nativeSize)
{
    // Keep the settled target for reuse. Motion still uses shader and painter edge coverage.
    if (m_presentationAntialiasingBypassed)
        return false;
    if (!m_imageAntialiasingEnabled) {
        delete m_antialiasingFbo;
        m_antialiasingFbo = nullptr;
        return false;
    }
    if (m_antialiasingFbo && m_antialiasingFbo->size() == nativeSize)
        return true;
    delete m_antialiasingFbo;
    m_antialiasingFbo = nullptr;
    if (QOpenGLFramebufferObject::hasOpenGLFramebufferBlit()) {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setInternalTextureFormat(GL_RGBA8);
        GLint maximum = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maximum);
        if (maximum < 2)
            return false;
        format.setSamples(qMin(8, maximum));
        auto* target = new QOpenGLFramebufferObject(nativeSize, format);
        if (target->isValid() && target->format().samples() == format.samples()) {
            m_antialiasingFbo = target;
            return true;
        }
        delete target;
    }
    RenderDiagnostics::write("render.image-aa.unavailable", QStringLiteral("Requested MSAA target unavailable"));
    return false;
}

bool QtGlassFlowScene::prepareForegroundTarget(const QSize& nativeSize)
{
    if (m_foregroundFbo && m_foregroundFbo->size() == nativeSize)
        return true;
    delete m_foregroundFbo;
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    m_foregroundFbo = new QOpenGLFramebufferObject(nativeSize, format);
    if (!m_foregroundFbo->isValid()) {
        delete m_foregroundFbo;
        m_foregroundFbo = nullptr;
        RenderDiagnostics::write("render.foreground.unavailable",
                                 QStringLiteral("Native-resolution foreground target unavailable"), 1000);
        return false;
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_foregroundFbo->texture());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool QtGlassFlowScene::uploadSpotlightShapeSet(float dpr)
{
    // Spotlight creates one search panel and four shortcut shapes, in this order.
    std::array<QVector4D, 5> shapes;
    std::array<float, 5> radii;
    int count = 0;
    if (m_spotlightCompositionEnabled && m_spotlightShapeSmoothness > 0.f) {
        for (const GlassObject& object : std::as_const(m_objects)) {
            if (!object.visible || object.opacity <= 0.f || object.size.isEmpty())
                continue;
            const QRectF bounds(object.position, object.size);
            shapes[count] = QVector4D(bounds.center().x() * dpr, (height() - bounds.center().y()) * dpr,
                                        bounds.width() * .5 * dpr, bounds.height() * .5 * dpr);
            radii[count] = object.cornerRadius * dpr;
            if (++count == int(shapes.size()))
                break;
        }
    }
    m_glassShader->setUniformValue("u_spotlightShapeCount", count);
    if (!count)
        return false;
    m_glassShader->setUniformValueArray("u_spotlightShape", shapes.data(), count);
    m_glassShader->setUniformValueArray("u_spotlightRadius", radii.data(), count, 1);
    m_glassShader->setUniformValue("u_spotlightSmoothness", m_spotlightShapeSmoothness * dpr);
    return true;
}

void QtGlassFlowScene::renderSpotlightForeground(const QSize& nativeSize, float dpr)
{
    const auto optics = LiquidGlassStyle::kSpotlightContentLens;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, nativeSize.width(), nativeSize.height());
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_foregroundFbo->texture());
    m_glassShader->bind();
    m_glassShader->setUniformValue("u_spotlightForeground", true);
    m_glassShader->setUniformValue("u_blurredTex", 0);
    m_glassShader->setUniformValue("u_foregroundLens", QVector4D(
        optics.refractionHeight * dpr, optics.refractionAmount * dpr,
        optics.refractionOffset * dpr, optics.aberrationHeight * dpr));
    m_glassShader->setUniformValue("u_foregroundAberration", optics.aberrationAmount * dpr);
    m_glassShader->setUniformValue("u_foregroundTexel", QVector2D(
        1.f / nativeSize.width(), 1.f / nativeSize.height()));
    if (uploadSpotlightShapeSet(dpr)) {
        drawFullscreenQuad(m_glassShader);
    } else {
        glEnable(GL_SCISSOR_TEST);
        const QRect frameBounds(QPoint(), nativeSize);
        for (const GlassObject& object : std::as_const(m_objects)) {
            if (!object.visible || object.opacity <= 0.f || object.size.isEmpty())
                continue;
            const QRectF bounds(object.position, object.size);
            const QRect pixels = QRectF(bounds.topLeft() * dpr, bounds.size() * dpr)
                .toAlignedRect().adjusted(-1, -1, 1, 1).intersected(frameBounds);
            if (pixels.isEmpty())
                continue;
            glScissor(pixels.x(), nativeSize.height() - pixels.bottom() - 1,
                      pixels.width(), pixels.height());
            const QPointF center = widgetToNdc(bounds.center());
            const QSizeF half = widgetSizeToNdc(bounds.size()) * .5;
            m_glassShader->setUniformValue("u_objCenter", QVector2D(center.x(), center.y()));
            m_glassShader->setUniformValue("u_objHalfSize", QVector2D(half.width(), half.height()));
            m_glassShader->setUniformValue("u_objHalfSizePx", QVector2D(
                bounds.width() * .5 * dpr, bounds.height() * .5 * dpr));
            m_glassShader->setUniformValue("u_cornerRadiusPx", object.cornerRadius * dpr);
            drawFullscreenQuad(m_glassShader);
        }
        glDisable(GL_SCISSOR_TEST);
    }
    m_glassShader->setUniformValue("u_spotlightForeground", false);
    m_glassShader->release();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
}

QRegion QtGlassFlowScene::glassFootprint() const
{
    QRegion footprint;
    for (const auto& object : m_objects) {
        if (!object.visible || object.opacity <= 0 || object.size.isEmpty())
            continue;
        const QRectF bounds(object.position + object.dragOffset, object.size);
        // Keep fractional-DPI edge coverage inside the native window region.
        QPainterPath outline;
        const qreal radius = qMin(qreal(object.cornerRadius),
                                  qMin(bounds.width(), bounds.height()) / 2.);
        const qreal maskRadius = object.continuousCorners ? radius / 2. : radius;
        outline.addRoundedRect(bounds.adjusted(-2, -2, 2, 2), maskRadius, maskRadius);
        if (object.pointerSide != PointerSide::None && object.pointerDepth > 0) {
            const qreal halfWidth = object.pointerWidth / 2. + 2;
            const qreal depth = object.pointerDepth + 2;
            if (object.pointerSide == PointerSide::Bottom) {
                const qreal x = bounds.center().x() + object.pointerOffset;
                outline.addRect(QRectF(x - halfWidth, bounds.bottom(), 2 * halfWidth, depth));
            } else {
                const qreal y = bounds.center().y() + object.pointerOffset;
                const qreal x = object.pointerSide == PointerSide::Left ? bounds.left() - depth : bounds.right();
                outline.addRect(QRectF(x, y - halfWidth, depth, 2 * halfWidth));
            }
            outline.setFillRule(Qt::WindingFill);
        }
        if (m_dockGlassKind == LiquidGlassStyle::DockGlassKind::CartoucheLabel) {
            const qreal x = bounds.center().x() + m_dockLabelAnchorOffset;
            const qreal halfSide = LiquidGlassStyle::kDockLabelCartoucheSide / 2.;
            outline.addRect(QRectF(x - halfSide, bounds.bottom() - 2, 2 * halfSide,
                                   LiquidGlassStyle::kDockLabelCartoucheReserve + 2));
            outline.setFillRule(Qt::WindingFill);
        }
        if (object.rotation != 0) {
            QTransform rotate;
            rotate.translate(bounds.center().x(), bounds.center().y());
            rotate.rotate(object.rotation);
            rotate.translate(-bounds.center().x(), -bounds.center().y());
            outline = rotate.map(outline);
        }
        QRegion shape(outline.toFillPolygon().toPolygon(), outline.fillRule());
        if (object.viewport)
            shape &= object.viewport->toAlignedRect();
        footprint |= shape;
    }
    return footprint.intersected(rect());
}

void QtGlassFlowScene::paintGL()
{
    emit framePreparing();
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
    const bool nativeSpotlight = m_spotlightCompositionEnabled
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool nativeDock = m_liquidGlassSurface == LiquidGlassStyle::Surface::Dock
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool nativeMenu = m_appKitMenuCompositionEnabled
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu
        && m_materialStyle == LiquidGlassStyle::Style::LiquidGlass;
    const bool requiresPyramid = nativeControl || nativeNotification || nativeSpotlight || nativeDock || nativeMenu;
    const bool notificationBackdropVisible = m_notificationBackdropLeft >= 0. && m_notificationBackdropLeft < width();
    const bool requiresBackdrop = m_glassRenderingEnabled && (notificationBackdropVisible || std::any_of(
        m_objects.cbegin(), m_objects.cend(), [](const GlassObject& object) {
            return object.visible && !object.size.isEmpty() && object.opacity > 0;
        }));
    const bool targetsReady = requiresBackdrop && m_gpuReady
        && createFBOs(backdropSize.width(), backdropSize.height());

    if (targetsReady && !m_bgImage.isNull()) {
        const bool backdropChanged = m_blurCacheDirty || m_bgDirty;
        if (m_bgDirty)
            loadBackgroundTexture();
        updateConnections();
        if (finishStages) glFinish();
        if (m_measureFrameStages) m_lastFrameStagesNs[0] = frameCosts.nsecsElapsed();
        if (m_blurCacheDirty) {
            renderBackgroundToFbo(m_sceneFbo);
            m_controlMipsReady = false;
            m_blurCacheDirty = false;
            if (nativeControl) {
                const float radius = m_blurIterations > 0
                    ? LiquidGlassStyle::controlCenterBlurRadiusTexels(m_blurRadius, float(dpr)) : 0.f;
                m_blurCacheDirty = !runGlassBlurPyramid(radius * nativeBlurAdjustment(true));
            } else if (nativeSpotlight) {
                const float radius = qMax(LiquidGlassStyle::kSpotlightFillBlurRadius,
                    LiquidGlassStyle::kSpotlightBlurRadius + m_spotlightTransitionBlur);
                m_blurCacheDirty = !runGlassBlurPyramid(
                    LiquidGlassStyle::glassBlurRadiusTexels(radius, float(dpr) * backdropScale * nativeBlurAdjustment()));
            } else if (nativeNotification) {
                const auto optics = LiquidGlassStyle::notificationGlassOptics(m_fPower, m_darkModeEnabled, 1.f);
                m_blurCacheDirty = !runGlassBlurPyramid(
                    LiquidGlassStyle::glassBlurRadiusTexels(optics.blurRadius, float(dpr) * backdropScale * nativeBlurAdjustment()));
            } else if (nativeMenu) {
                const QSizeF size = m_objects.isEmpty() ? QSizeF{} : m_objects.first().size;
                const auto optics = LiquidGlassStyle::menuGlassOptics(
                    float(qMin(size.width(), size.height())), m_darkModeEnabled);
                const float texelsPerPoint = float(dpr) * backdropScale * nativeBlurAdjustment();
                const float fillRadius = LiquidGlassStyle::glassBlurRadiusTexels(
                    LiquidGlassStyle::kMenuGlassFillBlurRadius, texelsPerPoint);
                m_blurCacheDirty = !runGlassBlurPyramid(qMax(fillRadius,
                    LiquidGlassStyle::menuBleedRadiusTexels(optics, texelsPerPoint)));
            } else if (nativeDock) {
                const auto optics = dockGlassOptics();
                const float inputRadius = qMax(optics.blurRadius, optics.blurFillRadius);
                m_blurCacheDirty = !runGlassBlurPyramid(
                    LiquidGlassStyle::glassBlurRadiusTexels(inputRadius, float(dpr) * backdropScale * nativeBlurAdjustment(true)));
            } else {
                runBlurPass(backdropScale);
            }
        }
        if (m_notificationCompositionEnabled)
            prepareDesktopCardBackdrop(nativeSize, backdropChanged);
    }

    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[1] = frameCosts.nsecsElapsed();
    const bool multisampled = prepareAntialiasingTarget(nativeSize);
    const bool backdropReady = targetsReady && !m_bgImage.isNull() && m_bgTexture
        && (!requiresPyramid || m_controlMipsReady);
    const bool spotlightForeground = nativeSpotlight && backdropReady
        && m_liquidGlassSurface == LiquidGlassStyle::Surface::ContextMenu;
    const bool drawNotificationBackdrop = notificationBackdropVisible && backdropReady;
    const bool composeNotification = !spotlightForeground && (m_bottomFade.z() > 0.f || drawNotificationBackdrop)
        && m_gpuReady && prepareForegroundTarget(nativeSize);
    if (!spotlightForeground && !composeNotification && !m_notificationCompositionEnabled && m_foregroundFbo) {
        delete m_foregroundFbo;
        m_foregroundFbo = nullptr;
    }
    if ((spotlightForeground && !prepareForegroundTarget(nativeSize))
        || (requiresBackdrop && !backdropReady && (!m_realtimeBackdropRendering || m_frameRevision == 0))) {
        if (!m_realtimeBackdropRendering && m_frameComplete
            && m_completeFramebuffer == defaultFramebufferObject() && m_completeFrameSize == nativeSize)
            return;
        m_frameComplete = false;
        glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    const GLuint resultFramebuffer = composeNotification ? m_foregroundFbo->handle() : defaultFramebufferObject();
    const GLuint outputFramebuffer = multisampled ? m_antialiasingFbo->handle() : resultFramebuffer;
    glBindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
    if (multisampled)
        glEnable(GL_MULTISAMPLE);
    // 最终帧缓冲保持屏幕原生分辨率，背景与模糊缓存使用材质的采样倍率。
    glViewport(0, 0, nativePixelWidth, nativePixelHeight);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (backdropReady) {
        for (int i = 0; i < m_objects.size(); ++i)
            if (i != m_topmostGlassObject) renderGlassObject(i);
        renderGlassObject(m_topmostGlassObject);
    }
    glDisable(GL_BLEND);
    reportGlErrors("glass-paint");
    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[2] = frameCosts.nsecsElapsed();

    if (spotlightForeground) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_foregroundFbo->handle());
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    }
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
    if (spotlightForeground) {
        glBindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
        renderSpotlightForeground(nativeSize, float(dpr));
    }
    if (multisampled) {
        glDisable(GL_SCISSOR_TEST);
        auto* gl = context()->extraFunctions();
        gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, m_antialiasingFbo->handle());
        gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resultFramebuffer);
        gl->glBlitFramebuffer(0, 0, nativePixelWidth, nativePixelHeight,
                              0, 0, nativePixelWidth, nativePixelHeight,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    if (composeNotification) {
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_foregroundFbo->texture());
        m_blitShader->bind();
        m_blitShader->setUniformValue("u_texture", 0);
        m_blitShader->setUniformValue("u_flipY", false);
        m_blitShader->setUniformValue("u_bottomFade", QVector3D(nativePixelHeight - m_bottomFade.x() * dpr,
                                                               m_bottomFade.y() * dpr, m_bottomFade.z()));
        m_blitShader->setUniformValue("u_texel", QVector2D(dpr / nativePixelWidth, dpr / nativePixelHeight));
        if (drawNotificationBackdrop) {
            glActiveTexture(GL_TEXTURE1);
            // The pyramid is already filtered, premultiplied and oriented in GL coordinates.
            auto* blurred = nativeNotification && m_controlMipsReady && !m_controlBlurFbos.isEmpty()
                ? m_controlBlurFbos.last() : m_sceneFbo;
            glBindTexture(GL_TEXTURE_2D, blurred->texture());
            m_blitShader->setUniformValue("u_panelSource", 1);
            m_blitShader->setUniformValue("u_panelBackdrop", true);
            m_blitShader->setUniformValue("u_panelLeft", float(m_notificationBackdropLeft / width()));
            m_blitShader->setUniformValue("u_backdropTransform", backdropTransform());
        }
        drawFullscreenQuad(m_blitShader);
        if (drawNotificationBackdrop) {
            m_blitShader->setUniformValue("u_panelBackdrop", false);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE0);
        }
        m_blitShader->setUniformValue("u_bottomFade", QVector3D());
        m_blitShader->release();
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    reportGlErrors("overlay-paint");
    if (finishStages) glFinish();
    if (m_measureFrameStages) m_lastFrameStagesNs[3] = frameCosts.nsecsElapsed();
    m_frameComplete = true;
    m_completeFramebuffer = defaultFramebufferObject();
    m_completeFrameSize = nativeSize;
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

void QtGlassFlowScene::copyTransitionMaterial(const QtGlassFlowScene& source)
{
    setLiquidGlassSurface(source.m_liquidGlassSurface);
    setDarkModeEnabled(source.m_darkModeEnabled);
    setLightSurface(source.m_lightSurface);
    applyMaterialConfiguration({source.m_materialStyle, source.m_liquidGlassTransparency,
                                source.materialParameters()});
    setUserTint(source.m_userTint, source.m_userTintAmount);
    setWallpaperTintEnabled(source.m_wallpaperTintEnabled);
    setRenderScale(source.m_renderScale);
    setImageAntialiasingEnabled(source.m_imageAntialiasingEnabled);
    setGlassRenderingEnabled(source.m_glassRenderingEnabled);
    m_controlCenterCompositionEnabled = source.m_controlCenterCompositionEnabled;
    m_notificationCompositionEnabled = source.m_notificationCompositionEnabled;
    m_appKitMenuCompositionEnabled = source.m_appKitMenuCompositionEnabled;
    m_spotlightCompositionEnabled = source.m_spotlightCompositionEnabled;
    m_spotlightShapeSmoothness = source.m_spotlightShapeSmoothness;
    m_topmostGlassObject = source.m_topmostGlassObject;
    m_dockGlassKind = source.m_dockGlassKind;
    m_dockLabelAnchorOffset = source.m_dockLabelAnchorOffset;
    m_dockTrashGlassObject = source.m_dockTrashGlassObject;
    setGlassPresentationOpacity(source.m_glassPresentationOpacity);
    m_galleryBottomRadius = source.m_galleryBottomRadius;
    m_realtimeBackdropRendering = source.m_realtimeBackdropRendering;
}

void QtGlassFlowScene::setTransitionLayout(const GlassLayout& layout, const QTransform& transform)
{
    m_objects = layout.objects;
    const qreal scale = qMin(transform.m11(), transform.m22());
    for (auto& object : m_objects) {
        const QRectF box = transform.mapRect(QRectF(object.position + object.dragOffset, object.size));
        object.position = box.topLeft();
        object.size = box.size();
        object.dragOffset = {};
        object.cornerRadius *= float(scale);
        object.pointerOffset *= float(scale);
        object.pointerWidth *= float(scale);
        object.pointerDepth *= float(scale);
        object.pointerOverlap *= float(scale);
        if (object.viewport)
            object.viewport = transform.mapRect(*object.viewport);
        if (object.fill && !object.fill->clipRect.isEmpty()) {
            object.fill->clipRect = transform.mapRect(object.fill->clipRect);
            object.fill->clipRadius *= float(scale);
        }
    }
    m_glassClipRect = layout.clip ? std::optional<QRectF>(transform.mapRect(*layout.clip)) : std::nullopt;
    m_connectionsDirty = true;
    update();
}

void QtGlassFlowScene::seedTransitionBackdrop(const QtGlassFlowScene& source)
{
    const QRect bounds = source.m_backgroundSourceRect.isEmpty() ? source.rect() : source.m_backgroundSourceRect;
    const QPoint offset = mapFromGlobal(source.mapToGlobal(QPoint()));
    setBackgroundImageInternal(source.m_bgImage, source.m_bgImageAlreadyFlipped, bounds.translated(offset));
}

QImage QtGlassFlowScene::transitionInk()
{
    const qreal dpr = devicePixelRatioF();
    const QSize pixels(qRound(width() * dpr), qRound(height() * dpr));
    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    if (image.isNull())
        return {};
    m_textRenderer.begin(&image, pixels);
    GraphicsQuality::Scope quality(m_imageAntialiasingEnabled);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, m_imageAntialiasingEnabled);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_imageAntialiasingEnabled);
    paintOverlay(painter);
    painter.end();
    m_textRenderer.end();
    return image;
}

QImage QtGlassFlowScene::surfaceSnapshot(bool nativeResolution)
{
    if (!isValid() || !m_frameComplete)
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
        return {};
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
    if (canBlit && reduced != native) {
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
    QImage pixels;
    if (readSize == reduced) {
        pixels = QImage(readSize, QImage::Format_RGBA8888_Premultiplied);
        PixelTransferScope transfer(this, false);
        if (!pixels.isNull())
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
    if (pixels.isNull())
        return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    pixels = pixels.flipped(Qt::Vertical);
#else
    pixels = pixels.mirrored(false, true);
#endif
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
