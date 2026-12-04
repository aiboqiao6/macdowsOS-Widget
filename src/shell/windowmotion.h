#pragma once
#include <QList>
#include <QRect>
#include <QSet>
#include <functional>
#include <QtGui/qwindowdefs.h>
namespace DesktopWindowMotion {
inline constexpr int Genie = 3;

struct GenieRow {
    qreal y;
    qreal left;
    qreal right;
};

// The positive y axis points towards the Dock in both rectangles.
QList<GenieRow> genieMesh(const QRectF &source, const QRectF &target, qreal progress);
void primeGenieSource(WId source, const QRect &visibleBounds);
bool minimize(WId source, const QRect &target, int style, int dockPosition = 0);
bool animateNativeMinimize(WId source, const QRect &lastNativeBounds, const QRect &target,
                           int style, int dockPosition, const QRect &lastVisibleFrame = {});
bool restoreFromDock(WId source, const QRect &lastNativeBounds, const QRect &dockItem,
                     int dockPosition, std::function<void()> restore, const QRect &lastVisibleFrame = {});
bool dockTransitionVisible(WId source, bool minimizingOnly = false);
struct StagePreviewSlice {
    QRectF source;
    QRectF destination;
};
using StagePreviewSlices = QList<StagePreviewSlice>;
inline constexpr int stageSpringSettlingMs = 600;
struct StageSpringSample {
    qreal position;
    qreal velocity;
};
StageSpringSample stageSpringSample(qreal elapsedMs, qreal from, qreal target, qreal initialVelocity);
int stageSwitchInputBlockMs();
qreal stageRestoreProgress(qreal elapsed);
StagePreviewSlice stageRestoreSlice(const StagePreviewSlice &preview, QSize sourceSize,
                                   const QRect &window, int index, int count, qreal progress);
bool restoreFromStage(WId source, const QRect &lastNativeBounds, const QList<StagePreviewSlice> &preview,
                      std::function<void()> restore);
bool stageRestorePreviewVisible(WId source);
void cancelStageRestores(WId completingSource = 0);
bool minimizeToStage(WId source, const StagePreviewSlices &target);
bool setStageWindowMinimized(WId source, bool minimized, const QRect &restoreBounds = {});
bool stageNativeRestorePending(WId source);
QSet<WId> stageExitPreviewSources();
void cancelStageExit(WId source);
bool isNativeMinimizeAttached(WId source);
void setNativeMinimizeWindows(std::function<bool(WId)> callback, const QSet<WId> &windows = {});
void cancelAll();
} // namespace DesktopWindowMotion
