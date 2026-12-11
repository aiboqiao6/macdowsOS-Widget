#pragma once
#include "shell/shellsurface.h"
#include "windowmodel.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QPainterPath>
#include <QTransform>
#include <QVariantAnimation>
#include <array>
#include <memory>
class WindowOverview final : public ShellSurface {
  public:
    WindowOverview(WindowModel *, bool stage, std::function<void(const QString &)>);
    ~WindowOverview() override;
    void open(QScreen *screen, const QString &app = {});
    void synchronize();
    void setStageScreen(QScreen *screen);
    void toggleStageDesktop();
    void setStageDock(QWidget *dock) { m_stageDock = dock; }
    void updateStageDropPreview(quintptr id, QPoint pointer);
    bool acceptStageDrop(quintptr id, QPoint pointer, int horizontalMovement, const QRect &originalBounds = {});
    DesktopWindowMotion::StagePreviewSlices stageStripTarget(quintptr id, quintptr selected);

  protected:
    void paintOverlay(QPainter &) override;
    void hideEvent(QHideEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    bool event(QEvent *) override;
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;
    QRegion popupInkFootprint() const override;

  private:
    friend class WidgetRegression;
    static constexpr int stagePreviewSliceCount = 12;
    struct PreviewSlice {
        quintptr thumbnail = 0;
        QRect source, destination;
    };
    struct StagePreview {
        quintptr id = 0;
        quint32 process = 0;
        QSize sourceSize, layoutSize;
        QImage icon;
        bool sourceSizeDirty = true;
        std::array<PreviewSlice, stagePreviewSliceCount> slices;
        void release();
    };
    struct StageRowLayout {
        int capacity;
        qreal height, gap;
    };
    struct StagePreviewLayout {
        QRectF frame;
        QTransform projection;
    };
    struct Entry {
        DesktopWindow window;
        QRectF tile, preview;
        quintptr thumbnail = 0;
        StagePreview front;
        QVector<StagePreview> behind;
        QVector<QImage> appIcons;
        qreal scale = 1., scaleFrom = 1., scaleTo = 1.;
        qreal scaleVelocity = 0., scaleFromVelocity = 0.;
        qreal rowOffset = 0., rowFrom = 0.;
    };
    void releaseThumbnails();
    void updateThumbnails();
    std::array<PreviewSlice, stagePreviewSliceCount> stagePreviewSlices(
        const StagePreviewLayout &layout, QSize sourceSize, const QTransform &motion) const;
    DesktopWindowMotion::StagePreviewSlices stageMotionSlices(
        const std::array<PreviewSlice, stagePreviewSliceCount> &slices) const;
    void updateStageThumbnails();
    void updateStageThumbnail(StagePreview &preview, const Entry &entry, int depth,
                              const QTransform &motion);
    static StageRowLayout stageRowLayout(int availableHeight);
    void setStageEntryGeometry(Entry &entry, const StageRowLayout &rows, int index, int count,
                               int minimizedCount) const;
    QVector<QVector<DesktopWindow>> stageVisibleGroups(std::optional<quintptr> incoming = std::nullopt) const;
    static qreal stagePerspectiveDistance(QSize displaySize);
    static StagePreviewLayout stagePreviewLayout(const QRectF &frame, const QSize &sourceSize,
                                                 qreal preferredHeight, qreal displayHeight, int depth,
                                                 qreal perspectiveDistance);
    StagePreviewLayout stagePreviewLayout(const Entry &entry, const StagePreview &preview, int depth,
                                          bool settled = false) const;
    QRectF stagePileFrame(const Entry &entry, int depth) const;
    WindowModel *m_model;
    std::function<void(const QString &)> m_action;
    bool m_stage = false;
    QString m_filter;
    QVector<Entry> m_entries;
    static QRect overviewGeometry(QScreen *screen);
    QPointer<QScreen> m_stageScreen, m_overviewScreen;
    QPointer<QWidget> m_stageDock;
    class StageBadgeLayer;
    std::unique_ptr<StageBadgeLayer> m_stageBadges;
    std::unique_ptr<QWidget> m_stageDrag;
    std::unique_ptr<StageBadgeLayer> m_stageDragBadges;
    QVariantAnimation m_stageDragReturn, m_stageDropAnimation;
    quintptr m_stageDropWindow = 0;
    qreal m_stageDropProgress = 0.;
    QRectF m_stageDropFrame;
    QImage m_stageDragIcon;
    QPoint m_stageDragGrip;
    quintptr m_draggedStageWindow = 0;
    quintptr m_stageDropRow = 0;
    quintptr m_stageDragLanding = 0;
    QRect m_stageDragReturnFrom;
    QElapsedTimer m_stageCycleClock;
    QVector<quintptr> m_stageCycle;
    quintptr m_lastStageCycleWindow = 0;
    QTimer m_stageEdge, m_stageExitHandoff;
    QSet<WId> m_stageExitSources;
    QElapsedTimer m_stageEdgeEnter, m_stageSelection;
    QVariantAnimation m_stageVisibility, m_stageFeedback, m_stageProjectionAnimation, m_stageRows;
    QRect m_stageBounds;
    bool m_stageRequested = false;
    bool m_stageRevealedAtEdge = false;
    bool m_stageRight = false;
    bool m_stageFlattened = false;
    bool m_stagePresentationPending = false;
    qreal m_stageProgress = 0., m_stageVelocity = 0.;
    DesktopWindowMotion::StageSpringSample m_stageVisibilityStart{};
    DesktopWindowMotion::StageSpringSample m_stageProjection{}, m_stageProjectionStart{};
    QPoint m_stagePress;
    quintptr m_pressedStageWindow = 0;
    quintptr m_stageRestoreSource = 0;
    void updateStageVisibility();
    void updateStageVisibilityAt(QPoint pointer);
    static bool stageMouseAtEdge(QRect display, const QList<QRect> &neighbors, QPoint pointer, bool right);
    QRect stageBounds(QScreen *screen) const;
    bool stageDockIsOn(QScreen *screen) const;
    bool stageUsesRightEdge(QScreen *screen) const;
    QString stageDisplay() const;
    bool stageOccluded(QScreen *screen, const QRect &strip) const;
    void setStageFlattened(bool flattened);
    QPainterPath stageDropOutline() const;
    void updateStageBadges();
    void updateStageDragBadge();
    void finishStageDrag();
    QRect stageDragLandingBounds() const;
    void animateStageDragTo(quintptr landing);
    bool stagePreviewInMotion(quintptr id) const;
    void updateStagePresentation(bool deferNativeUpdate = false);
    void commitStagePresentation();
    void retargetStageFeedback();
    void activateEntry(quintptr id);
    bool activateStageWindow(quintptr selected, const Entry &entry, const QRect &restoreBounds = {});
    QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> stageExitTargets(quintptr selected) const;
    QTransform stageTileTransform(const Entry &entry) const;
    qreal stageOffset() const;
    bool stageSelectionLocked() const;
    void animateStageVisibility(bool visible);
};
