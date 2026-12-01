#include "desktopcompositionprobe.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowsapp.lib")

namespace {
namespace capture = winrt::Windows::Graphics::Capture;
namespace directx = winrt::Windows::Graphics::DirectX;
using Microsoft::WRL::ComPtr;
struct Sample {
    qint64 stamp = 0;
    int top = -1;
    int bottom = -1;
    int runs = 0;
    int nonBackgroundRows = 0;
    int nonBackgroundTop = -1;
    int nonBackgroundBottom = -1;
    int heartbeat = -1;
    bool dwmTimingValid = false;
    quint64 dwmFrame = 0;
    quint64 dwmRefresh = 0;
    qint64 dwmCompose100ns = 0;
    double timingQueryMs = 0;
    double copyMs = 0;
};
struct State {
    std::mutex mutex;
    bool stopping = false;
    quint32 error = 0;
    quint64 drained = 0;
    qint64 lastStamp = 0;
    std::vector<Sample> samples;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging;
    int column = 0;
    int top = 0;
    int height = 0;
    int desktopTop = 0;
    int heartbeatY = -1;
};
bool markerPixel(int r, int g, int b) {
    // The fixture uses #10d0a0 behind a #ff00ff marker. Match the
    // opacity blend, including low-opacity motion, without retaining pixels.
    const double ar = (r - 16) / 239.0;
    const double ag = (208 - g) / 208.0;
    const double ab = (b - 160) / 95.0;
    return ar > .03 && ag > .02 && ab > .02 &&
           std::max({ar, ag, ab}) - std::min({ar, ag, ab}) < .10;
}
void readFrame(State &state, const capture::Direct3D11CaptureFrame &frame) {
    const qint64 stamp = frame.SystemRelativeTime().count();
    if (stamp == state.lastStamp)
        return;
    state.lastStamp = stamp;
    const auto start = std::chrono::steady_clock::now();
    ComPtr<ID3D11Texture2D> texture;
    const auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(texture.GetAddressOf())));
    D3D11_TEXTURE2D_DESC source{};
    texture->GetDesc(&source);
    if (state.column < 0 || state.column + 3 > int(source.Width) ||
        state.top < 0 || state.top + state.height > int(source.Height))
        winrt::throw_hresult(E_BOUNDS);
    if (!state.staging) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = 3;
        desc.Height = UINT(state.height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = source.Format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        winrt::check_hresult(state.device->CreateTexture2D(&desc, nullptr, &state.staging));
    }
    const D3D11_BOX box{UINT(state.column), UINT(state.top), 0,
                        UINT(state.column + 3), UINT(state.top + state.height), 1};
    state.context->CopySubresourceRegion(state.staging.Get(), 0, 0, 0, 0,
                                         texture.Get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    winrt::check_hresult(state.context->Map(state.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    Sample sample;
    sample.stamp = stamp;
    int run = 0;
    for (int y = 0; y <= state.height; ++y) {
        bool matches = false;
        if (y < state.height) {
            const auto *row = static_cast<const unsigned char *>(mapped.pData) + size_t(y) * mapped.RowPitch;
            int b = 0, g = 0, r = 0;
            for (int x = 0; x < 3; ++x) {
                b += row[x * 4];
                g += row[x * 4 + 1];
                r += row[x * 4 + 2];
            }
            if (std::abs(r / 3 - 16) > 8 || std::abs(g / 3 - 208) > 8 || std::abs(b / 3 - 160) > 8) {
                const int desktopY = state.desktopTop + state.top + y;
                if (sample.nonBackgroundRows == 0)
                    sample.nonBackgroundTop = desktopY;
                ++sample.nonBackgroundRows;
                sample.nonBackgroundBottom = desktopY;
            }
            if (state.heartbeatY >= 0 && state.desktopTop + state.top + y == state.heartbeatY &&
                std::max({r, g, b}) - std::min({r, g, b}) <= 9)
                sample.heartbeat = (r + g + b) / 9;
            matches = markerPixel(r / 3, g / 3, b / 3);
        }
        if (matches) {
            ++run;
        } else if (run) {
            if (run >= 3) {
                ++sample.runs;
                if (sample.top < 0) {
                    sample.top = state.desktopTop + state.top + y - run;
                    sample.bottom = state.desktopTop + state.top + y;
                }
            }
            run = 0;
        }
    }
    state.context->Unmap(state.staging.Get(), 0);
    sample.copyMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start).count();
    if (state.heartbeatY >= 0) {
        const auto queryStarted = std::chrono::steady_clock::now();
        DWM_TIMING_INFO timing{};
        timing.cbSize = sizeof(timing);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &timing))) {
            LARGE_INTEGER frequency{};
            QueryPerformanceFrequency(&frequency);
            sample.dwmTimingValid = true;
            sample.dwmFrame = timing.cFrame;
            sample.dwmRefresh = timing.cRefresh;
            const quint64 hz = quint64(frequency.QuadPart);
            sample.dwmCompose100ns = qint64(timing.qpcCompose / hz * 10000000 +
                                           timing.qpcCompose % hz * 10000000 / hz);
        }
        sample.timingQueryMs = std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-queryStarted).count();
    }
    if (state.samples.size() < 2048)
        state.samples.push_back(sample);
}
int captureColumn(const QStringList &arguments) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    auto apartment = std::shared_ptr<void>(nullptr, [](void *) { winrt::uninit_apartment(); });
    const auto monitor = reinterpret_cast<HMONITOR>(arguments.value(2).toULongLong());
    MONITORINFO info{sizeof(MONITORINFO)};
    if (!monitor || !GetMonitorInfoW(monitor, &info) || !capture::GraphicsCaptureSession::IsSupported())
        return 2;
    const int x = arguments.value(3).toInt();
    const int y = arguments.value(4).toInt();
    const int height = arguments.value(5).toInt();
    const int duration = arguments.value(6).toInt();
    if (x < info.rcMonitor.left || x + 3 > info.rcMonitor.right ||
        y < info.rcMonitor.top || height < 1 || y + height > info.rcMonitor.bottom ||
        duration < 100 || duration > 15000 || arguments.value(7).isEmpty())
        return 2;
    const auto state = std::make_shared<State>();
    state->column = x - info.rcMonitor.left;
    state->top = y - info.rcMonitor.top;
    state->height = height;
    state->desktopTop = info.rcMonitor.top;
    state->heartbeatY = arguments.value(8).isEmpty() ? -1 : arguments.value(8).toInt();
    state->samples.reserve(1024);
    D3D_FEATURE_LEVEL feature{};
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
        &state->device, &feature, &state->context));
    ComPtr<IDXGIDevice> dxgi;
    winrt::check_hresult(state->device.As(&dxgi));
    winrt::com_ptr<IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), inspectable.put()));
    const auto device = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
    capture::GraphicsCaptureItem item{nullptr};
    const auto interop = winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    winrt::check_hresult(interop->CreateForMonitor(monitor, winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));
    const auto pool = capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
        device, directx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 3, item.Size());
    const auto session = pool.CreateCaptureSession(item);
    try { session.IsCursorCaptureEnabled(false); } catch (...) {}
    try { session.IsBorderRequired(false); } catch (...) {}
    try {
        if (const auto cadence = session.try_as<capture::IGraphicsCaptureSession5>())
            cadence.MinUpdateInterval(std::chrono::milliseconds(0));
    } catch (...) {}
    const auto token = pool.FrameArrived([state](const auto &sender, const auto &) {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->stopping)
            return;
        capture::Direct3D11CaptureFrame latest{nullptr};
        try {
            while (auto next = sender.TryGetNextFrame()) {
                if (latest) { latest.Close(); ++state->drained; }
                latest = std::move(next);
            }
            if (latest)
                readFrame(*state, latest);
        } catch (...) {
            state->error = quint32(winrt::to_hresult());
        }
        if (latest) {
            try { latest.Close(); } catch (...) {}
        }
    });
    session.StartCapture();
    std::fputs("COMPOSITION_READY\n", stdout);
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::milliseconds(duration));
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->stopping = true;
    }
    pool.FrameArrived(token);
    session.Close();
    pool.Close();
    QJsonArray samples;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        for (const auto &s : state->samples)
            samples.append(QJsonObject{{"qpc100ns", QString::number(s.stamp)},
                {"markerTop", s.top}, {"markerBottom", s.bottom}, {"runs", s.runs},
                {"nonBackgroundRows", s.nonBackgroundRows}, {"nonBackgroundTop", s.nonBackgroundTop},
                {"nonBackgroundBottom", s.nonBackgroundBottom},
                {"heartbeat", s.heartbeat}, {"copyMs", s.copyMs},
                {"dwmTimingValid", s.dwmTimingValid}, {"dwmFrame",QString::number(s.dwmFrame)},
                {"dwmRefresh",QString::number(s.dwmRefresh)}, {"dwmComposeQpc100ns",QString::number(s.dwmCompose100ns)},
                {"timingQueryMs",s.timingQueryMs}});
    }
    const QJsonObject result{{"source", "WGC monitor compositor frame"},
        {"timestamp", "SystemRelativeTime; QPC in 100ns units"},
        {"sampledColumn", QJsonArray{x, y, 3, height}},
        {"pixelsSaved", false}, {"durationMs", duration},
        {"discardedPoolFrames", qint64(state->drained)},
        {"errorHRESULT", QString::number(state->error, 16)}, {"samples", samples}};
    QSaveFile output(arguments.value(7));
    if (!output.open(QIODevice::WriteOnly) ||
        output.write(QJsonDocument(result).toJson(QJsonDocument::Compact)) < 0 || !output.commit())
        return 4;
    return state->error ? 3 : 0;
}
}
#endif

int runDesktopCompositionProbe(const QStringList &arguments) {
#ifdef Q_OS_WIN
    int result = 2;
    std::thread worker([&] {
        try { result = captureColumn(arguments); }
        catch (const winrt::hresult_error &error) {
            std::fprintf(stderr, "composition_probe HRESULT=%08x\n", unsigned(error.code().value));
            result = 3;
        } catch (...) {
            std::fputs("composition_probe unknown failure\n", stderr);
            result = 3;
        }
    });
    worker.join();
    return result;
#else
    Q_UNUSED(arguments);
    return 2;
#endif
}
