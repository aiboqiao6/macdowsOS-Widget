#include "desktopcapture.h"
#include <algorithm>
#include <exception>
#include "nativewindows.h"
#include "renderdiagnostics.h"
#include <QPainter>
#include <cstring>

#include <QGuiApplication>
#include <QCache>
#include <QHash>
#include <QPointer>
#include <QRunnable>
#include <QScreen>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QVector>
#include <QtMath>
#include <chrono>
#include <condition_variable>
#include <atomic>
#include <memory>
#include <array>
#include <mutex>

#ifdef Q_OS_WIN
#include <windows.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "windowsapp.lib")
#endif

namespace {
#ifdef QT_TESTLIB_LIB
QPointer<QObject> testRequestObserverLifetime;
std::function<void(QObject*)> testRequestObserver;
QPointer<QObject> testTimingObserverLifetime;
std::function<void(QObject*, const DesktopCapture::TimingForTest&)> testTimingObserver;
thread_local DesktopCapture::TimingForTest* activeTestTiming = nullptr;
qint64 threadCpuNsForTest() {
#ifdef Q_OS_WIN
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
        const auto ticks = [](FILETIME time) {
            return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        };
        return qint64(ticks(kernel) + ticks(user)) * 100;
    }
#endif
    return 0;
}
#endif
void logCaptureFailure(const char *stage, quintptr target = 0, quint32 error = 0) {
    QString details = QString("target=0x%1").arg(target, 0, 16);
#ifdef Q_OS_WIN
    // 记录捕获失败，便于定位无法交付完整桌面帧的原因。
    if (!error && std::current_exception())
        error = quint32(winrt::to_hresult());
    if (error)
        details += QString(" HRESULT=0x%1").arg(error, 8, 16, QLatin1Char('0'));
    if (target) {
        wchar_t name[128]{};
        if (GetClassNameW(reinterpret_cast<HWND>(target), name, int(std::size(name))))
            details += QStringLiteral(" class=") + QString::fromWCharArray(name);
    }
#endif
    RenderDiagnostics::write(QString("capture.failure/%1").arg(stage), details, 1000);
}
// WGC callbacks can outlive event revocation. A shared mailbox serializes posting
// against the worker's destruction and coalesces sources before UI delivery.
struct FrameNotifications final : std::enable_shared_from_this<FrameNotifications> {
    std::mutex mutex;
    QObject *receiver = nullptr;
    std::function<void(const QSet<WId> &)> ready;
    QSet<WId> sources;
    bool queued = false;
    std::atomic_bool enabled{false};
    void notify(WId source) {
        if (!enabled.load(std::memory_order_relaxed))
            return;
        std::lock_guard<std::mutex> lock(mutex);
        if (!receiver)
            return;
        sources.insert(source);
        if (queued)
            return;
        queued = true;
        QMetaObject::invokeMethod(
            receiver,
            [mailbox = shared_from_this()] {
                QSet<WId> changed;
                std::function<void(const QSet<WId> &)> callback;
                {
                    std::lock_guard<std::mutex> lock(mailbox->mutex);
                    mailbox->queued = false;
                    changed.swap(mailbox->sources);
                    callback = mailbox->ready;
                }
                if (callback)
                    callback(changed);
            },
            Qt::QueuedConnection);
    }
};

struct CapturePart {
    QRect source;
    QRect destination;
};

#ifdef Q_OS_WIN
class MonitorBounds final : public QObject {
  public:
    explicit MonitorBounds(QObject *parent) : QObject(parent) {
        const auto watch = [this](QScreen *screen) {
            connect(screen, &QScreen::geometryChanged, this, [this]() { dirty = true; });
            dirty = true;
        };
        for (QScreen *screen : QGuiApplication::screens())
            watch(screen);
        connect(qApp, &QGuiApplication::screenAdded, this, watch);
        connect(qApp, &QGuiApplication::screenRemoved, this, [this]() { dirty = true; });
    }
    QRect get(QScreen *screen) {
        if (dirty) {
            bounds.clear();
            EnumDisplayMonitors(
                nullptr, nullptr,
                [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
                    auto *monitors = reinterpret_cast<MonitorBounds *>(data);
                    MONITORINFOEXW info{};
                    info.cbSize = sizeof(info);
                    if (GetMonitorInfoW(monitor, &info))
                        monitors->bounds.insert(QString::fromWCharArray(info.szDevice),
                            QRect(info.rcMonitor.left, info.rcMonitor.top,
                                  info.rcMonitor.right - info.rcMonitor.left,
                                  info.rcMonitor.bottom - info.rcMonitor.top));
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(this));
            dirty = false;
        }
        return bounds.value(screen->name());
    }

  private:
    bool dirty = true;
    QHash<QString, QRect> bounds;
};
#endif

QVector<CapturePart> captureParts(const QRect &area, qreal scale) {
    QVector<CapturePart> parts;
    for (QScreen *screen : QGuiApplication::screens()) {
        const QRect display = screen->geometry();
        const QRect intersection = area.intersected(display);
        if (intersection.isEmpty())
            continue;
        const qreal dpr = screen->devicePixelRatio();
        QRect nativeDisplay(display.topLeft(), (QSizeF(display.size()) * dpr).toSize());
#ifdef Q_OS_WIN
        static QPointer<MonitorBounds> monitors;
        if (!monitors)
            monitors = new MonitorBounds(qApp);
        const QRect physical = monitors->get(screen);
        if (!physical.isEmpty())
            nativeDisplay = physical;
#endif
        const auto scaledEdges = [](const QRect &rect, QPoint origin, qreal factor) {
            const QPoint first = rect.topLeft() - origin;
            const QPoint end = first + QPoint(rect.width(), rect.height());
            return QRect(qRound(first.x() * factor), qRound(first.y() * factor),
                         qRound(end.x() * factor) - qRound(first.x() * factor),
                         qRound(end.y() * factor) - qRound(first.y() * factor));
        };
        // Round both edges in the same display coordinate space. At the far edge
        // the native monitor bounds absorb any rounding of Qt's logical size.
        QRect source = scaledEdges(intersection, display.topLeft(), dpr);
        source.translate(nativeDisplay.topLeft());
        if (intersection.right() == display.right())
            source.setRight(nativeDisplay.right());
        if (intersection.bottom() == display.bottom())
            source.setBottom(nativeDisplay.bottom());
        source = source.intersected(nativeDisplay);
        const QRect destination = scaledEdges(intersection, area.topLeft(), scale);
        if (!source.isEmpty() && !destination.isEmpty())
            parts.append({source, destination});
    }
    return parts;
}

#ifdef Q_OS_WIN
struct CaptureDib {
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    void *bits = nullptr;
    QSize size;
    ~CaptureDib() {
        if (previous)
            SelectObject(dc, previous);
        if (bitmap)
            DeleteObject(bitmap);
        if (dc)
            DeleteDC(dc);
    }
    bool resize(const QSize &next) {
        if (!dc)
            return false;
        if (size == next && bitmap)
            return true;
        if (previous)
            SelectObject(dc, previous);
        if (bitmap)
            DeleteObject(bitmap);
        bitmap = nullptr;
        bits = nullptr;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = next.width();
        info.bmiHeader.biHeight = -next.height();
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap)
            return false;
        previous = SelectObject(dc, bitmap);
        size = next;
        return true;
    }
};
#endif

QImage grabParts(const QVector<CapturePart> &parts, const QSize &size) {
    if (parts.isEmpty() || size.isEmpty())
        return {};
#ifdef Q_OS_WIN
    // 捕获线程复用 DIB 与内存 DC，只向 Qt 复制所需的缩小图像。
    // 保留数量受限的 DIB 缓存，避免不同尺寸的卡片轮流捕获时反复分配。
    thread_local QCache<quint64, CaptureDib> surfaces(16 * 1024);
    const quint64 key = (quint64(size.width()) << 32) | quint32(size.height());
    CaptureDib *cached = surfaces.object(key);
    std::unique_ptr<CaptureDib> oversized;
    if (!cached) {
        auto *created = new CaptureDib;
        if (!created->resize(size)) {
            delete created;
            return {};
        }
        const qint64 cost = qMax<qint64>(1, qint64(size.width()) * size.height() / 256);
        if (cost > surfaces.maxCost())
            oversized.reset(created);
        else
            surfaces.insert(key, created, int(cost));
        cached = created;
    }
    CaptureDib &surface = *cached;
    HDC desktop = GetDC(nullptr);
    if (!desktop)
        return {};
    PatBlt(surface.dc, 0, 0, size.width(), size.height(), BLACKNESS);
    SetStretchBltMode(surface.dc, COLORONCOLOR);
    bool ok = true;
    for (const CapturePart &part : parts) {
        const QRect &s = part.source;
        const QRect &d = part.destination;
        ok = StretchBlt(surface.dc, d.x(), d.y(), d.width(), d.height(), desktop, s.x(), s.y(),
                        s.width(), s.height(), SRCCOPY | CAPTUREBLT) != FALSE &&
             ok;
    }
    GdiFlush();
    ReleaseDC(nullptr, desktop);
    if (!ok)
        return {};
    return QImage(static_cast<const uchar *>(surface.bits), size.width(), size.height(),
                  size.width() * 4, QImage::Format_RGB32)
        .copy();
#else
    Q_UNUSED(parts);
    Q_UNUSED(size);
    return {};
#endif
}

struct Plan {
    QRegion valid;
    quint64 scene = 1469598103934665603ull;
    QRect targetBounds;
    quint64 topology = 1469598103934665603ull;
};

QRect projectToCapture(const QRect &nativeRect, const CapturePart &part) {
    const QRect overlap = nativeRect.intersected(part.source);
    if (overlap.isEmpty())
        return {};
    const qreal sx = part.destination.width() / qreal(part.source.width());
    const qreal sy = part.destination.height() / qreal(part.source.height());
    const int left = qFloor((overlap.left() - part.source.left()) * sx);
    const int top = qFloor((overlap.top() - part.source.top()) * sy);
    const int right = qCeil((overlap.right() + 1 - part.source.left()) * sx);
    const int bottom = qCeil((overlap.bottom() + 1 - part.source.top()) * sy);
    return QRect(part.destination.topLeft() + QPoint(left, top), QSize(right - left, bottom - top));
}

struct TargetReconstruction {
    QRegion target;
    QRegion valid;
};

#ifdef Q_OS_WIN
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;
namespace wdx11 = winrt::Windows::Graphics::DirectX::Direct3D11;
using Microsoft::WRL::ComPtr;

template <typename Interface>
auto captureAbi(const Interface &object) {
    using Abi = winrt::impl::abi_t<winrt::default_interface<Interface>>;
    return reinterpret_cast<Abi *>(winrt::get_abi(object));
}

void closeCaptureObject(const winrt::Windows::Foundation::IInspectable &object) noexcept {
    if (auto closable = object.try_as<winrt::Windows::Foundation::IClosable>())
        captureAbi(closable)->Close();
}

bool graphicsCaptureReady() {
    struct Apartment {
        bool ready = false;
        bool owned = false;
        Apartment() {
            // 界面线程可能已经初始化为 STA；直接检查 HRESULT，避免用异常处理正常的单元模式差异。
            const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            owned = SUCCEEDED(result); // 返回 S_FALSE 也必须配对调用 CoUninitialize。
            ready = owned || result == RPC_E_CHANGED_MODE;
        }
        ~Apartment() {
            if (owned)
                CoUninitialize();
        }
    };
    static thread_local Apartment apartment;
    static thread_local const bool supported = [] {
        if (!apartment.ready)
            return false;
        const auto statics = winrt::try_get_activation_factory<
            wgc::GraphicsCaptureSession, wgc::IGraphicsCaptureSessionStatics>();
        bool available = false;
        return statics && SUCCEEDED(captureAbi(statics)->IsSupported(&available)) && available;
    }();
    return supported;
}

struct CaptureWindowIdentity {
    DWORD thread = 0;
    DWORD process = 0;

    static CaptureWindowIdentity read(HWND window) {
        CaptureWindowIdentity identity;
        identity.thread = GetWindowThreadProcessId(window, &identity.process);
        return identity;
    }

    bool operator==(const CaptureWindowIdentity &other) const {
        return thread == other.thread && process == other.process;
    }

    bool operator!=(const CaptureWindowIdentity &other) const { return !(*this == other); }
};

// 每个下层窗口复用一个 WGC 捕获流，读取最新完成帧，避免反复创建设备和会话。
class WindowCaptureStream final {
    struct CapturedFrame {
        explicit CapturedFrame(wgc::Direct3D11CaptureFrame value) : frame(std::move(value)) {}
        ~CapturedFrame() { closeCaptureObject(frame); }
        wgc::Direct3D11CaptureFrame frame{nullptr};
    };
    // 撤销事件后仍可能收到已派发回调；委托只持有邮箱，不持有捕获流或 D3D 资源。
    struct FrameState {
        std::mutex mutex;
        std::condition_variable arrived;
        bool stopping = false;
        bool recreating = false;
        bool failed = false;
        winrt::Windows::Graphics::SizeInt32 contentSize{};
        std::shared_ptr<CapturedFrame> latest;

        void stop(bool failure = false) {
            std::shared_ptr<CapturedFrame> retired;
            {
                std::lock_guard<std::mutex> lock(mutex);
                failed |= failure;
                stopping = true;
                retired = std::move(latest);
            }
            arrived.notify_all();
        }
    };

  public:
    WindowCaptureStream(HWND window, CaptureWindowIdentity identity,
                        std::shared_ptr<FrameNotifications> notifications)
        : m_window(window), m_identity(identity), m_notifications(std::move(notifications)) {
        try {
            initialize();
        } catch (...) {
            logCaptureFailure("initialize", reinterpret_cast<quintptr>(window));
            close();
        }
    }

    ~WindowCaptureStream() { close(); }

    void close() noexcept {
        m_valid = false;
        m_state->stop();
        if (m_item && m_closedToken.value)
            m_item.Closed(m_closedToken);
        if (m_pool && m_token.value)
            m_pool.FrameArrived(m_token);
        closeCaptureObject(m_session);
        closeCaptureObject(m_pool);
        m_closedToken = {};
        m_token = {};
        m_session = nullptr;
        m_pool = nullptr;
        m_item = nullptr;
    }

    bool valid() const {
        if (!m_valid || !validWindow())
            return false;
        std::lock_guard<std::mutex> lock(m_state->mutex);
        return !m_state->stopping;
    }

    bool failed() const {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        return m_state->failed;
    }

    CaptureWindowIdentity identity() const { return m_identity; }
    bool hasFrame() const { return m_hasReadFrame; }
    std::chrono::steady_clock::time_point lastUsed() const { return m_lastUsed; }

    struct Image {
        QImage pixels;
        QRect desktopBounds;
    };

    Image latestImage(const QRect &windowBounds, const QRect &requestedBounds,
                      const QSize &outputSize, bool realtime) {
        m_lastUsed = std::chrono::steady_clock::now();
        if (!valid())
            return {};
        try {
            if (!ensureSize())
                return {};
            std::shared_ptr<CapturedFrame> frame;
            {
                std::unique_lock<std::mutex> lock(m_state->mutex);
                if (!m_state->latest) {
                    // 仅首次读取等待 WGC 启动，后续请求直接使用最新到达帧。
                    m_state->arrived.wait_for(lock, std::chrono::milliseconds(50), [this]() {
                        return bool(m_state->latest) || m_state->stopping;
                    });
                }
                if (m_state->stopping || !m_state->latest)
                    return {};
                frame = m_state->latest;
            }
            const qint64 timestamp = frame->frame.SystemRelativeTime().count();
            if (!realtime && !m_lastImage.pixels.isNull() && m_lastTimestamp == timestamp &&
                m_lastWindowBounds == windowBounds && m_lastRequestedBounds == requestedBounds &&
                m_lastOutputSize == outputSize)
                return m_lastImage;
            Image image = copyFrame(frame->frame, windowBounds, requestedBounds, outputSize);
            if (!image.pixels.isNull()) {
                m_hasReadFrame = true;
                if (!realtime) {
                    m_lastTimestamp = timestamp;
                    m_lastWindowBounds = windowBounds;
                    m_lastRequestedBounds = requestedBounds;
                    m_lastOutputSize = outputSize;
                    m_lastImage = image;
                }
            } else {
                const HRESULT removed = m_d3dDevice->GetDeviceRemovedReason();
                if (FAILED(removed)) {
                    logCaptureFailure("readback-device", reinterpret_cast<WId>(m_window), quint32(removed));
                    m_state->stop(true);
                }
            }
            return image;
        } catch (...) {
            logCaptureFailure("copy-frame", reinterpret_cast<quintptr>(m_window));
            m_state->stop(true);
            return {};
        }
    }

  private:
    void initialize() {
        if (!graphicsCaptureReady() || !validWindow())
            return;

        const auto interop =
            winrt::try_get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        const WId id = reinterpret_cast<WId>(m_window);
        if (!interop) {
            logCaptureFailure("item-factory", id);
            return;
        }
        // The window can disappear between the final check and Windows acquiring it.
        if (!validWindow())
            return;
        HRESULT itemResult;
        try {
            itemResult = interop->CreateForWindow(
                m_window, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(m_item));
        } catch (const winrt::hresult_error &error) {
            itemResult = error.code();
        }
        if (FAILED(itemResult) || !m_item || !validWindow()) {
            m_item = nullptr;
            if (m_identity == CaptureWindowIdentity::read(m_window))
                logCaptureFailure("create-item", id, quint32(itemResult));
            else
                logCaptureFailure("source-closed-during-create", id, quint32(itemResult));
            return;
        }
        const HRESULT sizeResult = captureAbi(m_item)->get_Size(winrt::put_abi(m_size));
        if (FAILED(sizeResult)) {
            logCaptureFailure("item-size", id, quint32(sizeResult));
            return;
        }
        if (m_size.Width <= 0 || m_size.Height <= 0)
            return;

        D3D_FEATURE_LEVEL featureLevel{};
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                            D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        const HRESULT createDevice = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                               UINT(std::size(levels)), D3D11_SDK_VERSION,
                                               &m_d3dDevice, &featureLevel, &m_d3dContext);
        if (FAILED(createDevice)) {
            logCaptureFailure("d3d11-device", reinterpret_cast<quintptr>(m_window), quint32(createDevice));
            return;
        }
        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(m_d3dDevice.As(&dxgiDevice)))
            return;
        if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                        m_d2dFactory.GetAddressOf())) &&
            SUCCEEDED(m_d2dFactory->CreateDevice(dxgiDevice.Get(), &m_d2dDevice))) {
            m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_d2dContext);
        }
        winrt::com_ptr<IInspectable> inspectable;
        if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectable.put())))
            return;
        m_device = inspectable.as<wdx11::IDirect3DDevice>();

        m_pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            m_device, wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, m_size);
        if (!validWindow())
            return;
        const HRESULT created = captureAbi(m_pool)->CreateCaptureSession(
            winrt::get_abi(m_item), winrt::put_abi(m_session));
        if (FAILED(created) || !m_session) {
            logCaptureFailure("create-session", id, quint32(created));
            return;
        }
        m_state->contentSize = m_size;
        m_closedToken = m_item.Closed([state = m_state](auto const &, auto const &) {
            state->stop();
        });
        // Optional settings can be unavailable or denied. Retain the Windows
        // defaults for those settings and start capture with the same session.
        if (auto cursor = m_session.try_as<wgc::IGraphicsCaptureSession2>())
            captureAbi(cursor)->put_IsCursorCaptureEnabled(false);
        if (auto border = m_session.try_as<wgc::IGraphicsCaptureSession3>())
            captureAbi(border)->put_IsBorderRequired(false);
        if (auto cadence = m_session.try_as<wgc::IGraphicsCaptureSession5>())
            captureAbi(cadence)->put_MinUpdateInterval(0);
        m_token = m_pool.FrameArrived(
            [state = m_state, notifications = m_notifications,
             source = reinterpret_cast<WId>(m_window)](auto const &sender, auto const &) {
                bool fresh = false;
                HRESULT result = S_OK;
                try {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (state->stopping || state->recreating)
                        return;
                    // Keep only the newest frame and handle a closed pool via HRESULT.
                    for (;;) {
                        wgc::Direct3D11CaptureFrame frame{nullptr};
                        result = captureAbi(sender)->TryGetNextFrame(winrt::put_abi(frame));
                        if (FAILED(result) || !frame)
                            break;
                        result = captureAbi(frame)->get_ContentSize(winrt::put_abi(state->contentSize));
                        if (FAILED(result))
                            break;
                        state->latest = std::make_shared<CapturedFrame>(std::move(frame));
                        fresh = true;
                    }
                } catch (...) {
                    result = winrt::to_hresult();
                }
                if (FAILED(result)) {
                    if (result != RO_E_CLOSED)
                        logCaptureFailure("next-frame", source, quint32(result));
                    state->stop(true);
                    return;
                }
                state->arrived.notify_all();
                if (fresh && notifications)
                    notifications->notify(source);
            });
        if (!validWindow())
            return;
        const HRESULT started = captureAbi(m_session)->StartCapture();
        if (FAILED(started)) {
            logCaptureFailure("start-session", id, quint32(started));
            return;
        }
        m_valid = true;
    }

    bool validWindow() const {
        return m_identity.thread && NativeWindows::isCaptureCandidate(reinterpret_cast<WId>(m_window))
            && m_identity == CaptureWindowIdentity::read(m_window);
    }

    bool ensureSize() {
        winrt::Windows::Graphics::SizeInt32 size{};
        std::shared_ptr<CapturedFrame> retired;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            if (m_state->stopping)
                return false;
            size = m_state->contentSize;
            if (size.Width <= 0 || size.Height <= 0 ||
                (size.Width == m_size.Width && size.Height == m_size.Height))
                return true;
            m_state->recreating = true;
            retired = std::move(m_state->latest);
        }
        retired.reset();
        m_staging.Reset();
        // 重建帧池可能等待帧到达，此处不能持有邮箱锁。
        const HRESULT result = captureAbi(m_pool)->Recreate(winrt::get_abi(m_device),
            int32_t(wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized), 3, winrt::impl::bind_in(size));
        if (FAILED(result)) {
            if (result != RO_E_CLOSED)
                logCaptureFailure("resize-pool", reinterpret_cast<WId>(m_window), quint32(result));
            m_state->stop(true);
            return false;
        }
        m_size = size;
        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->recreating = false;
        return !m_state->stopping;
    }

    ComPtr<ID2D1Bitmap1> bitmapForTexture(const ComPtr<ID3D11Texture2D> &texture,
                                        DXGI_FORMAT format, bool target) {
        ComPtr<IDXGISurface> surface;
        ComPtr<ID2D1Bitmap1> bitmap;
        const auto options = target
            ? D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW
            : D2D1_BITMAP_OPTIONS_NONE;
        if (FAILED(texture.As(&surface)) ||
            FAILED(m_d2dContext->CreateBitmapFromDxgiSurface(surface.Get(),
                D2D1::BitmapProperties1(options,
                    D2D1::PixelFormat(format, D2D1_ALPHA_MODE_IGNORE)), &bitmap)))
            return {};
#ifdef QT_TESTLIB_LIB
        if (activeTestTiming) {
            if (target) ++activeTestTiming->targetBitmapCreates;
            else ++activeTestTiming->sourceBitmapCreates;
        }
#endif
        return bitmap;
    }

    Image copyFrame(const wgc::Direct3D11CaptureFrame &frame, const QRect &windowBounds,
                    const QRect &requestedBounds, const QSize &outputSize) {
        const auto contentSize = frame.ContentSize();
        auto access =
            frame.Surface()
                .as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(access->GetInterface(__uuidof(ID3D11Texture2D), &texture)))
            return {};
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        int effectiveWidth = qMin(int(description.Width), contentSize.Width);
        int effectiveHeight = qMin(int(description.Height), contentSize.Height);
        if (effectiveWidth <= 0 || effectiveHeight <= 0 || windowBounds.isEmpty())
            return {};
        const DPI_AWARENESS awareness =
            GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(m_window));
        const UINT dpi = GetDpiForWindow(m_window);
        if (awareness != DPI_AWARENESS_PER_MONITOR_AWARE && dpi > 96) {
            effectiveWidth = qMax(1, qRound(effectiveWidth * 96.0 / dpi));
            effectiveHeight = qMax(1, qRound(effectiveHeight * 96.0 / dpi));
        }

        const QRect desktopCrop = requestedBounds.intersected(windowBounds);
        if (desktopCrop.isEmpty())
            return {};
        const qreal sx = effectiveWidth / qreal(windowBounds.width());
        const qreal sy = effectiveHeight / qreal(windowBounds.height());
        const int left =
            qBound(0, qFloor((desktopCrop.left() - windowBounds.left()) * sx), effectiveWidth - 1);
        const int top =
            qBound(0, qFloor((desktopCrop.top() - windowBounds.top()) * sy), effectiveHeight - 1);
        const int right = qBound(
            left + 1, qCeil((desktopCrop.right() + 1 - windowBounds.left()) * sx), effectiveWidth);
        const int bottom = qBound(
            top + 1, qCeil((desktopCrop.bottom() + 1 - windowBounds.top()) * sy), effectiveHeight);
        const UINT cropWidth = UINT(right - left);
        const UINT cropHeight = UINT(bottom - top);
        UINT readWidth = cropWidth;
        UINT readHeight = cropHeight;
        bool scaledOnGpu = false;
#ifdef QT_TESTLIB_LIB
        QElapsedTimer scaleClock;
        if (activeTestTiming) scaleClock.start();
#endif
        if (outputSize.isValid() && outputSize != QSize(int(cropWidth), int(cropHeight)) &&
            m_d2dContext) {
            D3D11_TEXTURE2D_DESC scaledDescription = description;
            scaledDescription.Width = UINT(outputSize.width());
            scaledDescription.Height = UINT(outputSize.height());
            scaledDescription.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            scaledDescription.CPUAccessFlags = 0;
            scaledDescription.Usage = D3D11_USAGE_DEFAULT;
            scaledDescription.MiscFlags = 0;
            scaledDescription.ArraySize = 1;
            scaledDescription.MipLevels = 1;
            if (!m_scaled || m_scaledWidth != scaledDescription.Width ||
                m_scaledHeight != scaledDescription.Height) {
                m_scaled.Reset();
                if (SUCCEEDED(
                        m_d3dDevice->CreateTexture2D(&scaledDescription, nullptr, &m_scaled))) {
                    m_scaledWidth = scaledDescription.Width;
                    m_scaledHeight = scaledDescription.Height;
                }
            }
            const auto sourceBitmap = m_scaled
                ? bitmapForTexture(texture, description.Format, false) : ComPtr<ID2D1Bitmap1>{};
            const auto targetBitmap = m_scaled
                ? bitmapForTexture(m_scaled, description.Format, true) : ComPtr<ID2D1Bitmap1>{};
            if (sourceBitmap && targetBitmap) {
                m_d2dContext->SetTarget(targetBitmap.Get());
                m_d2dContext->BeginDraw();
                m_d2dContext->SetTransform(D2D1::Matrix3x2F::Identity());
                const D2D1_RECT_F destinationRect =
                    D2D1::RectF(0, 0, FLOAT(outputSize.width()), FLOAT(outputSize.height()));
                const D2D1_RECT_F sourceRect =
                    D2D1::RectF(FLOAT(left), FLOAT(top), FLOAT(right), FLOAT(bottom));
                m_d2dContext->DrawBitmap(sourceBitmap.Get(), &destinationRect, 1.0f,
                                         D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, &sourceRect,
                                         nullptr);
                const HRESULT drawResult = m_d2dContext->EndDraw();
                m_d2dContext->SetTarget(nullptr);
                if (SUCCEEDED(drawResult)) {
                    scaledOnGpu = true;
                    readWidth = UINT(outputSize.width());
                    readHeight = UINT(outputSize.height());
                }
            }
        }
#ifdef QT_TESTLIB_LIB
        QElapsedTimer readbackClock;
        if (activeTestTiming) {
            activeTestTiming->scaleNs += scaleClock.nsecsElapsed();
            readbackClock.start();
        }
#endif
        if (outputSize.isValid() && outputSize != QSize(int(cropWidth), int(cropHeight))
            && !scaledOnGpu) {
            logCaptureFailure("d2d-scale", reinterpret_cast<quintptr>(m_window));
            return {};
        }
        if (!m_staging || readWidth != m_stagingWidth || readHeight != m_stagingHeight) {
            D3D11_TEXTURE2D_DESC stagingDescription = description;
            stagingDescription.Width = readWidth;
            stagingDescription.Height = readHeight;
            stagingDescription.BindFlags = 0;
            stagingDescription.MiscFlags = 0;
            stagingDescription.Usage = D3D11_USAGE_STAGING;
            stagingDescription.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            stagingDescription.ArraySize = 1;
            stagingDescription.MipLevels = 1;
            m_staging.Reset();
            if (FAILED(m_d3dDevice->CreateTexture2D(&stagingDescription, nullptr, &m_staging)))
                return {};
            m_stagingWidth = readWidth;
            m_stagingHeight = readHeight;
        }
        if (scaledOnGpu) {
            m_d3dContext->CopyResource(m_staging.Get(), m_scaled.Get());
        } else {
            const D3D11_BOX sourceBox{UINT(left), UINT(top), 0, UINT(right), UINT(bottom), 1};
            m_d3dContext->CopySubresourceRegion(m_staging.Get(), 0, 0, 0, 0, texture.Get(), 0,
                                                &sourceBox);
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(m_d3dContext->Map(m_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            return {};
        const QImage mappedImage(static_cast<const uchar *>(mapped.pData), int(readWidth),
                                 int(readHeight), qsizetype(mapped.RowPitch),
                                 QImage::Format_ARGB32);
        QImage result = mappedImage.copy();
        m_d3dContext->Unmap(m_staging.Get(), 0);
#ifdef QT_TESTLIB_LIB
        if (activeTestTiming) {
            activeTestTiming->readbackNs += readbackClock.nsecsElapsed();
            ++activeTestTiming->readbacks;
        }
#endif
        // Windows 上 BGRA8 与 QImage::Format_ARGB32 内存布局一致，可直接返回以减少复制。
        return {std::move(result), desktopCrop};
    }

    HWND m_window = nullptr;
    CaptureWindowIdentity m_identity;
    std::shared_ptr<FrameNotifications> m_notifications;
    qint64 m_lastTimestamp = -1;
    QRect m_lastWindowBounds;
    QRect m_lastRequestedBounds;
    QSize m_lastOutputSize;
    bool m_hasReadFrame = false;
    Image m_lastImage;
    std::chrono::steady_clock::time_point m_lastUsed = std::chrono::steady_clock::now();
    std::atomic_bool m_valid = false;
    std::shared_ptr<FrameState> m_state = std::make_shared<FrameState>();
    ComPtr<ID3D11Device> m_d3dDevice;
    ComPtr<ID3D11DeviceContext> m_d3dContext;
    ComPtr<ID3D11Texture2D> m_staging;
    ComPtr<ID3D11Texture2D> m_scaled;
    UINT m_stagingWidth = 0;
    UINT m_stagingHeight = 0;
    UINT m_scaledWidth = 0;
    UINT m_scaledHeight = 0;
    ComPtr<ID2D1Factory1> m_d2dFactory;
    ComPtr<ID2D1Device> m_d2dDevice;
    ComPtr<ID2D1DeviceContext> m_d2dContext;
    wdx11::IDirect3DDevice m_device{nullptr};
    wgc::GraphicsCaptureItem m_item{nullptr};
    wgc::Direct3D11CaptureFramePool m_pool{nullptr};
    wgc::GraphicsCaptureSession m_session{nullptr};
    winrt::event_token m_token{};
    winrt::event_token m_closedToken{};
    winrt::Windows::Graphics::SizeInt32 m_size{};
};

using CapturedWindowImage = WindowCaptureStream::Image;
using WindowCaptureStreams = QHash<WId, std::shared_ptr<WindowCaptureStream>>;

class CaptureRetryDelays {
public:
    bool allows(WId id, CaptureWindowIdentity identity) {
        std::lock_guard lock(m_mutex);
        const auto *failure = m_failures.object(id);
        return !failure || failure->identity != identity
            || std::chrono::steady_clock::now() >= failure->retryAfter;
    }

    void failed(WId id, CaptureWindowIdentity identity) {
        if (identity != CaptureWindowIdentity::read(reinterpret_cast<HWND>(id))
            || !NativeWindows::isCaptureCandidate(id))
            return;
        std::lock_guard lock(m_mutex);
        const auto *previous = m_failures.object(id);
        const int seconds = previous && previous->identity == identity ? std::min(previous->seconds * 2, 8) : 1;
        m_failures.insert(id, new Failure{identity, std::chrono::steady_clock::now()
            + std::chrono::seconds(seconds), seconds});
    }

    void receivedFrame(WId id) {
        std::lock_guard lock(m_mutex);
        m_failures.remove(id);
    }

private:
    struct Failure {
        CaptureWindowIdentity identity;
        std::chrono::steady_clock::time_point retryAfter;
        int seconds;
    };
    std::mutex m_mutex;
    QCache<WId, Failure> m_failures{64};
};

// Synchronous opening captures and the background worker share failure delays.
CaptureRetryDelays &captureRetryDelays() {
    static CaptureRetryDelays delays;
    return delays;
}

WindowCaptureStreams &windowCaptureStreams() {
    // 先构造 COM 单元，确保线程局部捕获流在 COM 反初始化前销毁。
    graphicsCaptureReady();
    static thread_local WindowCaptureStreams streams;
    return streams;
}

void clearWindowCaptureStreams() {
    windowCaptureStreams().clear();
}

void pruneWindowCaptureStreams() {
    auto &streams = windowCaptureStreams();
    const auto now = std::chrono::steady_clock::now();
    for (auto it = streams.begin(); it != streams.end();) {
        const auto &stream = it.value();
        if (!stream->valid() || now - stream->lastUsed() > std::chrono::seconds(2)) {
            if (stream->failed())
                captureRetryDelays().failed(it.key(), stream->identity());
            it = streams.erase(it);
        } else {
            ++it;
        }
    }
}

// Explorer's shell window can have WS_EX_TOOLWINDOW and be unavailable to WGC.
// Copy its redirected surface so the uncovered part of the scene still comes
// from the running desktop compositor.
CapturedWindowImage captureShellDesktop(const NativeWindows::Window& source, const QRect& requested) {
    const HWND window = reinterpret_cast<HWND>(source.id);
    if (window != GetShellWindow() || IsHungAppWindow(window) || requested.isEmpty())
        return {};
    const QRect crop = requested.translated(-source.bounds.topLeft());
    thread_local CaptureDib surface;
    if (!surface.resize(source.bounds.size()))
        return {};
    PatBlt(surface.dc, crop.x(), crop.y(), crop.width(), crop.height(), BLACKNESS);
    if (!PrintWindow(window, surface.dc, PW_RENDERFULLCONTENT) || !GdiFlush())
        return {};
    const QImage desktop(static_cast<const uchar*>(surface.bits), surface.size.width(),
                         surface.size.height(), surface.size.width() * 4, QImage::Format_RGB32);
    return {desktop.copy(crop), requested};
}

CapturedWindowImage
captureWindowGraphics(HWND window, const QRect &windowBounds, const QRect &requestedBounds,
                      const QSize &outputSize,
                      const std::shared_ptr<FrameNotifications> &notifications,
                      CaptureWindowIdentity expected = {}, bool realtime = false) {
    try {
        const auto identity = CaptureWindowIdentity::read(window);
        if (!identity.thread || (expected.thread && expected != identity)
            || !NativeWindows::isCaptureCandidate(reinterpret_cast<WId>(window)) || !graphicsCaptureReady())
            return {};
        auto &streams = windowCaptureStreams();
        const WId id = reinterpret_cast<WId>(window);
        auto stream = streams.value(id);
        if (stream && (stream->identity() != identity || !stream->valid())) {
            if (stream->failed())
                captureRetryDelays().failed(id, stream->identity());
            streams.remove(id);
            stream.reset();
        }
        if (!stream) {
            if (!captureRetryDelays().allows(id, identity))
                return {};
            if (streams.size() >= 8) {
                auto oldest = streams.begin();
                for (auto it = streams.begin(); it != streams.end(); ++it)
                    if (it.value()->lastUsed() < oldest.value()->lastUsed())
                        oldest = it;
                streams.erase(oldest);
            }
            stream = std::make_shared<WindowCaptureStream>(window, identity, notifications);
            if (!stream->valid()) {
                captureRetryDelays().failed(id, identity);
                return {};
            }
            streams.insert(id, stream);
        }
        const bool firstFrame = !stream->hasFrame();
        auto image = stream->latestImage(windowBounds, requestedBounds, outputSize, realtime);
        if (identity != CaptureWindowIdentity::read(window))
            return {};
        if (firstFrame && !image.pixels.isNull())
            captureRetryDelays().receivedFrame(id);
        return image;
    } catch (...) {
        logCaptureFailure("window-stream", reinterpret_cast<WId>(window));
        return {};
    }
}

#endif

TargetReconstruction
reconstructTarget(QImage &image, const QVector<CapturePart> &parts, WId target,
                  const NativeWindows::Stack &stack,
                  const std::shared_ptr<FrameNotifications> &notifications = {}, bool realtime = false) {
    TargetReconstruction result;
    const int targetIndex = target ? NativeWindows::indexOf(stack, target) : -1;
    if (targetIndex < 0 || image.isNull())
        return result;
    QRect targetBounds;
    for (const auto &part : parts)
        targetBounds |= part.source;
    for (const CapturePart &part : parts)
        result.target += projectToCapture(targetBounds, part);
#ifdef Q_OS_WIN
    QRegion remaining = result.target;
    // 按窗口从上到下的次序选取最近的有效像素，并读取桌面宿主与壁纸播放器的实际输出。
    for (int i = targetIndex + 1; i < stack.size() && !remaining.isEmpty(); ++i) {
        const NativeWindows::Window &lower = stack.at(i);
        QRegion projected;
        for (const CapturePart &part : parts)
            projected += projectToCapture(lower.bounds, part);
        if (projected.isEmpty())
            continue;
        if (lower.excluded || lower.managedDesktopItems)
            continue;
        const QRegion paintRegion = projected & remaining;
        if (paintRegion.isEmpty())
            continue;
        // 分层窗口也可能包含正常的不透明内容，不能仅凭 WS_EX_LAYERED 排除捕获源。
        QRegion captureProjection;
        int intersectingParts = 0;
        const QRect desktopCaptureBounds = lower.bounds.intersected(targetBounds);
        for (const CapturePart &part : parts) {
            const QRect projection = projectToCapture(desktopCaptureBounds, part);
            if (!projection.isEmpty()) {
                captureProjection += projection;
                ++intersectingParts;
            }
        }
        const QSize captureOutputSize =
            intersectingParts == 1 ? captureProjection.boundingRect().size() : QSize();
        CapturedWindowImage captured =
            captureWindowGraphics(reinterpret_cast<HWND>(lower.id), lower.bounds,
                                  desktopCaptureBounds, captureOutputSize, notifications, {}, realtime);
        if (captured.pixels.isNull() && lower.desktop)
            captured = captureShellDesktop(lower, desktopCaptureBounds);
        // 纯黑和纯白都是有效画面，不能据此判定 WGC 失败并替换为旧帧。
        if (captured.pixels.isNull()) {
            // Keep looking for a capturable desktop host.
            if (!lower.desktop && lower.opaque)
                remaining -= paintRegion;
            continue;
        }
        QPainter painter(&image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        QRegion painted;
        for (const CapturePart &part : parts) {
            const QRect source = lower.bounds.intersected(targetBounds).intersected(part.source);
            if (source.isEmpty())
                continue;
            const QRect destination = projectToCapture(source, part);
            painter.setClipRegion(paintRegion & destination);
            const qreal wx = captured.pixels.width() / qreal(captured.desktopBounds.width());
            const qreal wy = captured.pixels.height() / qreal(captured.desktopBounds.height());
            const QRect windowSource(qRound((source.left() - captured.desktopBounds.left()) * wx),
                                     qRound((source.top() - captured.desktopBounds.top()) * wy),
                                     qMax(1, qRound(source.width() * wx)),
                                     qMax(1, qRound(source.height() * wy)));
            const QRect clippedSource = windowSource.intersected(captured.pixels.rect());
            if (clippedSource.isEmpty())
                continue;
            if (lower.desktop) {
                // Some desktop hosts return a transparent frame while a wallpaper player
                // underneath continues to render. Keep those pixels open for lower sources.
                bool opaqueSource = true;
                for (int y = clippedSource.top();
                     captured.pixels.hasAlphaChannel() && y <= clippedSource.bottom() && opaqueSource; ++y) {
                    const auto* row = reinterpret_cast<const QRgb*>(captured.pixels.constScanLine(y));
                    opaqueSource = std::all_of(row + clippedSource.left(), row + clippedSource.right() + 1,
                                               [](QRgb pixel) { return qAlpha(pixel) == 255; });
                }
                if (opaqueSource) {
                    painter.drawImage(destination, captured.pixels, clippedSource);
                    painted |= (paintRegion & destination);
                    continue;
                }
                const QImage pixels = captured.pixels.copy(clippedSource).scaled(
                    destination.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                if (pixels.isNull())
                    continue;
                QList<QRect> runs;
                for (int y = 0; y < pixels.height(); ++y) {
                    const auto* line = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
                    for (int x = 0; x < pixels.width();) {
                        const int first = x;
                        const bool opaque = qAlpha(line[x]) == 255;
                        while (++x < pixels.width() && (qAlpha(line[x]) == 255) == opaque) {}
                        if (opaque)
                            runs.append(QRect(destination.x() + first, destination.y() + y, x - first, 1));
                    }
                }
                QRegion solid;
                solid.setRects(runs.constData(), int(runs.size()));
                solid &= paintRegion;
                painter.setClipRegion(solid);
                painter.drawImage(destination.topLeft(), pixels);
                painted |= solid;
            } else {
                painter.drawImage(destination, captured.pixels, clippedSource);
                painted |= (paintRegion & destination);
            }
        }
        painter.end();
        result.valid |= painted;
        remaining -= painted;
    }
#else
    Q_UNUSED(parts);
#endif
    return result;
}

Plan capturePlan(const QVector<CapturePart> &parts, const QSize &size, WId target,
                 const NativeWindows::Stack &stack) {
    const int targetIndex = target ? NativeWindows::indexOf(stack, target) : -1;
    if (target && targetIndex < 0)
        return {{}, 0};
    Plan plan{QRegion(QRect(QPoint(), size))};
    if (targetIndex >= 0)
        plan.targetBounds = stack.at(targetIndex).bounds;
    const auto hash = [&plan](quint64 value) {
        plan.scene = (plan.scene ^ value) * 1099511628211ull;
    };
    for (int i = targetIndex + 1; i < stack.size(); ++i) {
        const auto &window = stack.at(i);
        // A screen grab contains excluded windows. Reconstruction, on the
        // other hand, never captures them and obtains the lower pixels directly.
        if (targetIndex >= 0 && window.managedDesktopItems)
            continue;
        if (window.excluded) {
            if (targetIndex < 0)
                for (const auto &part : parts)
                    plan.valid -= projectToCapture(window.bounds, part);
            continue;
        }
        const QRect bounds = window.bounds.adjusted(-16, -16, 16, 16);
        const bool intersects = std::any_of(parts.cbegin(), parts.cend(), [&](const CapturePart &part) {
            return bounds.intersects(part.source);
        });
        if (intersects) {
            // 窗口移动只改变位置，不改变捕获源身份；只跟踪与当前裁剪区域相关的窗口。
            plan.topology = (plan.topology ^ quint64(window.id)) * 1099511628211ull;
            hash(window.id);
            hash(window.bounds.x());
            hash(window.bounds.y());
            hash(window.bounds.width());
            hash(window.bounds.height());
        }
    }
    return plan;
}

Plan capturePlan(const QVector<CapturePart> &parts, const QSize &size, WId target) {
    return capturePlan(parts, size, target, NativeWindows::snapshot());
}

DesktopCapture::Frame grabFrame(const QVector<CapturePart> &parts, const QSize &size,
                                const QRect &area, qreal scale, WId target, const Plan &queued,
                                bool validateOnReturn = true, bool targetMayMove = false,
                                const std::shared_ptr<FrameNotifications> &notifications = {}, bool realtime = false) {
#ifdef Q_OS_WIN
    pruneWindowCaptureStreams();
#endif
#ifdef QT_TESTLIB_LIB
    QElapsedTimer stageClock;
    if (activeTestTiming) stageClock.start();
#endif
    const NativeWindows::Stack beforeStack = NativeWindows::snapshot();
    const Plan before = capturePlan(parts, size, target, beforeStack);
#ifdef QT_TESTLIB_LIB
    if (activeTestTiming) activeTestTiming->snapshotNs += stageClock.nsecsElapsed();
#endif
    if (!queued.scene ||
        (target ? queued.topology != before.topology : queued.scene != before.scene) ||
        (targetMayMove ? queued.targetBounds.size() != before.targetBounds.size()
                       : queued.targetBounds != before.targetBounds))
        return {};
    if ((queued.valid & before.valid).isEmpty())
        return {};
    const bool targeted = target && NativeWindows::indexOf(beforeStack, target) >= 0;
    QImage image;
    if (targeted) {
        // Only pixels written by the capture are marked valid.
        image = QImage(size, QImage::Format_RGB32);
        image.fill(Qt::black);
    } else {
        image = grabParts(parts, size);
    }
#ifdef QT_TESTLIB_LIB
    if (activeTestTiming) stageClock.restart();
#endif
    const TargetReconstruction reconstructed =
        reconstructTarget(image, parts, target, beforeStack, notifications, realtime);
#ifdef QT_TESTLIB_LIB
    if (activeTestTiming) activeTestTiming->reconstructionNs += stageClock.nsecsElapsed();
#endif
    // 异步结果在界面线程交付前验证窗口层级，避免重复枚举。
    const Plan after = validateOnReturn ? capturePlan(parts, size, target) : before;
    if ((targeted ? before.topology != after.topology : before.scene != after.scene) ||
        (targetMayMove ? before.targetBounds.size() != after.targetBounds.size()
                       : before.targetBounds != after.targetBounds) ||
        image.isNull())
        return {};
    const QRegion stable = queued.valid & before.valid & after.valid;
    const QRegion valid = targeted
                              ? (reconstructed.valid & stable)
                              : ((stable - reconstructed.target) | (reconstructed.valid & stable));
    // Only pixels captured and verified against the current stack are publishable.
    return {std::move(image),    valid,  area,
            before.scene,        target, scale,
            before.targetBounds, false,  targeted ? before.topology : 0,
            targetMayMove};
}

class CaptureWorker final : public QObject {
  public:
    enum class RequestStatus { Pending, Running, Cancelled };
    using RequestState = std::atomic<RequestStatus>;
    std::shared_ptr<RequestState> prepare(QObject *receiver, WId target, bool latestOnly) {
        auto state = std::make_shared<RequestState>(RequestStatus::Pending);
        if (latestOnly) {
            const auto key = qMakePair(receiver, target);
            if (auto previous = pending.value(key).lock()) {
                auto expected = RequestStatus::Pending;
                previous->compare_exchange_strong(expected, RequestStatus::Cancelled);
            }
            pending.insert(key, state);
            if (pending.size() > 64) {
                for (auto it = pending.begin(); it != pending.end();)
                    if (it.value().expired())
                        it = pending.erase(it);
                    else
                        ++it;
            }
        }
        return state;
    }
    explicit CaptureWorker(QObject *parent) : QObject(parent) {
        notifications->receiver = this;
        notifications->ready = [this](const QSet<WId> &sources) { notifyListeners(sources); };
        // 使用单条捕获队列复用 WGC/D3D 流，避免争抢 GPU 回读带宽。
        pool.setMaxThreadCount(1);
        // 在线程退出之前通过普通任务释放捕获资源，避免驱动在系统加载器锁下销毁资源时死锁。
        pool.setExpiryTimeout(-1);
        idleCleanup.setSingleShot(true);
        idleCleanup.setTimerType(Qt::CoarseTimer);
        connect(&idleCleanup, &QTimer::timeout, this, [this]() {
            const qint64 remaining = 1500 - lastRequest.elapsed();
            if (remaining > 0) {
                idleCleanup.start(int(remaining));
                return;
            }
#ifdef Q_OS_WIN
            pool.start(QRunnable::create([]() { clearWindowCaptureStreams(); }));
#endif
        });
    }
    void noteRequest() {
        lastRequest.restart();
        if (!idleCleanup.isActive())
            idleCleanup.start(1500);
    }
    ~CaptureWorker() override {
        notifications->enabled.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(notifications->mutex);
            notifications->receiver = nullptr;
            notifications->ready = {};
            notifications->sources.clear();
        }
        idleCleanup.stop();
        pool.clear();
#ifdef Q_OS_WIN
        // 在拥有缓存的工作线程中销毁 WGC 会话，再结束线程池。
        pool.start(QRunnable::create([]() { clearWindowCaptureStreams(); }));
#endif
        pool.waitForDone();
    }
    void watch(QObject *context, std::function<void()> ready) {
        if (!context)
            return;
        auto it = listeners.find(context);
        if (!ready) {
            if (it != listeners.end()) {
                disconnect(it->destroyed);
                listeners.erase(it);
            }
            notifications->enabled.store(!listeners.isEmpty(), std::memory_order_relaxed);
            return;
        }
        if (it == listeners.end()) {
            Listener listener;
            listener.context = context;
            listener.destroyed = connect(context, &QObject::destroyed, this, [this, context] {
                listeners.remove(context);
                notifications->enabled.store(!listeners.isEmpty(), std::memory_order_relaxed);
            });
            it = listeners.insert(context, std::move(listener));
        }
        it->ready = std::move(ready);
        it->generation = ++listenerGeneration;
        notifications->enabled.store(true, std::memory_order_relaxed);
    }
    void rememberRequest(QObject *context, WId target, const QVector<CapturePart> &parts) {
        auto it = listeners.find(context);
        if (it == listeners.end())
            return;
        it->target = target;
        it->parts = parts;
    }
    std::shared_ptr<FrameNotifications> notifications = std::make_shared<FrameNotifications>();
    QThreadPool pool;

  private:
    struct Listener {
        QPointer<QObject> context;
        std::function<void()> ready;
        QMetaObject::Connection destroyed;
        WId target = 0;
        quint64 generation = 0;
        QVector<CapturePart> parts;
    };
    QHash<QObject *, Listener> listeners;
    quint64 listenerGeneration = 0;
    void notifyListeners(const QSet<WId> &sources) {
        if (listeners.isEmpty())
            return;
        const auto stack = NativeWindows::cachedStack();
        const auto pending = listeners;
        for (const auto &listener : pending) {
            if (!listener.context || !listener.ready)
                continue;
            const auto current = listeners.constFind(listener.context.data());
            if (current == listeners.cend() || current->generation != listener.generation)
                continue;
            const int targetIndex =
                listener.target ? NativeWindows::indexOf(stack, listener.target) : -1;
            if (listener.target && targetIndex < 0)
                continue;
            bool relevant = false;
            for (WId source : sources) {
                const int sourceIndex = NativeWindows::indexOf(stack, source);
                if (sourceIndex < 0 || sourceIndex <= targetIndex || stack.at(sourceIndex).excluded
                    || stack.at(sourceIndex).managedDesktopItems)
                    continue;
                for (const auto &part : listener.parts)
                    if (part.source.intersects(stack.at(sourceIndex).bounds)) {
                        relevant = true;
                        break;
                    }
                if (relevant)
                    break;
            }
            if (relevant && listener.context)
                listener.ready();
        }
    }
    QHash<QPair<QObject *, WId>, std::weak_ptr<RequestState>> pending;
    QTimer idleCleanup;
    QElapsedTimer lastRequest;
};

QPointer<CaptureWorker> &captureWorkerInstance() {
    static QPointer<CaptureWorker> worker;
    return worker;
}
} // namespace

void DesktopCapture::requestWindowImage(WId source, const QRect &visibleBounds, QObject *context,
                                        std::function<void(QImage)> completed) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(source);
    const auto identity = CaptureWindowIdentity::read(window);
    if (visibleBounds.isEmpty() || !identity.thread || !NativeWindows::isCaptureCandidate(source)) {
        QTimer::singleShot(0, context, [completed = std::move(completed)] { completed({}); });
        return;
    }
    auto &worker = captureWorkerInstance();
    if (!worker)
        worker = new CaptureWorker(qApp);
    worker->noteRequest();
    const QPointer<QObject> receiver(context);
    auto *owner = worker.data();
    owner->pool.start(QRunnable::create([owner, receiver, source, window, visibleBounds, identity,
                                         notifications = worker->notifications,
                                         completed = std::move(completed)] {
        QImage pixels;
        if (identity == CaptureWindowIdentity::read(window)) {
            // WGC pixels are aligned to DWM's visible frame rather than GetWindowRect.
            const QRect frame = NativeWindows::visibleFrameBounds(source);
            if (frame.contains(visibleBounds)) {
                auto image = captureWindowGraphics(window, frame, visibleBounds, {}, notifications, identity);
                if (image.desktopBounds == visibleBounds)
                    pixels = std::move(image.pixels);
            }
        }
        QMetaObject::invokeMethod(owner, [receiver, completed, pixels = std::move(pixels)]() mutable {
            if (receiver)
                completed(std::move(pixels));
        }, Qt::QueuedConnection);
    }), 1);
#else
    Q_UNUSED(source);
    Q_UNUSED(visibleBounds);
    Q_UNUSED(context);
    completed({});
#endif
}

QImage DesktopCapture::grabVisibleBackdrop(const QRect& area, qreal pixelScale) {
    if (area.isEmpty() || pixelScale <= 0)
        return {};
    const QSize size(qMax(1, qRound(area.width() * pixelScale)),
                     qMax(1, qRound(area.height() * pixelScale)));
    const auto parts = captureParts(area, pixelScale);
    QRegion coverage;
    for (const auto& part : parts)
        coverage += part.destination;
    return coverage == QRegion(QRect(QPoint(), size)) ? grabParts(parts, size) : QImage{};
}

void DesktopCapture::request(const QRect &area, qreal pixelScale, WId target, QObject *context,
                             std::function<void(Frame)> completed, int priority, bool latestOnly,
                             bool targetMayMove, bool realtime) {
#ifdef QT_TESTLIB_LIB
    if (testRequestObserverLifetime && testRequestObserver) testRequestObserver(context);
    const bool profile = testTimingObserverLifetime && bool(testTimingObserver);
    QElapsedTimer timingClock;
    if (profile) timingClock.start();
#endif
    auto &worker = captureWorkerInstance();
    if (!worker)
        worker = new CaptureWorker(qApp);
    CaptureWorker *owner = worker;
    owner->noteRequest();
    const auto parts = captureParts(area, pixelScale);
    owner->rememberRequest(context, target, parts);
    const auto notifications = owner->notifications;
    const QSize size(qMax(1, qRound(area.width() * pixelScale)),
                     qMax(1, qRound(area.height() * pixelScale)));
    const auto queued = capturePlan(parts, size, target, NativeWindows::cachedStack());
    const QPointer<QObject> guard(context);
    const auto state = owner->prepare(context, target, latestOnly);
    const auto receiverDestroyed = QObject::connect(context, &QObject::destroyed, owner, [state]() {
        auto expected = CaptureWorker::RequestStatus::Pending;
        state->compare_exchange_strong(expected, CaptureWorker::RequestStatus::Cancelled);
    });
#ifdef QT_TESTLIB_LIB
    TimingForTest timing;
    if (profile) timing.prepareNs = timingClock.nsecsElapsed();
#endif
    owner->pool.start(
        QRunnable::create([owner, parts, size, area, pixelScale, target, queued, guard, state,
                           receiverDestroyed, targetMayMove, notifications, realtime,
                           completed = std::move(completed)
#ifdef QT_TESTLIB_LIB
                           , profile, timingClock, timing
#endif
                           ]() mutable {
            Frame frame;
#ifdef QT_TESTLIB_LIB
            QElapsedTimer workerClock;
            qint64 cpuBefore = 0;
            if (profile) {
                timing.queueNs = timingClock.nsecsElapsed() - timing.prepareNs;
                workerClock.start();
                cpuBefore = threadCpuNsForTest();
                activeTestTiming = &timing;
            }
#endif
            auto expected = CaptureWorker::RequestStatus::Pending;
            try {
                // 工作线程只处理仍有用途的排队任务，已经运行的捕获不被中途打断。
                if (state->compare_exchange_strong(expected, CaptureWorker::RequestStatus::Running))
                    frame = grabFrame(parts, size, area, pixelScale, target, queued, false,
                                      targetMayMove, notifications, realtime);
            } catch (...) {
                logCaptureFailure("worker-grab", target);
            } // 失败时也必须释放调用方的在途请求计数。
#ifdef QT_TESTLIB_LIB
            if (profile) {
                activeTestTiming = nullptr;
                timing.workerNs = workerClock.nsecsElapsed();
                timing.workerCpuNs = threadCpuNsForTest() - cpuBefore;
            }
#endif
            QMetaObject::invokeMethod(
                owner,
                [guard, receiverDestroyed, completed, frame = std::move(frame)
#ifdef QT_TESTLIB_LIB
                 , profile, timingClock, timing
#endif
                 ]() mutable {
                    QObject::disconnect(receiverDestroyed);
                    if (guard) {
#ifdef QT_TESTLIB_LIB
                        QElapsedTimer validationClock;
                        if (profile) {
                            timing.deliveryNs = timingClock.nsecsElapsed() - timing.prepareNs
                                                - timing.queueNs - timing.workerNs;
                            validationClock.start();
                        }
#endif
                        validate(frame);
#ifdef QT_TESTLIB_LIB
                        if (profile && testTimingObserverLifetime && testTimingObserver) {
                            timing.validationNs = validationClock.nsecsElapsed();
                            testTimingObserver(guard.data(), timing);
                        }
#endif
                        completed(std::move(frame));
                    }
                },
                Qt::QueuedConnection);
        }),
        priority);
}

#ifdef QT_TESTLIB_LIB
void DesktopCapture::observeRequestsForTest(QObject* lifetime, std::function<void(QObject*)> observer) {
    testRequestObserverLifetime = lifetime;
    testRequestObserver = std::move(observer);
}
void DesktopCapture::observeTimingsForTest(QObject* lifetime,
        std::function<void(QObject*, const TimingForTest&)> observer) {
    testTimingObserverLifetime = lifetime;
    testTimingObserver = std::move(observer);
}
#endif

void DesktopCapture::setFrameListener(QObject *context, std::function<void()> ready) {
    auto &worker = captureWorkerInstance();
    if (!worker && !ready)
        return;
    if (!worker)
        worker = new CaptureWorker(qApp);
    worker->watch(context, std::move(ready));
}

DesktopCapture::Frame DesktopCapture::grab(const QRect &area, qreal pixelScale, WId target) {
    const auto parts = captureParts(area, pixelScale);
    const QSize size(qMax(1, qRound(area.width() * pixelScale)),
                     qMax(1, qRound(area.height() * pixelScale)));
    Frame frame;
    try {
        frame = grabFrame(parts, size, area, pixelScale, target, capturePlan(parts, size, target));
    } catch (...) {
        // 同步捕获失败返回空帧，不让设备异常越过界面事件循环。
        logCaptureFailure("synchronous-grab", target);
    }
#ifdef Q_OS_WIN
    // 同步读取不是持续捕获流，用完立即关闭；异步工作线程继续复用会话。
    try {
        clearWindowCaptureStreams();
    } catch (...) {
    }
#endif
    return frame;
}

void DesktopCapture::resetWorkerStreams() {
#ifdef Q_OS_WIN
    CaptureWorker *owner = captureWorkerInstance();
    if (!owner)
        return;
    // 保留排队的完成回调，将资源释放移出界面线程。
    owner->pool.start(QRunnable::create([]() { clearWindowCaptureStreams(); }));
#endif
}

bool DesktopCapture::validate(Frame &frame) {
    if (frame.image.isNull() || !frame.scene)
        return false;
    const Plan current =
        capturePlan(captureParts(frame.area, frame.scale), frame.image.size(), frame.target);
    if ((frame.topology ? current.topology != frame.topology : current.scene != frame.scene) ||
        (frame.targetMayMove ? current.targetBounds.size() != frame.targetBounds.size()
                             : current.targetBounds != frame.targetBounds)) {
        frame = {};
        return false;
    }
    frame.valid &= current.valid;
    frame.validated = true;
    return true;
}

QImage DesktopCapture::freshImage(Frame frame) {
    if ((!frame.validated && !validate(frame)) || frame.image.isNull() || frame.valid.isEmpty())
        return {};
    if (frame.valid == QRegion(frame.image.rect()))
        return std::move(frame.image);
    QImage image(frame.image.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setClipRegion(frame.valid);
    painter.drawImage(0, 0, frame.image);
    painter.end();
    return image;
}

void DesktopCapture::Cache::clear() {
    image = {};
    area = {};
    scene = 0;
    topology = 0;
    target = 0;
    recentlyCovered = {};
    coverage = {};
    assemblyClock.invalidate();
    coverageClock.invalidate();
}

bool DesktopCapture::Cache::current(bool allowPartial) const {
    if (!scene || image.isNull() || (!allowPartial && coverage != QRegion(image.rect())))
        return false;
    const Plan current =
        capturePlan(captureParts(area, scale), image.size(), target, NativeWindows::cachedStack());
    return current.scene && (topology ? topology == current.topology : scene == current.scene);
}

QImage DesktopCapture::Cache::merge(Frame frame) {
    // 异步回调交付前已验证窗口层级，此处复用结果以减少每帧枚举开销。
    if (!frame.validated && !validate(frame))
        return {};
    if (frame.image.isNull())
        return {};
    const QRegion full(frame.image.rect());
    if (area != frame.area || image.size() != frame.image.size() || scene != frame.scene
        || target != frame.target || topology != frame.topology || scale != frame.scale) {
        image = {};
        coverage = {};
        area = frame.area;
        scene = frame.scene;
        recentlyCovered = {};
        coverageClock.invalidate();
        assemblyClock.invalidate();
    }
    target = frame.target;
    topology = frame.topology;
    scale = frame.scale;
    if (coverage != full) {
        if (frame.valid == full) {
            image = frame.image;
            coverage = full;
            return image;
        }
        if (frame.valid.isEmpty())
            return {};
        // A cold capture may receive several source windows at different times.
        // Accumulate only verified pixels for this geometry and topology.
        if (!assemblyClock.isValid() || assemblyClock.elapsed() > 120) {
            image = frame.image;
            coverage = frame.valid;
            assemblyClock.restart();
        } else {
            QPainter painter(&image);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.setClipRegion(frame.valid);
            painter.drawImage(0, 0, frame.image);
            coverage |= frame.valid;
        }
        return coverage == full ? image : QImage{};
    }
    // 原生窗口移动后 DWM 可能滞后一帧，短暂保护新增露出区域以避免残影。
    const QRegion covered = QRegion(frame.image.rect()) - frame.valid;
    if (!coverageClock.isValid() || coverageClock.elapsed() > 120) {
        recentlyCovered = covered;
        coverageClock.restart();
    }
    const QRegion valid = frame.valid - recentlyCovered;
    recentlyCovered |= covered;
    if (valid.isEmpty())
        return image;
    if (valid == QRegion(image.rect())) {
        // 静态桌面复用共享图像；完整新帧直接接管，避免额外分配和复制。
        if (image != frame.image)
            image = std::move(frame.image);
        return image;
    }
    bool changed = false;
    for (const QRect &rect : valid) {
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            if (std::memcmp(image.constScanLine(y) + rect.x() * 4,
                            frame.image.constScanLine(y) + rect.x() * 4,
                            size_t(rect.width()) * 4)) {
                changed = true;
                break;
            }
        }
        if (changed)
            break;
    }
    if (!changed)
        return image;
    QPainter painter(&image);
    painter.setClipRegion(valid);
    painter.drawImage(0, 0, frame.image);
    painter.end();
    return image;
}
