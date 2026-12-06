#pragma once

#include <QImage>
#include <QElapsedTimer>
#include <QRect>
#include <QRegion>
#include <QtGui/qwindowdefs.h>
#include <algorithm>
#include <chrono>
#include <functional>

class QObject;

namespace DesktopCapture {
struct Frame {
    QImage image;
    QRegion valid; // 物理像素坐标；不包含目标上方的窗口。
    QRect area;
    quint64 scene = 0; // 下层外部窗口的身份、次序与几何位置。
    WId target = 0;
    qreal scale = 1;
    QRect targetBounds; // 捕获时的物理坐标。
    bool validated = false; // 交付前已在界面线程验证。
    quint64 topology = 0; // WGC 捕获源身份与次序，不包含位置。
    bool targetMayMove = false; // 完整重建 area 后允许目标平移，仍验证尺寸、层级及遮挡。
};
// 接口几何使用 Qt 桌面逻辑坐标；捕获在单线程池执行，仅向仍存活的界面对象回调。
// latestOnly 仅合并同一接收对象与目标尚未执行的请求；被合并的请求仍以空帧完成以释放背压计数。
// targetMayMove 完整重建 area，并允许目标在捕获期间平移；调用者按最新窗口位置裁剪。
void request(const QRect& area, qreal pixelScale, WId target, QObject* context,
             std::function<void(Frame)> completed, int priority = 0, bool latestOnly = false,
             bool targetMayMove = false);
// Read only the window surface. Bounds are in native pixels.
void requestWindowImage(WId source, const QRect &visibleBounds, QObject *context,
                        std::function<void(QImage)> completed);
Frame grab(const QRect& area, qreal pixelScale, WId target = 0);
// Read the visible desktop before the new glass window enters the stack.
QImage grabVisibleBackdrop(const QRect& area, qreal pixelScale);
bool validate(Frame& frame);
// 最后一个玻璃窗口销毁后释放持续捕获会话，也供独立测试清理使用。
void resetWorkerStreams();
// Notify only for changed capture sources intersecting the context's last request.
// An empty callback removes the listener; delivery stays on the UI thread.
void setFrameListener(QObject* context, std::function<void()> ready);
#ifdef QT_TESTLIB_LIB
// Read-only request observation for isolated performance/lifecycle regressions.
// This seam is absent from the production build.
void observeRequestsForTest(QObject* lifetime, std::function<void(QObject*)> observer);
struct TimingForTest {
    qint64 prepareNs = 0, queueNs = 0, workerNs = 0, workerCpuNs = 0;
    qint64 snapshotNs = 0, reconstructionNs = 0, scaleNs = 0, readbackNs = 0;
    qint64 deliveryNs = 0, validationNs = 0;
    int readbacks = 0, sourceBitmapCreates = 0, targetBitmapCreates = 0, bitmapReuses = 0;
};
void observeTimingsForTest(QObject* lifetime,
                          std::function<void(QObject*, const TimingForTest&)> observer);
#endif

// When notifications are available, polling only has to recover lost frames
// and topology changes. Keep the display cadence while pixels are changing.
class Cadence {
public:
    void changed() { activity.start(); }
    std::chrono::nanoseconds interval(std::chrono::nanoseconds display, bool notifications) const {
        using namespace std::chrono_literals;
        return notifications && activity.isValid() && activity.hasExpired(450)
            ? std::max(display, std::chrono::nanoseconds(125ms)) : display;
    }
private:
    QElapsedTimer activity;
};

// 只缓存验证过的外部像素；玻璃合成结果不得写回此缓存，以免产生反馈。
class Cache {
public:
    QImage merge(Frame frame, const std::function<QImage()>& uncovered = {});
    // A caller with a wallpaper fallback can reuse a validated partial capture.
    bool current(bool allowPartial) const;
    void clear();
private:
    QImage image;
    QRect area;
    quint64 scene = 0;
    quint64 topology = 0;
    WId target = 0;
    qreal scale = 1;
    QRegion coverage, recentlyCovered;
    QElapsedTimer assemblyClock, coverageClock;
};
}
