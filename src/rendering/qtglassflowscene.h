// 基于 QtGlassFlow 修改，增加背景输入、按需刷新与桌面集成。采用 GPL v3，见项目根目录 LICENSE。

#ifndef QTGLASSFLOWSCENE_H
#define QTGLASSFLOWSCENE_H

#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QOpenGLFramebufferObject>
#include <QVector>
#include <QVector3D>
#include <QCache>
#include <QSet>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QElapsedTimer>
#include <QImage>
#include <QColor>
#include <QRegion>
#include <chrono>
#include <optional>
#include <memory>
#include <QPointer>
#include "rendering/text/cleartypetext.h"
#include "rendering/liquidglassstyle.h"

class QPainter;
class QChronoTimer;
class QScreen;
class QWindow;
class QShowEvent;
class QHideEvent;

class QtGlassFlowScene : public QOpenGLWidget, protected QOpenGLFunctions
{
    Q_OBJECT
    ClearTypeText::Renderer m_textRenderer;
public:
    // 未保存自定义设置时，完全沿用原有液态玻璃材质。
    struct MaterialParameters {
        float opacity = 1.0f;
        float refraction = LiquidGlassStyle::kRefractionPower;
        float blurRadius = LiquidGlassStyle::kBlurRadius;
        int blurIterations = LiquidGlassStyle::kBlurIterations;
        float noise = LiquidGlassStyle::kNoiseAmount;
        std::optional<float> saturation;
        std::optional<float> frost;
        std::optional<float> edge;
    };

    struct MaterialConfiguration {
        LiquidGlassStyle::Style style;
        float transparency;
        MaterialParameters parameters;
    };
    static MaterialConfiguration savedMaterialConfiguration(bool darkMode,
        std::optional<LiquidGlassStyle::Style> requestedStyle = std::nullopt);
    static bool saveMaterialConfiguration(bool darkMode, const MaterialConfiguration& configuration);
    static MaterialParameters normalizedMaterialParameters(const MaterialParameters& parameters);

    enum class PointerSide { None = 0, Bottom = 1, Left = 2, Right = 3, Top = 4 };
    // A painted foreground layer can share the native SDF contour without
    // refracting the backdrop a second time (for example a menu selection).
    struct ObjectFill {
        QColor top, bottom, rim;
        float rimWidth = 0.0f;
        QRectF clipRect;
        float clipRadius = 0.0f;
    };
    struct GlassObject {
        QPointF position;
        QSizeF size;
        float powerFactor;
        float cornerRadius;
        QPointF dragOffset;
        bool visible;
        bool squareCorners = false;
        bool continuousCorners = false;
        std::optional<ObjectFill> fill;
        float rotation = 0;
        float opacity = 1.f;
        QPointer<const QtGlassFlowScene> desktopCardMaterial;
        float notificationSubdued = 0.f;
        bool notificationCard = false, notificationCompact = false;
        PointerSide pointerSide = PointerSide::None;
        float pointerOffset = 0, pointerWidth = 0, pointerDepth = 0, pointerOverlap = 0;

        GlassObject()
            : powerFactor(LiquidGlassStyle::kShapePower), cornerRadius(0.0f), visible(true) {}
        std::optional<QRectF> viewport;
    };

    struct GlassLayout {
        QVector<GlassObject> objects;
        std::optional<QRectF> clip;
    };
    GlassLayout glassLayout() const { return {m_objects, m_glassClipRect}; }
    void setTransitionLayout(const GlassLayout& layout, const QTransform& transform);
    void copyTransitionMaterial(const QtGlassFlowScene& source);
    void seedTransitionBackdrop(const QtGlassFlowScene& source);
    QImage transitionInk();

    struct Connection {
        int objA;
        int objB;
        float strength;
    };

    explicit QtGlassFlowScene(QWidget *parent = nullptr);
    ~QtGlassFlowScene() override;

    int addGlassObject(const QPointF &pos, const QSizeF &size,
                       float power = LiquidGlassStyle::kShapePower);
    void setGlassObjectGeometry(int index, const QPointF &pos,
                                const QSizeF &size);
    void setGlassObjectCornerRadius(int index, float radius, bool squareWhenZero = false);
    void setGlassObjectVisible(int index, bool visible);
    void setGlassObjectOpacity(int index, float opacity);
    void setGlassObjectDesktopCardMaterial(int index, const QtGlassFlowScene* source);
    void setGlassObjectRotation(int index, float degrees);
    void setGlassObjectPointer(int index, PointerSide side, float offset = 0,
                               float width = 0, float depth = 0, float overlap = 0);
    void setBackgroundImage(const QImage &image);
    // 图像已按 GL 纹理坐标翻转，避免实时裁剪再次复制。
    void setBackgroundImageFlipped(const QImage &image);

    void setGlassRenderingEnabled(bool enabled);
    bool glassRenderingEnabled() const { return m_glassRenderingEnabled; }
    void setGlassOpacity(float opacity);
    float glassOpacity() const { return m_glassOpacity; }
    float glassPresentationOpacity() const { return m_glassPresentationOpacity; }
    void setGlassPresentationOpacity(float opacity);
    void setLiquidGlassTransparency(float transparency);
    float liquidGlassTransparency() const { return m_liquidGlassTransparency; }
    void setDarkModeEnabled(bool enabled);
    bool darkModeEnabled() const { return m_darkModeEnabled; }
    MaterialParameters materialParameters() const;
    void setMaterialParameters(const MaterialParameters& parameters);
    // 材质样式只切换表面光学模型；可调参数仍由 MaterialParameters 覆盖。
    void setMaterialStyle(LiquidGlassStyle::Style style);
    LiquidGlassStyle::Style materialStyle() const { return m_materialStyle; }
    // 允许宿主在亮色主题下使用亮色底板。
    void setLightSurface(bool light);
    bool lightSurface() const { return m_lightSurface; }
    // 覆盖样式的描边强度。
    void setHairlineAmount(float amount);
    // 重新从设置读取材质样式与参数；菜单等每次弹出都会重建的表面在显示前调用。
    void applyMaterialConfiguration(const MaterialConfiguration& configuration);
    void reloadMaterialFromSettings();
    void reloadMaterialFromSettings(bool darkMode, bool lightSurface);
    void reloadShellAppearance();
    void setUserTint(const QColor& color, float amount);
    void setWallpaperTintEnabled(bool enabled);
    // 风格的默认值，供设置页填充控件和“恢复默认材质”使用。
    static MaterialParameters styleParameters(LiquidGlassStyle::Style style, bool darkMode);
    void setRefreshInterval(int intervalMs);
    int refreshInterval() const;
    static std::chrono::nanoseconds displayFrameInterval(const QScreen* screen);
    // 由宿主处理窗口拖动时，仍可启用交互刷新节奏。
    void setInteractionActive(bool active);
    // 为连续变化的内容启用动画，例如平滑秒针；静态卡片按需绘制。
    void setAnimationEnabled(bool enabled);
    bool animationEnabled() const { return m_animationEnabled; }
    void setContinuousRenderingEnabled(bool enabled);
    void setRealtimeBackdropRendering(bool enabled) { m_realtimeBackdropRendering = enabled; }
    void setRenderingSuspended(bool suspended);
    bool hasCompleteFrame() const { return m_frameComplete; }
    quint64 frameRevision() const { return m_frameRevision; }
    // 读取最后完成帧，不触发额外重绘；每个视觉版本缓存一张预乘图像。
    QImage surfaceSnapshot(bool nativeResolution = false);
    quint64 snapshotReadbacks() const { return m_snapshotReadbacks; }

    // 内部背景与 FBO 分辨率倍率；最终窗口仍按屏幕原生像素合成，1.0 表示原生画质。
    void setRenderScale(float scale);
    float renderScale() const { return m_renderScale; }

    void setImageAntialiasingEnabled(bool enabled);
    void setPresentationAntialiasingBypassed(bool bypassed);
    bool imageAntialiasingEnabled() const { return m_imageAntialiasingEnabled; }

    void setPowerFactor(float v);
    void setRefractionPower(float v);
    void setBlurRadius(float v);
    void setBlurIterations(int v);
    void setNoiseAmount(float v);
    void setAttractionDistance(float v);

signals:
    void darkModeChanged();
    void materialStyleChanged();
    void framePreparing();
    void frameRendered();
    void frameComposing();
    void displayCadenceChanged();
    void materialAccessibilityChanged();

protected:
    void setLiquidGlassSurface(LiquidGlassStyle::Surface surface);
    void setDockLabelGlass(bool cartouche, float anchorOffset);
    void setDockTrashGlass(const QRectF& tile, float opacity);
    void setAppKitMenuCompositionEnabled(bool enabled);
    void setSpotlightCompositionEnabled(bool enabled);
    void setSpotlightShapeSmoothness(float points);
    void setSpotlightTransitionBlur(float points);
    void setNotificationCompositionEnabled(bool enabled);
    void setNotificationBottomFade(qreal edge, qreal height, qreal strength) {
        m_bottomFade = QVector3D(edge, height, strength);
    }
    void setNotificationBackdrop(qreal left) {
        m_notificationBackdropLeft = left;
    }
    void setNotificationObjectMaterial(int index, float subdued, bool card, bool compact);
    void setControlCenterCompositionEnabled(bool enabled);
    bool controlCenterCompositionEnabled() const { return m_controlCenterCompositionEnabled; }
    bool centerCompositionEnabled() const {
        return m_controlCenterCompositionEnabled || m_notificationCompositionEnabled;
    }
    void setTopmostGlassObject(int index);
    void setGlassObjectContinuousCorners(int index, bool enabled);
    void setGlassObjectFill(int index, const QColor& top, const QColor& bottom,
                            const QColor& rim, float rimWidth,
                            const QRectF& clipRect = {}, float clipRadius = 0.0f);
    void setBackgroundImage(const QImage &image, const QRect &sourceRect);
    int backdropSamplingMargin() const;
    QRegion glassFootprint() const;
    void setGalleryBottomRadius(qreal radius) { m_galleryBottomRadius = radius; update(); }
    qreal galleryBottomRadius() const { return m_galleryBottomRadius; }
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    virtual void paintOverlay(QPainter &painter);
    void setGlassClipRect(const QRectF &rect);
    void setGlassObjectClipRect(int index, const QRectF &rect);
    float backdropRenderScale() const;
    float requiredBackdropScale() const;
    LiquidGlassStyle::DockGlassOptics dockGlassOptics() const;
    float galleryBlurRadius() const;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    friend class WidgetRegression;
    bool compileProgram(QOpenGLShaderProgram *prog,
                        const QString &vertPath,
                        const QString &fragPath, const QByteArray &fragmentDefine = {});
    void initQuad();
    void cleanupGL();
    void reportGlErrors(const char* stage);
    void bindFullscreenQuad(QOpenGLShaderProgram* program);
    void releaseFullscreenQuad(QOpenGLShaderProgram* program);
    void drawFullscreenQuad(QOpenGLShaderProgram *prog);
    QOpenGLShaderProgram* blurProgram(int sampleCount);
    QVector4D backdropTransform() const;
    QSize backdropPixelSize(const QSize &nativeSize) const;
    bool createFBOs(int w, int h);
    bool prepareAntialiasingTarget(const QSize& nativeSize);
    bool prepareForegroundTarget(const QSize& nativeSize);
    void destroyFBOs();
    void loadBackgroundTexture();
    bool loadDockTrashSdf();
    void renderBackgroundToFbo(QOpenGLFramebufferObject* target);
    void runBlurPass(float backdropScale);
    float desktopCardBlurSigma(float scale, float dpr) const;
    static int blurSampleStride(float scale);
    void blurBackdrop(QOpenGLFramebufferObject* target, QOpenGLFramebufferObject* ping,
                      float sigma, int baseStride, int iterations);
    void prepareDesktopCardBackdrop(const QSize& nativeSize, bool backdropChanged);
    void updateSurfaceOptics();
    float nativeBlurAdjustment(bool radiusAlreadyApplied = false) const;
    bool runGlassBlurPyramid(float radiusTexels);
    void renderGlassObject(int index);
    void renderSpotlightForeground(const QSize& nativeSize, float dpr);
    bool uploadSpotlightShapeSet(float dpr);
    void updateConnections();
    void syncTimerCadence();
    void setBackgroundImageInternal(const QImage &image, bool alreadyFlipped, const QRect &sourceRect = {});
    bool hitTest(int objIndex, const QPointF &widgetPos) const;

    QPointF widgetToNdc(const QPointF &p) const;
    QSizeF widgetSizeToNdc(const QSizeF &s) const;

    QOpenGLFramebufferObject *m_sceneFbo;
    QOpenGLFramebufferObject *m_blurPingFbo;
    QVector<QOpenGLFramebufferObject *> m_controlBlurFbos;
    QOpenGLShaderProgram *m_controlDownsampleShader = nullptr;
    bool m_controlMipsReady = false;
    QOpenGLShaderProgram *m_blitShader;
    QOpenGLShaderProgram *m_blurShader;
    // 按采样数缓存最多四个程序，必须在所属上下文中清空。
    QCache<int, QOpenGLShaderProgram> m_blurPrograms{4};
    QSet<int> m_failedBlurPrograms;
    QOpenGLShaderProgram *m_glassShader;
    std::unique_ptr<QOpenGLShaderProgram> m_desktopCardShader;
    QOpenGLBuffer m_quadVbo;
    bool m_quadInitialized;
    bool m_gpuReady = false;
    bool m_fboRetryQueued = false;
    bool m_frameComplete = false;
    quint64 m_composingRevision = 0;
    GLuint m_completeFramebuffer = 0;
    QSize m_completeFrameSize;
    quint64 m_frameRevision = 0;
    QImage m_surfaceSnapshot;
    std::unique_ptr<QOpenGLFramebufferObject> m_cardBackdrop, m_cardBackdropPing;
    float m_cardBackdropSigma = 0;
    int m_cardBackdropIterations = 0;
    quint64 m_snapshotRevision = 0;
    quint64 m_snapshotReadbacks = 0;
    QOpenGLFramebufferObject* m_snapshotFbo = nullptr;
    QOpenGLFramebufferObject* m_antialiasingFbo = nullptr;
    QOpenGLFramebufferObject* m_foregroundFbo = nullptr;
    bool m_imageAntialiasingEnabled = true;
    bool m_presentationAntialiasingBypassed = false;

    GLuint m_bgTexture;
    GLuint m_dockTrashSdfTexture = 0;
    int m_bgWidth;
    int m_bgHeight;
    bool m_bgTextureOpaque = false;
    QImage m_bgImage;
    QRect m_backgroundSourceRect;
    bool m_bgImageAlreadyFlipped;
    bool m_bgDirty;
    bool m_glassRenderingEnabled;
    float m_glassOpacity;
    float m_glassPresentationOpacity = 1.0f;
    bool m_darkModeEnabled = false;
    bool m_realtimeBackdropRendering = false;
    bool m_blurCacheDirty;
    float m_renderScale;

    QVector<GlassObject> m_objects;
    int m_topmostGlassObject = -1;
    int m_dockTrashGlassObject = -1;
    std::optional<QRectF> m_glassClipRect;
    QVector<Connection> m_connections;
    bool m_connectionsDirty;

    float m_fPower;
    qreal m_galleryBottomRadius = -1.0;
    float m_blurRadius;
    int m_blurIterations;
    float m_noiseAmount;
    // 由材质样式决定、不对外暴露的表面参数。
    LiquidGlassStyle::Style m_materialStyle = LiquidGlassStyle::kDefaultStyle;
    bool m_lightSurface = false;
    QColor m_userTint;
    float m_userTintAmount = 0;
    bool m_wallpaperTintEnabled = true;
    int m_appliedIconStyle = -1;
    LiquidGlassStyle::Surface m_liquidGlassSurface = LiquidGlassStyle::Surface::Standard;
    LiquidGlassStyle::DockGlassKind m_dockGlassKind = LiquidGlassStyle::DockGlassKind::Shelf;
    float m_dockLabelAnchorOffset = 0.f;
    bool m_controlCenterCompositionEnabled = false;
    bool m_appKitMenuCompositionEnabled = false;
    bool m_spotlightCompositionEnabled = false;
    float m_spotlightShapeSmoothness = 0.f;
    float m_spotlightTransitionBlur = 0.f;
    bool m_notificationCompositionEnabled = false;
    QVector3D m_bottomFade;
    qreal m_notificationBackdropLeft = -1.;
    float m_liquidGlassTransparency = LiquidGlassStyle::kDefaultTransparency;
    std::optional<float> m_materialSaturation, m_materialFrost, m_materialEdge;
    float m_frost = 0.0f;
    float m_saturation = 1.0f;
    float m_hairline = 0.0f;
    float m_milk = 0.0f;
    float m_highlightStrength = 1.0f;
    float m_attractionDist;
    float m_globalPower;

    // 高斯偏移仅随模糊参数和画质变化，背景更新时复用，避免每帧计算指数表。
    float m_blurKernelSigma = -1.0f;
    int m_blurKernelStride = 0;
    QVector<QVector2D> m_blurKernelSamples;
    float m_blurKernelCenterWeight = 1.0f;
    QOpenGLShaderProgram* m_uploadedKernelProgram = nullptr;
    float m_uploadedKernelSigma = -1.0f;
    int m_uploadedKernelStride = 0;

    QChronoTimer *m_timer;
    int m_refreshInterval;
    QPointer<QWindow> m_cadenceWindow;
    QMetaObject::Connection m_windowScreenChanged, m_screenRefreshChanged;
    void trackDisplayCadence();
    bool m_externalInteraction;
    bool m_animationEnabled;
    bool m_continuousRendering = false;
    bool m_renderingSuspended = false;
    // Opt-in CPU stage measurements; disabled in normal rendering.
    bool m_measureFrameStages = false;
    qint64 m_lastFrameStagesNs[5] = {};
    QElapsedTimer m_diagnosticsClock;
    quint64 m_diagnosticsFrames = 0;
    int m_dragIndex;
};

#endif
