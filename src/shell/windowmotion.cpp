#include "windowmotion.h"
#include "dockminimizeprotocol.h"
#include "shellmotion.h"
#include "rendering/nativewindows.h"
#include <QApplication>
#include <QHash>
#include <QSet>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPolygonF>
#include <QScreen>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif
namespace {
constexpr qreal kPi = 3.14159265358979323846;

qreal halfCosine(qreal value) {
    return (1.0 - std::cos(kPi * qBound(0.0, value, 1.0))) * 0.5;
}

qreal geniePhaseLength(qreal distance) {
    return std::floor(std::log1p(distance * 0.5));
}

using DesktopWindowMotion::GenieRow;

template<class Sample>
void subdivideGenieRows(QList<GenieRow> &mesh, const GenieRow &start, const GenieRow &end,
                        const Sample &rowAt, int &visited) {
    const qreal span = end.y - start.y;
    if (++visited > 64 || span < 8.0)
        return;

    const GenieRow middle = rowAt((start.y + end.y) * 0.5);
    if (span < 128.0 && qAbs(middle.left - (start.left + end.left) * 0.5) < 0.6
                     && qAbs(middle.right - (start.right + end.right) * 0.5) < 0.6)
        return;

    subdivideGenieRows(mesh, start, middle, rowAt, visited);
    mesh.append(middle);
    subdivideGenieRows(mesh, middle, end, rowAt, visited);
}
}

QList<DesktopWindowMotion::GenieRow> DesktopWindowMotion::genieMesh(
    const QRectF &source, const QRectF &target, qreal progress) {
    if (source.isEmpty() || target.isEmpty())
        return {};
    const auto rectangleRows = [](const QRectF &rect) -> QList<GenieRow> {
        return {{rect.top(), rect.left(), rect.right()}, {rect.bottom(), rect.left(), rect.right()}};
    };
    if (progress <= 0.0)
        return rectangleRows(source);
    if (progress >= 1.0)
        return rectangleRows(target);

    const qreal leftDelta = target.left() - source.left();
    const qreal rightDelta = target.right() - source.right();
    const qreal gap = target.top() - source.bottom();
    const qreal overlap = qMin(gap, 0.0);
    const qreal travel = qMax(gap, 0.0) + source.height();
    const qreal crossDistance = qMax((qAbs(leftDelta) + qAbs(rightDelta)) / 8.0, 2.0 * qAbs(overlap));
    const qreal transverse = geniePhaseLength(crossDistance);
    const qreal longitudinal = geniePhaseLength(travel);
    // The native phase durations share a factor of 50, which cancels in these ratios.
    const qreal intersection = longitudinal *
        std::acos(qBound(-1.0, 1.0 - 2.0 * qMax(gap, 0.0) / travel, 1.0)) / kPi;
    const qreal delay = qMax(0.0, transverse - intersection);
    const qreal time = progress * (longitudinal + delay);
    const qreal crossLength = qMax(transverse, intersection);
    const qreal cross = crossLength > 0.0 ? halfCosine(time / crossLength) : halfCosine(progress);
    const qreal along = longitudinal > 0.0 ? halfCosine((time - delay) / longitudinal) : halfCosine(progress);

    const qreal origin = source.top() + overlap * cross;
    const qreal advance = travel * along;
    const qreal firstY = origin + advance;
    const qreal farEdge = firstY + source.height();
    const qreal curveEnd = along > 0.0 ? qMin(farEdge, target.top()) : farEdge;
    const qreal sampleTravel = qMax(1.0, std::floor(travel));
    const auto rowAt = [&](qreal y) -> GenieRow {
        const qreal amount = cross * halfCosine((y - origin) / sampleTravel);
        return {y, source.left() + amount * leftDelta, source.right() + amount * rightDelta};
    };

    QList<GenieRow> mesh;
    mesh.reserve(16);
    const GenieRow first = rowAt(firstY);
    mesh.append(first);
    if (curveEnd > firstY) {
        const GenieRow last = rowAt(curveEnd);
        int visited = 0;
        subdivideGenieRows(mesh, first, last, rowAt, visited);
        mesh.append(last);
    }
    if (advance > qMax(gap, 0.0)) {
        const qreal lastY = qMin(farEdge, target.bottom());
        if (lastY > mesh.back().y)
            mesh.append({lastY, source.left() + cross * leftDelta, source.right() + cross * rightDelta});
    }

    return mesh.size() > 1 ? mesh : rectangleRows(target);
}

namespace {
#ifdef Q_OS_WIN
QRectF genieThumbnailStrip(const QList<GenieRow> &mesh, qreal upper, qreal lower) {
    const qreal height = mesh.back().y - mesh.front().y;
    const qreal top = mesh.front().y + upper * height;
    const qreal bottom = mesh.front().y + lower * height;
    const qreal middle = (top + bottom) * 0.5;
    const auto next = std::upper_bound(mesh.cbegin() + 1, mesh.cend() - 1, middle,
        [](qreal y, const GenieRow &row) { return y < row.y; });
    const auto previous = next - 1;
    const qreal fraction = (middle - previous->y) / (next->y - previous->y);
    const qreal left = previous->left + fraction * (next->left - previous->left);
    const qreal right = previous->right + fraction * (next->right - previous->right);
    return QRectF(left, top, right - left, bottom - top);
}

class MinimizeFrame final : public QWidget {
  public:
    MinimizeFrame(HWND source, QRect from, QRect to, int style, int dockPosition, QImage frame)
        : QWidget(nullptr), m_source(source), m_from(from), m_to(to), m_style(style) {
        m_sourceThread = GetWindowThreadProcessId(m_source, &m_sourceProcess);
        m_restoreHandoff.setInterval(16);
        connect(&m_restoreHandoff, &QTimer::timeout, this, [this] {
            if (!sourceIsCurrent() || !IsIconic(m_source))
                deleteLater();
        });
        const int rotation = dockPosition == 1 ? -90 : dockPosition == 2 ? 90 : 0;
        m_towardsDock.rotate(rotation);
        if (style == DesktopWindowMotion::Genie &&
            m_towardsDock.mapRect(QRectF(to)).bottom() <= m_towardsDock.mapRect(QRectF(from)).top())
            m_towardsDock.rotate(180);
        m_fromDock = m_towardsDock.inverted();
        if (!frame.isNull())
            m_frame = m_towardsDock.isIdentity() ? std::move(frame) : frame.transformed(m_towardsDock);
        setObjectName("desktopMinimizeFrame");
        setProperty("windowTransitionsExcluded", true);
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                       Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus |
                       Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
        const int inset = qRound(ShellAppearance::number("motion.minimizeFrameInset"));
        QRect overlay = from.united(to);
        if (style == DesktopWindowMotion::Genie) {
            const QRectF source = m_towardsDock.mapRect(QRectF(from));
            const QRectF target = m_towardsDock.mapRect(QRectF(to));
            QRectF bounds = source.united(target);
            // Overlap can briefly move the leading edge back as the funnel narrows.
            bounds.setTop(qMin(bounds.top(), source.top() + qMin(0.0, target.top() - source.bottom())));
            overlay = m_fromDock.mapRect(bounds).toAlignedRect();
        }
        setGeometry(overlay.adjusted(-inset, -inset, inset, inset));
        m_genieFrom = m_towardsDock.mapRect(QRectF(m_from.translated(-geometry().topLeft())));
        m_genieTo = m_towardsDock.mapRect(QRectF(m_to.translated(-geometry().topLeft())));
        m_id = winId();
        NativeWindows::registerGlassWindow(m_id);
        m_animation.setDuration(ShellMotion::duration(style == DesktopWindowMotion::Genie ? "motion.genieMs" : "motion.minimizeMs"));
        m_animation.setStartValue(0.);
        m_animation.setEndValue(1.);
        // Dock passes linear elapsed progress to the Genie geometry, which applies its own easing.
        m_animation.setEasingCurve(style == DesktopWindowMotion::Genie
            ? QEasingCurve(QEasingCurve::Linear) : ShellMotion::curve("standard"));
        connect(&m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) {
                    m_progress = v.toReal();
                    if (m_frame.isNull())
                        updateThumbnail(m_progress);
                    else
                        update();
                });
        connect(&m_animation, &QVariantAnimation::finished, this, [this] {
            if (m_restore) {
                const QPointer<MinimizeFrame> self(this);
                restoreNow();
                if (!self)
                    return;
                if (sourceIsCurrent() && IsIconic(m_source)) {
                    m_restoreHandoff.start();
                    QTimer::singleShot(1000, this, &QObject::deleteLater);
                    return;
                }
            }
            deleteLater();
        });
    }
    ~MinimizeFrame() override {
        for (const auto thumbnail : m_thumbnails)
            DwmUnregisterThumbnail(thumbnail);
        NativeWindows::unregisterGlassWindow(m_id);
    }
    HWND source() const { return m_source; }
    bool isRestoring() const { return m_animation.direction() == QAbstractAnimation::Backward; }

    void prepareRestore(std::function<void()> restore) {
        m_restore = std::move(restore);
        m_animation.setDirection(QAbstractAnimation::Backward);
    }

    bool reverse(const std::function<void()> &restore) {
        if (!sourceIsCurrent() || m_style != DesktopWindowMotion::Genie)
            return false;
        if (m_restoreHandoff.isActive())
            return true;
        if (m_animation.state() != QAbstractAnimation::Running)
            return false;
        prepareRestore(restore);
        return true;
    }

    void restoreNow() {
        if (auto restore = std::exchange(m_restore, {}); restore && sourceIsCurrent())
            restore();
    }

    bool start(bool requestMinimize) {
        m_progress = isRestoring() ? 1.0 : 0.0;
        if (m_frame.isNull()) {
            if (!registerThumbnail()) {
                qWarning("Cannot register the minimize animation thumbnail");
                return false;
            }
            if (m_style == DesktopWindowMotion::Genie)
                registerGenieStrips();
            if (!updateThumbnail(m_progress, true)) {
                qWarning("Cannot initialize the minimize animation thumbnail");
                return false;
            }
        }
        show();
        // The transition policy is write-only. Preserve the source's policy
        // rather than pretending it can be queried and restored.
        if (requestMinimize)
            ShowWindowAsync(m_source, SW_MINIMIZE);
        m_animation.start();
        return true;
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        if (m_frame.isNull())
            return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(opacity(m_progress));

        const auto mesh = DesktopWindowMotion::genieMesh(m_genieFrom, m_genieTo, m_progress);
        if (mesh.size() < 2)
            return;
        const qreal height = mesh.back().y - mesh.front().y;
        for (qsizetype i = 1; i < mesh.size(); ++i) {
            const auto &upper = mesh[i - 1];
            const auto &lower = mesh[i];
            const qreal top = m_frame.height() * ((upper.y - mesh.front().y) / height);
            const qreal bottom = m_frame.height() * ((lower.y - mesh.front().y) / height);
            const QRectF strip(0, top, m_frame.width(), bottom - top);
            const QPolygonF origin = QPolygonF() << strip.topLeft() << strip.topRight()
                << strip.bottomRight() << strip.bottomLeft();
            const QPolygonF target = QPolygonF() << QPointF(upper.left, upper.y) << QPointF(upper.right, upper.y)
                << QPointF(lower.right, lower.y) << QPointF(lower.left, lower.y);
            QTransform warp;
            if (QTransform::quadToQuad(origin, target, warp)) {
                painter.setWorldTransform(warp * m_fromDock);
                painter.drawImage(strip, m_frame, strip);
            }
        }
    }

  private:
    bool sourceIsCurrent() const {
        DWORD process = 0;
        return m_sourceThread && GetWindowThreadProcessId(m_source, &process) == m_sourceThread &&
               process == m_sourceProcess;
    }

    qreal opacity(qreal progress) const {
        if (m_style == DesktopWindowMotion::Genie) {
            const qreal fadeStart = ShellAppearance::number("motion.genieFadeStart");
            return 1 - qBound(0., (progress - fadeStart) / (1 - fadeStart), 1.);
        }
        return 1 - (m_style == 1 ? progress :
                    qPow(progress, ShellAppearance::number("motion.minimizeOpacityPower")));
    }

    int stripCount(int pixels) const {
        const qreal spacing = qMax(1., ShellAppearance::number("motion.genieStripHeight"));
        return qMax(1, qMin(pixels, qCeil(m_genieFrom.height() / spacing)));
    }

    bool registerThumbnail() {
        HTHUMBNAIL thumbnail = nullptr;
        if (FAILED(DwmRegisterThumbnail(reinterpret_cast<HWND>(m_id), m_source, &thumbnail)))
            return false;
        m_thumbnails.append(thumbnail);
        return true;
    }

    void registerGenieStrips() {
        // Native events can arrive after minimization. Crop DWM's retained window
        // surface into strips so the effect does not depend on reading the screen.
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnails.front(), &size)) ||
            size.cx <= 0 || size.cy <= 0)
            return;
        m_thumbnailSource = m_towardsDock.mapRect(QRectF(0, 0, size.cx, size.cy));
        const int maxStrips = qMax(1, qRound(ShellAppearance::number("motion.genieThumbnailStrips")));
        const int count = qMin(maxStrips, stripCount(qRound(m_thumbnailSource.height())));
        while (m_thumbnails.size() < count)
            if (!registerThumbnail()) {
                while (m_thumbnails.size() > 1)
                    DwmUnregisterThumbnail(m_thumbnails.takeLast());
                return;
            }
    }

    bool updateThumbnail(qreal progress, bool initializeCrop = false) {
        if (!sourceIsCurrent()) {
            deleteLater();
            return false;
        }
        const qreal scale = devicePixelRatioF();
        const auto nativeRect = [](const QRectF &rect) -> RECT {
            return {qRound(rect.left()), qRound(rect.top()), qRound(rect.right()), qRound(rect.bottom())};
        };
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY |
                             DWM_TNP_SOURCECLIENTAREAONLY;
        properties.opacity = BYTE(qBound(0, qRound(255 * opacity(progress)), 255));

        const int count = int(m_thumbnails.size());
        const auto mesh = m_style == DesktopWindowMotion::Genie
            ? DesktopWindowMotion::genieMesh(m_genieFrom, m_genieTo, progress) : QList<GenieRow>();
        bool updated = true;
        for (int row = 0; row < count; ++row) {
            QRectF rect;
            if (mesh.size() > 1) {
                const qreal upper = qreal(row) / count;
                const qreal lower = qreal(row + 1) / count;
                if (count > 1 && initializeCrop) {
                    const qreal height = m_thumbnailSource.height();
                    properties.dwFlags |= DWM_TNP_RECTSOURCE;
                    properties.rcSource = nativeRect(m_fromDock.mapRect(
                        QRectF(m_thumbnailSource.left(), m_thumbnailSource.top() + upper * height,
                               m_thumbnailSource.width(), (lower - upper) * height)));
                }
                rect = m_fromDock.mapRect(genieThumbnailStrip(mesh, upper, lower));
            } else {
                rect = m_from;
                if (m_style != 1)
                    rect = QRectF(m_from.topLeft() + (m_to.topLeft() - m_from.topLeft()) * progress,
                                  m_from.size() + (m_to.size() - m_from.size()) * progress);
                rect.translate(-geometry().topLeft());
            }
            properties.rcDestination = nativeRect(QRectF(rect.topLeft() * scale, rect.size() * scale));
            properties.fVisible = properties.rcDestination.right > properties.rcDestination.left &&
                                  properties.rcDestination.bottom > properties.rcDestination.top;
            updated &= SUCCEEDED(DwmUpdateThumbnailProperties(m_thumbnails[row], &properties));
        }
        return updated;
    }
    HWND m_source;
    DWORD m_sourceThread = 0, m_sourceProcess = 0;
    std::function<void()> m_restore;
    QTimer m_restoreHandoff;
    QVector<HTHUMBNAIL> m_thumbnails;
    QRectF m_thumbnailSource, m_genieFrom, m_genieTo;
    WId m_id = 0;
    QRect m_from, m_to;
    int m_style;
    QVariantAnimation m_animation;
    QTransform m_towardsDock, m_fromDock;
    QImage m_frame;
    qreal m_progress = 0;
};
QVector<QPointer<MinimizeFrame>> &frames() {
    static QVector<QPointer<MinimizeFrame>> f;
    return f;
}
class NativeMinimizeTakeover {
public:
    using Handler = std::function<bool(WId)>;
    ~NativeMinimizeTakeover() { stop(); }

    void update(Handler handler, const QSet<WId> &windows) {
        if (!handler) {
            stop();
            return;
        }
        if (!m_receiver && !start())
            return;
        m_handler = std::move(handler);

        for (const auto window : m_windows.keys()) {
            const DWORD thread = GetWindowThreadProcessId(window, nullptr);
            if (!windows.contains(reinterpret_cast<WId>(window)) || !thread ||
                thread != m_windows.value(window) ||
                GetPropW(window, DockMinimizeHook::receiverProperty) != m_receiver)
                detach(window);
        }
        for (WId id : windows) {
            const auto window = reinterpret_cast<HWND>(id);
            const auto previous = static_cast<HWND>(GetPropW(window, DockMinimizeHook::receiverProperty));
            if (m_windows.contains(window) || (previous && IsWindow(previous)))
                continue;
            const DWORD thread = GetWindowThreadProcessId(window, nullptr);
            if (!thread)
                continue;
            if (!m_hooks.contains(thread)) {
                const auto hook = SetWindowsHookExW(WH_CBT, m_procedure, m_module, thread);
                if (!hook)
                    continue;
                m_hooks.insert(thread, hook);
            }
            if (SetPropW(window, DockMinimizeHook::receiverProperty, m_receiver))
                m_windows.insert(window, thread);
        }
        QSet<DWORD> activeThreads;
        for (const DWORD thread : std::as_const(m_windows))
            activeThreads.insert(thread);
        for (const DWORD thread : m_hooks.keys())
            if (!activeThreads.contains(thread))
                UnhookWindowsHookEx(m_hooks.take(thread));
    }

private:
    bool start() {
        const auto file = QCoreApplication::applicationDirPath() + "/macdowsDockMinimizeHook.dll";
        m_module = LoadLibraryExW(reinterpret_cast<LPCWSTR>(file.utf16()), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m_module) {
            qWarning("Cannot load the minimize hook (Windows error %lu)", GetLastError());
            return false;
        }

        m_procedure = reinterpret_cast<HOOKPROC>(GetProcAddress(m_module, "DockMinimize"));
        m_message = RegisterWindowMessageW(DockMinimizeHook::requestMessage);
        WNDCLASSW type{};
        type.lpfnWndProc = dispatch;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"macdowsOS.Dock.Minimize.Broker";
        if (!m_procedure || !m_message ||
            (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)) {
            stop();
            return false;
        }
        m_receiver = CreateWindowExW(0, type.lpszClassName, nullptr, 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, type.hInstance, this);
        if (!m_receiver)
            stop();
        return m_receiver != nullptr;
    }

    void detach(HWND window) {
        m_windows.remove(window);
        if (GetPropW(window, DockMinimizeHook::receiverProperty) == m_receiver)
            RemovePropW(window, DockMinimizeHook::receiverProperty);
    }

    void stop() {
        m_handler = {};
        for (const auto window : m_windows.keys())
            detach(window);
        for (const auto hook : std::as_const(m_hooks))
            UnhookWindowsHookEx(hook);
        m_hooks.clear();
        if (m_receiver) {
            DestroyWindow(m_receiver);
            m_receiver = nullptr;
        }
        if (m_module) {
            FreeLibrary(m_module);
            m_module = nullptr;
        }
    }

    static LRESULT CALLBACK dispatch(HWND receiver, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(receiver, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        const auto self = reinterpret_cast<NativeMinimizeTakeover *>(GetWindowLongPtrW(receiver, GWLP_USERDATA));
        if (self && message == self->m_message && self->m_handler) {
            const auto source = reinterpret_cast<HWND>(wParam);
            if (!self->m_windows.contains(source) ||
                GetPropW(source, DockMinimizeHook::receiverProperty) != receiver)
                return 0;
            return self->m_handler(reinterpret_cast<WId>(source));
        }
        return DefWindowProcW(receiver, message, wParam, lParam);
    }

    HMODULE m_module = nullptr;
    HOOKPROC m_procedure = nullptr;
    HWND m_receiver = nullptr;
    UINT m_message = 0;
    Handler m_handler;
    QHash<HWND, DWORD> m_windows;
    QHash<DWORD, HHOOK> m_hooks;
};
#endif
bool startWindowMotion(WId id, const QRect &target, int style, int dockPosition,
                       bool requestMinimize, const QRect &lastNativeBounds = {},
                       std::function<void()> restore = {}) {
#ifdef Q_OS_WIN
    if (!ShellMotion::duration(style == DesktopWindowMotion::Genie ? "motion.genieMs" : "motion.minimizeMs"))
        return false;
    const HWND source = reinterpret_cast<HWND>(id);
    if (!IsWindow(source))
        return false;
    const bool iconic = IsIconic(source);
    if (requestMinimize && iconic)
        return false;

    auto &list = frames();
    for (const auto &frame : std::as_const(list)) {
        if (!frame || frame->source() != source)
            continue;
        if (restore && frame->reverse(restore))
            return true;
        if (!restore && !requestMinimize && !frame->isRestoring())
            return true;
    }
    if (restore && (!iconic || target.isEmpty()))
        return false;

    RECT rc{};
    if (!iconic) {
        if (!GetWindowRect(source, &rc))
            return false;
    } else if (!lastNativeBounds.isEmpty()) {
        rc = {lastNativeBounds.left(), lastNativeBounds.top(),
              lastNativeBounds.right() + 1, lastNativeBounds.bottom() + 1};
    } else if (restore) {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetWindowPlacement(source, &placement) ||
            !GetMonitorInfoW(MonitorFromWindow(source, MONITOR_DEFAULTTONULL), &monitor))
            return false;
        rc = placement.rcNormalPosition;
        if (!(GetWindowLongPtrW(source, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
            OffsetRect(&rc, monitor.rcWork.left - monitor.rcMonitor.left,
                       monitor.rcWork.top - monitor.rcMonitor.top);
    } else {
        return false;
    }
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (rc.right <= rc.left || rc.bottom <= rc.top ||
        !GetMonitorInfoW(MonitorFromRect(&rc, restore ? MONITOR_DEFAULTTONULL : MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    QScreen *screen = QGuiApplication::primaryScreen();
    for (auto *s : QGuiApplication::screens())
        if (s->name() == QString::fromWCharArray(mi.szDevice))
            screen = s;
    if (!screen)
        return false;
    const qreal dpr = screen->devicePixelRatio();
    QRect from(screen->geometry().topLeft() + QPoint(qRound((rc.left - mi.rcMonitor.left) / dpr),
                                                     qRound((rc.top - mi.rcMonitor.top) / dpr)),
               QSize(qRound((rc.right - rc.left) / dpr), qRound((rc.bottom - rc.top) / dpr)));
    QRect to = target;
    if (to.isEmpty()) {
        const QSize extent(qRound(ShellAppearance::number("motion.minimizeTargetWidth")),
                           qRound(ShellAppearance::number("motion.minimizeTargetHeight")));
        to = QRect(QPoint(screen->availableGeometry().center().x() - extent.width() / 2,
                          screen->availableGeometry().bottom() - extent.height()), extent);
    }
    for (int i = list.size() - 1; i >= 0; --i)
        if (!list[i] || list[i]->source() == source)
            delete list.takeAt(i);
    if (list.size() >= 4) {
        const auto oldest = list.takeFirst();
        if (oldest) {
            oldest->restoreNow();
            delete oldest;
        }
    }
    QImage snapshot;
    if (requestMinimize && style == DesktopWindowMotion::Genie && !target.isEmpty() && !IsIconic(source)
        && GetForegroundWindow() == source) {
        // Capture before minimizing. Use the live thumbnail path when the target
        // is missing or Windows cannot provide a frame for this window.
        snapshot = screen->grabWindow(id).toImage();
    }
    auto *frame = new MinimizeFrame(source, from, to, style, dockPosition, std::move(snapshot));
    if (restore)
        frame->prepareRestore(std::move(restore));
    if (!frame->start(requestMinimize)) {
        delete frame;
        return false;
    }
    list.append(frame);
    return true;
#else
    Q_UNUSED(id);
    Q_UNUSED(target);
    Q_UNUSED(style);
    Q_UNUSED(dockPosition);
    Q_UNUSED(requestMinimize);
    Q_UNUSED(lastNativeBounds);
    Q_UNUSED(restore);
    return false;
#endif
}
} // namespace

bool DesktopWindowMotion::minimize(WId id, const QRect &target, int style, int dockPosition) {
    return startWindowMotion(id, target, style, dockPosition, true);
}

bool DesktopWindowMotion::animateNativeMinimize(WId id, const QRect &lastNativeBounds, const QRect &target,
                                                int style, int dockPosition) {
    return startWindowMotion(id, target, style, dockPosition, false, lastNativeBounds);
}

bool DesktopWindowMotion::restoreFromDock(WId id, const QRect &lastNativeBounds, const QRect &dockItem,
                                          int dockPosition, std::function<void()> restore) {
    return startWindowMotion(id, dockItem, Genie, dockPosition, false, lastNativeBounds, std::move(restore));
}

bool DesktopWindowMotion::isNativeMinimizeAttached(WId id) {
#ifdef Q_OS_WIN
    const auto receiver = static_cast<HWND>(GetPropW(reinterpret_cast<HWND>(id),
                                                   DockMinimizeHook::receiverProperty));
    return receiver && IsWindow(receiver);
#else
    Q_UNUSED(id);
    return false;
#endif
}

void DesktopWindowMotion::setNativeMinimizeWindows(std::function<bool(WId)> callback, const QSet<WId> &windows) {
#ifdef Q_OS_WIN
    static NativeMinimizeTakeover takeover;
    takeover.update(std::move(callback), windows);
#else
    Q_UNUSED(callback);
    Q_UNUSED(windows);
#endif
}

void DesktopWindowMotion::cancelAll(bool completeRestores) {
#ifdef Q_OS_WIN
    const auto pending = std::exchange(frames(), {});
    for (const auto &frame : pending) {
        if (!frame)
            continue;
        if (completeRestores)
            frame->restoreNow();
        delete frame;
    }
#else
    Q_UNUSED(completeRestores);
#endif
}
