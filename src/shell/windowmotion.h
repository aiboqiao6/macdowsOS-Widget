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
bool minimize(WId source, const QRect &target, int style, int dockPosition = 0);
bool animateNativeMinimize(WId source, const QRect &lastNativeBounds, const QRect &target,
                           int style, int dockPosition);
bool restoreFromDock(WId source, const QRect &lastNativeBounds, const QRect &dockItem,
                     int dockPosition, std::function<void()> restore);
bool isNativeMinimizeAttached(WId source);
void setNativeMinimizeWindows(std::function<bool(WId)> callback, const QSet<WId> &windows = {});
void cancelAll(bool completeRestores = false);
} // namespace DesktopWindowMotion
