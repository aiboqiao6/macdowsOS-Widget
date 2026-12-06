#include "systemcontrols.h"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QXmlStreamReader>
#include <QStringList>
#include <algorithm>
#include <iterator>
#include <utility>
#include <QDesktopServices>
#include <QDir>
#include <QUuid>
#include <QUrl>
#include <QPointer>
#include <QThreadPool>
#include <QDateTime>
#include <QMutexLocker>
#include <chrono>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <bluetoothapis.h>
#include <bthdef.h>
#include <bthioctl.h>
#include <endpointvolume.h>
#include <highlevelmonitorconfigurationapi.h>
#include <mmdeviceapi.h>
#include <propkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <physicalmonitorenumerationapi.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <wbemidl.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <wlanapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#pragma comment(lib, "wlanapi.lib")
#pragma comment(lib, "dxva2.lib")
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "oleaut32.lib")
#endif
class BluetoothConnections {
public:
#ifdef Q_OS_WIN
    QHash<QString, winrt::Windows::Devices::Bluetooth::GenericAttributeProfile::GattSession> sessions;
    QHash<QString, winrt::Windows::Devices::Bluetooth::BluetoothLEDevice> devices;
    QHash<QString, qint64> connectionDeadlines;
    void closeLowEnergy(const QString &address) {
        auto session = sessions.find(address);
        if (session != sessions.end()) {
            auto value = session.value(); sessions.erase(session);
            try { value.MaintainConnection(false); value.Close(); } catch (...) {}
        }
        auto device = devices.find(address);
        if (device != devices.end()) {
            auto value = device.value(); devices.erase(device);
            try { value.Close(); } catch (...) {}
        }
    }
    ~BluetoothConnections() {
        for (auto &session : sessions) {
            try { session.MaintainConnection(false); session.Close(); } catch (...) {}
        }
        for (auto &device : devices) { try { device.Close(); } catch (...) {} }
    }
#endif
};
namespace {
bool bluetoothDeviceCommand(SystemControls::Command command) {
    return command == SystemControls::Command::ConnectBluetooth || command == SystemControls::Command::DisconnectBluetooth;
}
QThreadPool* systemControlPool() {
    struct Pool final : QThreadPool {
        Pool() {
            setMaxThreadCount(2);
            setExpiryTimeout(20000);
        }
    };
    // Keep slow system calls off the UI thread, including owner destruction.
    // Bound concurrency across controllers without occupying the power scan pool.
    static Pool pool;
    return &pool;
}
#ifdef Q_OS_WIN
using Microsoft::WRL::ComPtr;

bool activeDisplayClone() {
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS
        || pathCount < 2)
        return false;
    QVector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    QVector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount,
                           modes.data(), nullptr) != ERROR_SUCCESS)
        return false;
    for (UINT32 i = 0; i < pathCount; ++i) {
        const auto &source = paths[i].sourceInfo;
        for (UINT32 j = 0; j < i; ++j) {
            const auto &other = paths[j].sourceInfo;
            if (source.id == other.id && source.adapterId.LowPart == other.adapterId.LowPart
                && source.adapterId.HighPart == other.adapterId.HighPart)
                return true;
        }
    }
    return false;
}

// ABI used by the Windows policy client for system-wide output selection.
// Reference: File-New-Project/EarTrumpet Interop/MMDeviceAPI/IPolicyConfig.cs.
// All operations stay on systemControlPool(); device state is reread after a write.
struct __declspec(uuid("F8679F50-850A-41CF-9C72-430F290290C8")) AudioPolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Reserved1() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved2() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved3() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved4() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved5() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved6() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved7() = 0;
    virtual HRESULT STDMETHODCALLTYPE Reserved8() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(LPCWSTR, const PROPERTYKEY &, PROPVARIANT *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(LPCWSTR, const PROPERTYKEY &, const PROPVARIANT *) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(LPCWSTR, ERole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(LPCWSTR, BOOL) = 0;
};

HRESULT selectAudioOutput(IMMDeviceEnumerator *devices, const QString &id) {
    if (id.isEmpty()) return E_INVALIDARG;
    const auto name = id.toStdWString();
    ComPtr<IMMDevice> endpoint;
    HRESULT status = devices->GetDevice(name.c_str(), &endpoint);
    if (FAILED(status)) return status;
    DWORD state = 0;
    status = endpoint->GetState(&state);
    if (FAILED(status) || state != DEVICE_STATE_ACTIVE)
        return FAILED(status) ? status : HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
    ComPtr<IMMEndpoint> information;
    EDataFlow flow = eAll;
    status = endpoint.As(&information);
    if (FAILED(status)) return status;
    status = information->GetDataFlow(&flow);
    if (FAILED(status) || flow != eRender) return FAILED(status) ? status : E_INVALIDARG;
    constexpr CLSID policyClient{0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
    ComPtr<AudioPolicyConfig> policy;
    status = CoCreateInstance(policyClient, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&policy));
    if (FAILED(status)) return status;
    for (ERole role : {eConsole, eMultimedia, eCommunications}) {
        status = policy->SetDefaultEndpoint(name.c_str(), role);
        if (FAILED(status)) return status;
    }
    return S_OK;
}

class AudioOutputCallback final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
public:
    explicit AudioOutputCallback(std::function<void()> refresh) : m_refresh(std::move(refresh)) {}

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        return flow == eRender && role == eMultimedia ? refresh() : S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return refresh(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return refresh(); }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return refresh(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY key) override {
        return IsEqualPropertyKey(key, PKEY_Device_FriendlyName) ? refresh() : S_OK;
    }

private:
    HRESULT refresh() {
        m_refresh();
        return S_OK;
    }
    std::function<void()> m_refresh;
};

QString windowsError(DWORD code) {
    LPWSTR text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    QString result = text ? QString::fromWCharArray(text).trimmed() : QString::number(code);
    LocalFree(text);
    return result;
}
QString connectedWifiName() {
    using namespace winrt::Windows::Networking::Connectivity;
    try {
        const auto ssid = [](const ConnectionProfile &profile) -> QString {
            if (!profile || !profile.IsWlanConnectionProfile()
                || profile.GetNetworkConnectivityLevel() == NetworkConnectivityLevel::None)
                return {};
            if (const auto details = profile.WlanConnectionProfileDetails())
                return QString::fromWCharArray(details.GetConnectedSsid().c_str());
            return {};
        };
        const QString preferred = ssid(NetworkInformation::GetInternetConnectionProfile());
        if (!preferred.isEmpty())
            return preferred;
        for (const auto &profile : NetworkInformation::GetConnectionProfiles()) {
            const QString name = ssid(profile);
            if (!name.isEmpty())
                return name;
        }
    } catch (const winrt::hresult_error &) {
        // The WLAN interface state still reports whether an adapter is connected.
    }
    return {};
}

void savedWifiProfiles(HANDLE handle, const GUID &adapter, SystemControlSnapshot &state) {
    PWLAN_PROFILE_INFO_LIST profiles = nullptr;
    if (WlanGetProfileList(handle, &adapter, nullptr, &profiles) != ERROR_SUCCESS) return;
    for (DWORD index = 0; index < profiles->dwNumberOfItems && state.networks.size() < 80; ++index) {
        const auto &profile = profiles->ProfileInfo[index];
        const QString profileName = QString::fromWCharArray(profile.strProfileName);
        QString ssid;
        bool secure = true;
        LPWSTR document = nullptr;
        DWORD flags = 0, access = 0;
        // Never request WLAN_PROFILE_GET_PLAINTEXT_KEY. Only SSID and security mode are used.
        if (WlanGetProfile(handle, &adapter, profile.strProfileName, nullptr, &document, &flags, &access) == ERROR_SUCCESS) {
            QXmlStreamReader xml(QString::fromWCharArray(document));
            bool inSsid = false;
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement() && xml.name() == QStringLiteral("SSID")) inSsid = true;
                else if (xml.isEndElement() && xml.name() == QStringLiteral("SSID")) inSsid = false;
                else if (inSsid && xml.isStartElement() && xml.name() == QStringLiteral("name")) ssid = xml.readElementText();
                else if (xml.isStartElement() && xml.name() == QStringLiteral("authentication"))
                    secure = xml.readElementText().compare(QStringLiteral("open"), Qt::CaseInsensitive) != 0;
            }
            WlanFreeMemory(document);
        }
        if (ssid.isEmpty()) ssid = profileName;
        const auto duplicate = std::find_if(state.networks.cbegin(), state.networks.cend(),
            [&ssid](const DesktopNetwork &entry) { return entry.name == ssid; });
        if (duplicate != state.networks.cend()) continue;
        DesktopNetwork network{ssid, profileName, -1, secure, state.wifiConnected && state.wifiName == ssid};
        network.observed = false;
        state.networks.append(std::move(network));
    }
    WlanFreeMemory(profiles);
}

struct WifiScanEvent { GUID adapter; HANDLE complete; };
void WINAPI wifiScanNotification(PWLAN_NOTIFICATION_DATA data, PVOID context) {
    const auto scan = static_cast<WifiScanEvent *>(context);
    if (data && data->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM && data->InterfaceGuid == scan->adapter
        && (data->NotificationCode == wlan_notification_acm_scan_complete || data->NotificationCode == wlan_notification_acm_scan_fail))
        SetEvent(scan->complete);
}
void refreshWifiScan(HANDLE handle, const GUID &adapter) {
    static QMutex mutex;
    static QHash<QUuid, qint64> scans;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    {
        QMutexLocker lock(&mutex);
        const QUuid key(adapter);
        if (scans.contains(key) && now - scans.value(key) < 10000) return;
        scans.insert(key, now);
    }
    WifiScanEvent scan{adapter, CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    if (!scan.complete) { WlanScan(handle, &adapter, nullptr, nullptr, nullptr); return; }
    const DWORD registered = WlanRegisterNotification(handle, WLAN_NOTIFICATION_SOURCE_ACM, FALSE,
        wifiScanNotification, &scan, nullptr, nullptr);
    if (WlanScan(handle, &adapter, nullptr, nullptr, nullptr) == ERROR_SUCCESS && registered == ERROR_SUCCESS)
        WaitForSingleObject(scan.complete, 4000); // Native WLAN contract; runs only on the bounded worker pool.
    if (registered == ERROR_SUCCESS)
        WlanRegisterNotification(handle, WLAN_NOTIFICATION_SOURCE_NONE, FALSE, nullptr, nullptr, nullptr, nullptr);
    CloseHandle(scan.complete);
}

void wifi(SystemControlSnapshot &s, SystemControls::Command command, const QVariant &argument,
          bool readNetworks) {
    HANDLE handle = nullptr;
    DWORD version = 0;
    DWORD error = WlanOpenHandle(2, nullptr, &version, &handle);
    if (error != ERROR_SUCCESS) {
        s.networkError = windowsError(error);
        return;
    }
    struct Close {
        HANDLE h;
        ~Close() { WlanCloseHandle(h, nullptr); }
    } close{handle};
    PWLAN_INTERFACE_INFO_LIST interfaces = nullptr;
    error = WlanEnumInterfaces(handle, nullptr, &interfaces);
    if (error != ERROR_SUCCESS) {
        s.networkError = windowsError(error);
        return;
    }
    s.wifiConnectionKnown = true;
    bool readAnyNetworkList = false;
    for (DWORD index = 0; index < interfaces->dwNumberOfItems; ++index) {
        const auto &adapterInfo = interfaces->InterfaceInfo[index];
        const bool connected = adapterInfo.isState == wlan_interface_state_connected;
        if (!s.wifiAvailable || (connected && !s.wifiConnected))
            s.wifiAdapter = QString::fromWCharArray(adapterInfo.strInterfaceDescription);
        s.wifiAvailable = true;
        s.wifiConnected |= connected;
        s.wifiConnecting |= adapterInfo.isState == wlan_interface_state_associating
            || adapterInfo.isState == wlan_interface_state_discovering
            || adapterInfo.isState == wlan_interface_state_authenticating;
        s.wifiOn |= connected;
        DWORD size = 0;
        PVOID state = nullptr;
        if (command == SystemControls::Command::Wifi) {
            WLAN_PHY_RADIO_STATE radio{};
            radio.dwPhyIndex = 0;
            radio.dot11SoftwareRadioState =
                argument.toBool() ? dot11_radio_state_on : dot11_radio_state_off;
            error = WlanSetInterface(handle, &adapterInfo.InterfaceGuid,
                                     wlan_intf_opcode_radio_state, sizeof(radio), &radio, nullptr);
            if (error)
                s.error = windowsError(error);
        }
        if (command == SystemControls::Command::ConnectWifi) {
            const std::wstring profile = argument.toString().toStdWString();
            WLAN_CONNECTION_PARAMETERS params{};
            params.wlanConnectionMode = wlan_connection_mode_profile;
            params.strProfile = profile.c_str();
            params.dot11BssType = dot11_BSS_type_any;
            error = WlanConnect(handle, &adapterInfo.InterfaceGuid, &params, nullptr);
            if (error)
                s.error = windowsError(error);
        }
        if (command == SystemControls::Command::DisconnectWifi) {
            error = WlanDisconnect(handle, &adapterInfo.InterfaceGuid, nullptr);
            if (error)
                s.error = windowsError(error);
        }
        if (WlanQueryInterface(handle, &adapterInfo.InterfaceGuid, wlan_intf_opcode_radio_state,
                               nullptr, &size, &state, nullptr) == ERROR_SUCCESS) {
            const auto *radios = static_cast<WLAN_RADIO_STATE *>(state);
            for (DWORD i = 0; i < radios->dwNumberOfPhys; ++i)
                s.wifiOn |=
                    radios->PhyRadioState[i].dot11SoftwareRadioState == dot11_radio_state_on &&
                    radios->PhyRadioState[i].dot11HardwareRadioState == dot11_radio_state_on;
            WlanFreeMemory(state);
        }
        if (connected && s.wifiSignal < 0 &&
            WlanQueryInterface(handle, &adapterInfo.InterfaceGuid, wlan_intf_opcode_current_connection,
                               nullptr, &size, &state, nullptr) == ERROR_SUCCESS) {
            const auto *connection = static_cast<const WLAN_CONNECTION_ATTRIBUTES *>(state);
            s.wifiSignal = int(connection->wlanAssociationAttributes.wlanSignalQuality);
            WlanFreeMemory(state);
        }
        if (!readNetworks)
            continue;
        if (s.wifiOn) refreshWifiScan(handle, adapterInfo.InterfaceGuid);
        PWLAN_AVAILABLE_NETWORK_LIST list = nullptr;
        error = WlanGetAvailableNetworkList(
            handle, &adapterInfo.InterfaceGuid,
            WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_ADHOC_PROFILES |
                WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_MANUAL_HIDDEN_PROFILES,
            nullptr, &list);
        if (error == ERROR_SUCCESS) {
            readAnyNetworkList = true;
            for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
                const auto &n = list->Network[i];
                DesktopNetwork network;
                network.name = QString::fromUtf8(reinterpret_cast<const char *>(n.dot11Ssid.ucSSID),
                                                 n.dot11Ssid.uSSIDLength);
                if (network.name.isEmpty())
                    continue;
                network.profile = QString::fromWCharArray(n.strProfileName);
                network.signal = int(n.wlanSignalQuality);
                network.secure = n.bSecurityEnabled;
                network.connected = n.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED;
                if (network.connected && s.wifiName.isEmpty())
                    s.wifiName = network.name;
                auto existing = std::find_if(s.networks.begin(), s.networks.end(),
                    [&network](const DesktopNetwork &entry) { return entry.name == network.name; });
                if (existing != s.networks.end()) {
                    if (network.connected && !existing->connected)
                        *existing = network;
                } else if (s.networks.size() < 80) {
                    s.networks.append(network);
                }
            }
            WlanFreeMemory(list);
        } else if (s.networkError.isEmpty() || error == ERROR_ACCESS_DENIED) {
            s.wifiScanLimited = error == ERROR_ACCESS_DENIED;
            if (s.wifiScanLimited) savedWifiProfiles(handle, adapterInfo.InterfaceGuid, s);
            s.networkError = s.wifiScanLimited
                ? QStringLiteral("当前显示已保存网络；附近网络扫描受系统权限限制。")
                : windowsError(error);
        }
    }
    WlanFreeMemory(interfaces);
    if (readAnyNetworkList) {
        s.networkError.clear();
        s.wifiScanLimited = false;
    }
    if (s.wifiConnected) {
        const QString ssid = connectedWifiName();
        if (!ssid.isEmpty()) {
            s.wifiName = ssid;
            for (auto &network : s.networks) if (network.name == ssid) network.connected = true;
        }
    }
    std::stable_sort(s.networks.begin(), s.networks.end(), [](const auto &a, const auto &b) {
        return a.connected != b.connected ? a.connected > b.connected : a.signal > b.signal;
    });
    if (!s.wifiAvailable)
        s.networkError = QStringLiteral("未检测到 Wi-Fi 适配器");
}
template <typename Operation>
auto bluetoothResult(Operation operation) {
    if (operation.wait_for(std::chrono::seconds(5)) == winrt::Windows::Foundation::AsyncStatus::Started) {
        operation.Cancel();
        winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    }
    return operation.GetResults();
}

DWORD disconnectBluetoothLink(ULONGLONG address) {
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) return GetLastError();
    DWORD result = ERROR_NOT_FOUND;
    do {
        DWORD returned = 0;
        if (DeviceIoControl(radio, IOCTL_BTH_DISCONNECT_DEVICE, &address, sizeof(address), nullptr, 0, &returned, nullptr))
            result = ERROR_SUCCESS;
        else if (result != ERROR_SUCCESS)
            result = GetLastError();
        CloseHandle(radio);
    } while (BluetoothFindNextRadio(find, &radio));
    BluetoothFindRadioClose(find);
    return result;
}

DWORD connectClassicBluetooth(ULONGLONG address) {
    BLUETOOTH_FIND_RADIO_PARAMS params{sizeof(params)};
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) return GetLastError();
    DWORD result = ERROR_NOT_FOUND;
    do {
        BLUETOOTH_DEVICE_INFO info{}; info.dwSize = sizeof(info); info.Address.ullLong = address;
        if (BluetoothGetDeviceInfo(radio, &info) == ERROR_SUCCESS && (info.fAuthenticated || info.fRemembered)) {
            if (info.fConnected) { result = ERROR_SUCCESS; CloseHandle(radio); break; }
            GUID services[64]{}; DWORD count = DWORD(std::size(services));
            const DWORD status = BluetoothEnumerateInstalledServices(radio, &info, &count, services);
            if (status == ERROR_SUCCESS) {
                result = ERROR_NOT_SUPPORTED;
                for (DWORD i = 0; i < qMin(count, DWORD(std::size(services))); ++i) {
                    // Reconnect only device profiles; do not enable PAN, object transfer or arbitrary services.
                    const DWORD profile = services[i].Data1;
                    const GUID standard{profile, 0x0000, 0x1000, {0x80,0x00,0x00,0x80,0x5f,0x9b,0x34,0xfb}};
                    if (services[i] != standard || (profile != 0x1108 && profile != 0x110a && profile != 0x110b
                        && profile != 0x111e && profile != 0x1124)) continue;
                    // Rebind an installed profile only while this paired device is disconnected.
                    BluetoothSetServiceState(radio, &info, &services[i], BLUETOOTH_SERVICE_DISABLE);
                    const DWORD enabled = BluetoothSetServiceState(radio, &info, &services[i], BLUETOOTH_SERVICE_ENABLE);
                    if (enabled == ERROR_SUCCESS) result = ERROR_SUCCESS;
                    else {
                        BluetoothSetServiceState(radio, &info, &services[i], BLUETOOTH_SERVICE_ENABLE);
                        if (result != ERROR_SUCCESS) result = enabled;
                    }
                }
            } else result = status;
        }
        CloseHandle(radio);
    } while (BluetoothFindNextRadio(find, &radio));
    BluetoothFindRadioClose(find);
    return result;
}

void changeBluetoothDevice(SystemControlSnapshot &state, SystemControls::Command command,
                           const QString &requestedId, const QVector<PowerDevices::Device> &paired,
                           BluetoothConnections &connections) {
    const QString address = PowerDevices::normalizedBluetoothAddress(requestedId);
    auto found = paired.cend();
    for (auto it = paired.cbegin(); it != paired.cend(); ++it)
        if (it->paired && it->bluetoothAddress == address && (found == paired.cend() || (found->lowEnergy && !it->lowEnergy))) found = it;
    if (address.isEmpty() || found == paired.cend()) {
        state.bluetoothError = QStringLiteral("设备尚未配对或已被移除，请先在蓝牙设置中配对。"); return;
    }
    bool valid = false; const auto numeric = address.toULongLong(&valid, 16);
    if (!valid) { state.bluetoothError = QStringLiteral("蓝牙设备地址无效"); return; }
    try {
        if (command == SystemControls::Command::DisconnectBluetooth) {
            connections.connectionDeadlines.remove(address);
            connections.closeLowEnergy(address);
            const DWORD result = disconnectBluetoothLink(numeric);
            if (result != ERROR_SUCCESS && result != ERROR_NOT_CONNECTED && result != ERROR_CONNECTION_INVALID && found->connected)
                state.bluetoothError = QStringLiteral("无法断开%1：%2").arg(found->name, windowsError(result));
        } else if (found->lowEnergy) {
            using namespace winrt::Windows::Devices::Bluetooth;
            using namespace winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
            const auto addressType = found->randomAddress ? BluetoothAddressType::Random : BluetoothAddressType::Public;
            auto device = bluetoothResult(BluetoothLEDevice::FromBluetoothAddressAsync(numeric, addressType));
            if (!device) { state.bluetoothError = QStringLiteral("无法访问%1").arg(found->name); return; }
            auto session = bluetoothResult(GattSession::FromDeviceIdAsync(device.BluetoothDeviceId()));
            if (!session || !session.CanMaintainConnection()) {
                device.Close(); state.bluetoothError = QStringLiteral("此设备未提供可连接的蓝牙 LE 会话"); return;
            }
            connections.closeLowEnergy(address);
            session.MaintainConnection(true);
            connections.devices.insert(address, device);
            connections.sessions.insert(address, session);
            connections.connectionDeadlines.insert(address, QDateTime::currentMSecsSinceEpoch() + 10000);
        } else {
            const DWORD result = connectClassicBluetooth(numeric);
            if (result == ERROR_SUCCESS && !found->connected)
                connections.connectionDeadlines.insert(address, QDateTime::currentMSecsSinceEpoch() + 10000);
            else if (result != ERROR_SUCCESS)
                state.bluetoothError = QStringLiteral("无法连接%1：%2").arg(found->name, windowsError(result));
        }
    } catch (const winrt::hresult_error &error) {
        state.bluetoothError = QStringLiteral("蓝牙操作失败：%1").arg(QString::fromWCharArray(error.message().c_str()));
    }
}

void bluetooth(SystemControlSnapshot &s, SystemControls::Command command,
               const QVariant &argument, BluetoothConnections &connections) {
    try {
        using namespace winrt::Windows::Devices::Radios;
        for (auto radio : Radio::GetRadiosAsync().get())
            if (radio.Kind() == RadioKind::Bluetooth) {
                s.bluetoothAvailable = true;
                if (command == SystemControls::Command::Bluetooth) {
                    auto result =
                        radio.SetStateAsync(argument.toBool() ? RadioState::On : RadioState::Off)
                            .get();
                    if (result != RadioAccessStatus::Allowed)
                        s.error = QStringLiteral("Windows 未允许控制蓝牙，请在蓝牙设置中调整。");
                }
                s.bluetoothOn |= radio.State() == RadioState::On;
            }
    } catch (const winrt::hresult_error &e) {
        s.bluetoothError = QString::fromWCharArray(e.message().c_str());
    }
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
    search.dwSize = sizeof(search);
    search.fReturnAuthenticated = TRUE;
    search.fReturnConnected = TRUE;
    search.fReturnRemembered = TRUE;
    search.fIssueInquiry = FALSE;
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    auto find = BluetoothFindFirstDevice(&search, &info);
    if (find) {
        do {
            DesktopDevice device;
            device.id = QString::number(info.Address.ullLong, 16);
            device.name = QString::fromWCharArray(info.szName);
            device.connected = info.fConnected;
            device.iconKind = PowerDevices::bluetoothIconKind(device.name, info.ulClassofDevice);
            if (!device.name.isEmpty())
                s.devices.append(device);
            info.dwSize = sizeof(info);
        } while (s.devices.size() < 50 && BluetoothFindNextDevice(find, &info));
        BluetoothFindDeviceClose(find);
    }
    auto paired = PowerDevices::pairedBluetoothDevices();
    if (bluetoothDeviceCommand(command)) {
        if (s.bluetoothOn) changeBluetoothDevice(s, command, argument.toString(), paired, connections);
        else s.bluetoothError = QStringLiteral("请先打开蓝牙");
        // Never display a requested state as if it were a confirmed connection.
        paired = PowerDevices::pairedBluetoothDevices();
    }
    for (const auto &endpoint : paired) {
        const auto existing = std::find_if(s.devices.begin(), s.devices.end(), [&endpoint](const auto &entry) {
            return PowerDevices::normalizedBluetoothAddress(entry.id) == endpoint.bluetoothAddress;
        });
        if (existing != s.devices.end()) {
            existing->name = endpoint.name;
            existing->connected = endpoint.connected;
            existing->battery = endpoint.connected ? endpoint.level : -1;
            if (existing->iconKind == 4) existing->iconKind = endpoint.iconKind;
        } else if (s.devices.size() < 64) {
            DesktopDevice device{endpoint.bluetoothAddress, endpoint.name, endpoint.connected,
                                 endpoint.connected ? endpoint.level : -1};
            device.iconKind = endpoint.iconKind;
            s.devices.append(device);
        }
    }
    for (auto &device : s.devices) {
        const auto address = PowerDevices::normalizedBluetoothAddress(device.id);
        const auto cached = connections.devices.constFind(address);
        if (cached == connections.devices.cend())
            continue;
        using namespace winrt::Windows::Devices::Bluetooth;
        using DeviceAbi = winrt::impl::abi_t<IBluetoothLEDevice>;
        const auto abi = reinterpret_cast<DeviceAbi *>(winrt::get_abi(cached.value()));
        int32_t status = int32_t(BluetoothConnectionStatus::Disconnected);
        if (FAILED(abi->get_ConnectionStatus(&status))) {
            // The OS can remove a device while its cached session is still present.
            // Drop it and keep the connection status from the current enumeration.
            connections.closeLowEnergy(address);
            connections.connectionDeadlines.remove(address);
            continue;
        }
        device.connected = status == int32_t(BluetoothConnectionStatus::Connected);
        if (!device.connected && connections.sessions.contains(address)
            && !connections.connectionDeadlines.contains(address))
            connections.connectionDeadlines.insert(address, QDateTime::currentMSecsSinceEpoch() + 10000);
    }
    // Bound both classic and LE requests, including devices removed during a connection attempt.
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto pendingAddresses = connections.connectionDeadlines.keys();
    for (const auto &address : pendingAddresses) {
        auto device = std::find_if(s.devices.begin(), s.devices.end(), [&address](const auto &entry) {
            return PowerDevices::normalizedBluetoothAddress(entry.id) == address;
        });
        if (device != s.devices.end() && device->connected) {
            connections.connectionDeadlines.remove(address);
        } else if (connections.connectionDeadlines.value(address) > now) {
            if (device != s.devices.end()) device->connecting = true;
        } else {
            connections.connectionDeadlines.remove(address);
            connections.closeLowEnergy(address);
            if (s.bluetoothOn && s.bluetoothError.isEmpty())
                s.bluetoothError = QStringLiteral("%1未响应连接请求，请确认设备已打开且在附近。")
                    .arg(device == s.devices.end() ? address : device->name);
        }
    }
    if (!s.bluetoothOn) {
        connections.connectionDeadlines.clear();
        for (auto &session : connections.sessions) { try { session.MaintainConnection(false); session.Close(); } catch (...) {} }
        connections.sessions.clear();
        for (auto &device : connections.devices) { try { device.Close(); } catch (...) {} }
        connections.devices.clear();
    }
    std::stable_sort(s.devices.begin(), s.devices.end(), [](const auto &a, const auto &b) {
        return a.connected != b.connected ? a.connected : a.connecting != b.connecting ? a.connecting : a.name.localeAwareCompare(b.name) < 0;
    });
    if (!s.bluetoothAvailable && s.bluetoothError.isEmpty())
        s.bluetoothError = QStringLiteral("未检测到蓝牙适配器");
}
QString audioEndpointId(IMMDevice *device) {
    LPWSTR value = nullptr;
    const HRESULT result = device->GetId(&value);
    const QString id = SUCCEEDED(result) ? QString::fromWCharArray(value) : QString{};
    CoTaskMemFree(value);
    return id;
}

void audio(SystemControlSnapshot &s, SystemControls::Command command, const QVariant &argument,
           bool reuseOutputs) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator)))) {
        s.outputs.clear();
        s.audioError = QStringLiteral("无法访问声音设备");
        return;
    }
    if (command == SystemControls::Command::AudioOutput) {
        const HRESULT selected = selectAudioOutput(enumerator.Get(), argument.toString());
        if (FAILED(selected))
            s.audioError = QStringLiteral("无法切换声音输出：%1").arg(windowsError(DWORD(selected)));
    }
    ComPtr<IMMDevice> endpoint;
    HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint);
    QString current;
    if (SUCCEEDED(hr)) {
        current = audioEndpointId(endpoint.Get());
        ComPtr<IAudioEndpointVolume> volume;
        if (SUCCEEDED(endpoint->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                         reinterpret_cast<void **>(volume.GetAddressOf())))) {
            s.audioAvailable = true;
            if (command == SystemControls::Command::Volume) {
                const int level = qBound(0, argument.toInt(), 100);
                hr = volume->SetMasterVolumeLevelScalar(level / 100.f, nullptr);
                if (SUCCEEDED(hr) && level > 0) {
                    BOOL muted = FALSE;
                    if (SUCCEEDED(volume->GetMute(&muted)) && muted)
                        hr = volume->SetMute(FALSE, nullptr);
                }
            }
            if (command == SystemControls::Command::Mute)
                hr = volume->SetMute(argument.toBool(), nullptr);
            if (FAILED(hr))
                s.error = QStringLiteral("声音设备拒绝了控制请求");
            float level = 0;
            BOOL muted = FALSE;
            volume->GetMasterVolumeLevelScalar(&level);
            volume->GetMute(&muted);
            s.volume = qRound(level * 100);
            s.muted = muted;
        }
    }
    // The selected output has its own change notifications. A drag only needs
    // the endpoint volume unless the default endpoint changed in the meantime.
    if (reuseOutputs && s.audioAvailable && std::any_of(s.outputs.cbegin(), s.outputs.cend(),
            [&current](const auto &output) { return output.current && output.id == current; }))
        return;
    s.outputs.clear();
    ComPtr<IMMDeviceCollection> outputs;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs))) {
        UINT count = 0;
        outputs->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> device;
            if (FAILED(outputs->Item(i, &device)))
                continue;
            DesktopAudioOutput out;
            out.id = audioEndpointId(device.Get());
            if (out.id.isEmpty())
                continue;
            out.current = out.id == current;
            ComPtr<IPropertyStore> props;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT name;
                PropVariantInit(&name);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) &&
                    name.vt == VT_LPWSTR)
                    out.name = QString::fromWCharArray(name.pwszVal);
                PropVariantClear(&name);
            }
            s.outputs.append(out);
        }
    }
    if (!s.audioAvailable)
        s.audioError = QStringLiteral("没有可用的声音输出");
}
struct WmiValue final : VARIANT {
    WmiValue() { VariantInit(this); }
    ~WmiValue() { VariantClear(this); }
    WmiValue(const WmiValue &) = delete;
    WmiValue &operator=(const WmiValue &) = delete;
};

ComPtr<IEnumWbemClassObject> queryWmi(IWbemServices *services, const wchar_t *statement) {
    const auto language = SysAllocString(L"WQL");
    const auto query = SysAllocString(statement);
    ComPtr<IEnumWbemClassObject> rows;
    services->ExecQuery(language, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                        nullptr, &rows);
    SysFreeString(query);
    SysFreeString(language);
    return rows;
}

ComPtr<IWbemClassObject> nextWmiRow(IEnumWbemClassObject *rows, const QDeadlineTimer &deadline) {
    ComPtr<IWbemClassObject> row;
    ULONG count = 0;
    if (rows && !deadline.hasExpired())
        rows->Next(long(deadline.remainingTime()), 1, &row, &count);
    return row;
}

QString wmiString(IWbemClassObject *row, const wchar_t *property) {
    WmiValue value;
    return SUCCEEDED(row->Get(property, 0, &value, nullptr, nullptr)) && value.vt == VT_BSTR
        ? QString::fromWCharArray(value.bstrVal) : QString{};
}

int wmiBrightness(IWbemClassObject *row) {
    WmiValue value;
    if (FAILED(row->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr)))
        return -1;
    return value.vt == VT_UI1 && value.bVal <= 100 ? value.bVal : -1;
}

QString wmiMonitorPath(const QString &className, QString instance) {
    instance.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    instance.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return className + QStringLiteral(".InstanceName=\"") + instance + QLatin1Char('"');
}

ComPtr<IWbemClassObject> wmiObject(IWbemServices *services, const QString &path) {
    const auto objectPath = SysAllocString(reinterpret_cast<const wchar_t *>(path.utf16()));
    ComPtr<IWbemClassObject> object;
    services->GetObject(objectPath, 0, nullptr, &object, nullptr);
    SysFreeString(objectPath);
    return object;
}

bool setWmiBrightness(IWbemServices *services, const QString &instance, int level) {
    const QString className = QStringLiteral("WmiMonitorBrightnessMethods");
    const QString path = wmiMonitorPath(className, instance);
    const auto monitor = wmiObject(services, path);
    WmiValue active;
    if (!monitor || FAILED(monitor->Get(L"Active", 0, &active, nullptr, nullptr)) ||
        active.vt != VT_BOOL || active.boolVal != VARIANT_TRUE)
        return false;

    const auto cls = wmiObject(services, className);
    ComPtr<IWbemClassObject> inDef, in, result;
    if (!cls || FAILED(cls->GetMethod(L"WmiSetBrightness", 0, &inDef, nullptr)) ||
        FAILED(inDef->SpawnInstance(0, &in)))
        return false;

    WmiValue timeout, brightness, returnValue;
    timeout.vt = VT_I4;
    timeout.lVal = 0;
    brightness.vt = VT_UI1;
    brightness.bVal = BYTE(level);
    if (FAILED(in->Put(L"Timeout", 0, &timeout, 0)) ||
        FAILED(in->Put(L"Brightness", 0, &brightness, 0)))
        return false;

    const auto objectPath = SysAllocString(reinterpret_cast<const wchar_t *>(path.utf16()));
    const auto methodName = SysAllocString(L"WmiSetBrightness");
    const auto hr = services->ExecMethod(objectPath, methodName, 0, nullptr, in.Get(), &result, nullptr);
    SysFreeString(methodName);
    SysFreeString(objectPath);
    return SUCCEEDED(hr) && result &&
        SUCCEEDED(result->Get(L"ReturnValue", 0, &returnValue, nullptr, nullptr)) &&
        ((returnValue.vt == VT_I4 && returnValue.lVal == 0) ||
         (returnValue.vt == VT_UI4 && returnValue.ulVal == 0));
}


QString monitorInstanceId(const wchar_t *interfacePath) {
    const HDEVINFO devices = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devices == INVALID_HANDLE_VALUE)
        return {};

    SP_DEVICE_INTERFACE_DATA interfaceData{};
    interfaceData.cbSize = sizeof(interfaceData);
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof(device);
    QString result;
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    if (SetupDiOpenDeviceInterfaceW(devices, interfacePath, 0, &interfaceData)) {
        // With a null detail buffer, SetupAPI still fills the optional device data.
        SetupDiGetDeviceInterfaceDetailW(devices, &interfaceData, nullptr, 0, nullptr, &device);
        if (SetupDiGetDeviceInstanceIdW(devices, &device, instance, DWORD(std::size(instance)), nullptr))
            result = QString::fromWCharArray(instance);
    }
    SetupDiDestroyDeviceInfoList(devices);
    return result;
}

struct BrightnessMonitor {
    HMONITOR handle = nullptr;
    QString screen;
    QStringList instanceIds;
    QStringList interfaces;
};

BrightnessMonitor brightnessMonitor(const QString &screen) {
    BrightnessMonitor result;
    if (screen.isEmpty()) {
        result.handle = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
    } else {
        result.screen = screen;
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR handle, HDC, LPRECT, LPARAM data) -> BOOL {
            auto &match = *reinterpret_cast<BrightnessMonitor *>(data);
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(handle, &info) &&
                match.screen.compare(QString::fromWCharArray(info.szDevice), Qt::CaseInsensitive) == 0) {
                match.handle = handle;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&result));
    }
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!result.handle || !GetMonitorInfoW(result.handle, &info))
        return {};
    result.screen = QString::fromWCharArray(info.szDevice);
    for (DWORD index = 0;; ++index) {
        DISPLAY_DEVICEW monitor{};
        monitor.cb = sizeof(monitor);
        if (!EnumDisplayDevicesW(info.szDevice, index, &monitor, EDD_GET_DEVICE_INTERFACE_NAME))
            break;
        if (!(monitor.StateFlags & DISPLAY_DEVICE_ACTIVE) || !monitor.DeviceID[0])
            continue;
        result.interfaces.append(QString::fromWCharArray(monitor.DeviceID));
        const QString instance = monitorInstanceId(monitor.DeviceID);
        if (!instance.isEmpty())
            result.instanceIds.append(instance);
    }
    return result;
}

bool matchesWmiMonitor(const QString &name, const QStringList &deviceIds) {
    for (const QString &id : deviceIds) {
        if (name.compare(id, Qt::CaseInsensitive) == 0)
            return true;
        // WMI also exposes the PnP instance with a numeric provider suffix such as "_0".
        if (name.startsWith(id + u'_', Qt::CaseInsensitive)) {
            const auto suffix = QStringView(name).sliced(id.size() + 1);
            if (!suffix.isEmpty() && std::all_of(suffix.begin(), suffix.end(),
                [](QChar digit) { return digit >= u'0' && digit <= u'9'; }))
                return true;
        }
    }
    return false;
}

void display(SystemControlSnapshot &s, SystemControls::Command command, const QVariant &argument,
             const QString &targetId, const QString &screen) {
    const QString previousId = std::exchange(s.brightnessId, {});
    s.brightness = 0;
    const auto monitor = brightnessMonitor(screen);
    const bool write = command == SystemControls::Command::Brightness;
    const int target = qBound(0, argument.toInt(), 100);
    const auto canWrite = [&] {
        return write && (targetId.isEmpty() || targetId.compare(s.brightnessId, Qt::CaseInsensitive) == 0);
    };

    ComPtr<IWbemLocator> locator;
    ComPtr<IWbemServices> services;
    if (!monitor.instanceIds.isEmpty() &&
        SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&locator)))) {
        BSTR space = SysAllocString(L"ROOT\\WMI");
        const HRESULT hr = locator->ConnectServer(space, nullptr, nullptr, nullptr, 0, nullptr,
                                                   nullptr, &services);
        SysFreeString(space);
        if (SUCCEEDED(hr)) {
            CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                              EOAC_NONE);
            const auto rows = queryWmi(services.Get(),
                L"SELECT CurrentBrightness,InstanceName FROM WmiMonitorBrightness WHERE Active=TRUE");
            const QDeadlineTimer deadline(600);
            QString instance;
            int matches = 0;
            while (const auto row = nextWmiRow(rows.Get(), deadline)) {
                const QString name = wmiString(row.Get(), L"InstanceName");
                const int level = wmiBrightness(row.Get());
                if (level < 0 || !matchesWmiMonitor(name, monitor.instanceIds))
                    continue;
                ++matches;
                const QString id = "wmi:" + name;
                const bool matchesPrevious = id.compare(previousId, Qt::CaseInsensitive) == 0;
                if (matches == 1 || matchesPrevious) {
                    instance = name;
                    s.brightnessAvailable = true;
                    s.brightness = level;
                    s.brightnessId = id;
                }
                if (matchesPrevious)
                    break;
            }
            if (matches > 1 && s.brightnessId.compare(previousId, Qt::CaseInsensitive) != 0) {
                s.brightnessAvailable = false;
                s.brightness = 0;
                s.brightnessId.clear();
            }
            if (s.brightnessAvailable && canWrite()) {
                if (setWmiBrightness(services.Get(), instance, target)) {
                    const auto updated = wmiObject(services.Get(),
                        wmiMonitorPath(QStringLiteral("WmiMonitorBrightness"), instance));
                    if (updated) {
                        const int actual = wmiBrightness(updated.Get());
                        if (actual >= 0)
                            s.brightness = actual;
                    }
                } else {
                    s.error = QStringLiteral("显示器拒绝亮度调整");
                }
            }
        }
    }
    if (!s.brightnessAvailable && monitor.handle) {
        DWORD count = 0;
        if (GetNumberOfPhysicalMonitorsFromHMONITOR(monitor.handle, &count) && count == 1) {
            PHYSICAL_MONITOR physical{};
            if (GetPhysicalMonitorsFromHMONITOR(monitor.handle, count, &physical)) {
                DWORD lo = 0, value = 0, hi = 0;
                if (GetMonitorBrightness(physical.hPhysicalMonitor, &lo, &value, &hi) && hi > lo) {
                    s.brightnessAvailable = true;
                    s.brightness = qRound((qBound(lo, value, hi) - lo) * 100. / (hi - lo));
                    s.brightnessId = "ddc:" + monitor.screen + "|" +
                        monitor.interfaces.join(u'|') + "|" +
                        QString::fromWCharArray(physical.szPhysicalMonitorDescription);
                    if (canWrite()) {
                        const DWORD desired = lo + DWORD(qRound64(target * double(hi - lo) / 100.));
                        if (SetMonitorBrightness(physical.hPhysicalMonitor, desired))
                            s.brightness = qRound((desired - lo) * 100. / (hi - lo));
                        else
                            s.error = QStringLiteral("DDC/CI 亮度调整失败");
                    }
                }
                DestroyPhysicalMonitors(count, &physical);
            }
        }
    }
    if (write && !targetId.isEmpty() && !canWrite())
        s.error = QStringLiteral("显示器已更改，请重试亮度调整");
    if (!s.brightnessAvailable)
        s.displayError =
            QStringLiteral("此显示器未提供可控制的亮度接口。可使用显示器按钮或系统显示设置。");
}
#endif
} // namespace
SystemControlSnapshot SystemControls::perform(
    Request request, SystemControlSnapshot state, const std::shared_ptr<std::atomic_bool>& alive,
    const std::shared_ptr<BluetoothConnections>& connections) {
    const auto cancelled = [&] { return !alive->load(std::memory_order_relaxed); };
    if (cancelled()) return state;
    state.error.clear();
#ifdef Q_OS_WIN
    SYSTEM_POWER_STATUS power{};
    const bool powerAvailable = GetSystemPowerStatus(&power);
    state.batteryPresenceKnown = powerAvailable && power.BatteryFlag != 255;
    state.hasBattery = state.batteryPresenceKnown && !(power.BatteryFlag & 128);
    state.battery = state.hasBattery && power.BatteryLifePercent <= 100
        ? power.BatteryLifePercent : -1;
    state.charging = state.hasBattery && (power.BatteryFlag & 8);
    state.acPowerKnown = powerAvailable && power.ACLineStatus <= 1;
    state.acPower = state.acPowerKnown && power.ACLineStatus == 1;
    state.displayMirroring = activeDisplayClone();
    state.energySaverKnown = powerAvailable && power.SystemStatusFlag <= 1;
    state.energySaverActive = state.energySaverKnown && power.SystemStatusFlag == 1;
    state.remainingMinutes = state.hasBattery && state.acPowerKnown && !state.acPower
            && !state.charging && power.BatteryLifeTime != DWORD(-1)
        ? int(power.BatteryLifeTime / 60) : -1;

    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Close {
            ~Close() { winrt::uninit_apartment(); }
        } close;
        if (cancelled()) return state;
        if (request.fields & 1) {
            state.wifiAvailable = state.wifiOn = state.wifiConnected = state.wifiConnectionKnown = false;
            state.wifiConnecting = false;
            state.wifiSignal = -1;
            state.wifiName.clear();
            state.wifiAdapter.clear();
            state.networkError.clear();
            if (request.readWifiNetworks) {
                state.wifiScanLimited = false;
                state.networks.clear();
            } else {
                for (auto &network : state.networks) network.connected = false;
            }
            wifi(state, request.command, request.argument, request.readWifiNetworks);
            if (!state.wifiOn) state.networks.clear();
        }
        if (cancelled()) return state;
        if (request.fields & 2) {
            state.bluetoothAvailable = state.bluetoothOn = false;
            state.bluetoothError.clear();
            state.devices.clear();
            bluetooth(state, request.command, request.argument, *connections);
        }
        if (cancelled()) return state;
        if (!state.initialized || request.command != Command::Brightness) {
            state.audioAvailable = false;
            state.volume = 0;
            state.muted = false;
            state.audioError.clear();
            audio(state, request.command, request.argument,
                  state.initialized && request.command == Command::Volume);
        }
        if (cancelled()) return state;
        if (request.fields & 4) {
            state.brightnessAvailable = false;
            state.displayError.clear();
            display(state, request.command, request.argument, request.brightnessId, request.brightnessScreen);
        }
        if (cancelled()) return state;
    } catch (const winrt::hresult_error &e) {
        state.error = QString::fromWCharArray(e.message().c_str());
    } catch (...) {
        state.error = QStringLiteral("系统服务暂时不可用");
    }
    state.bluetoothConnecting = !connections->connectionDeadlines.isEmpty();
#endif
    state.initialized = true;
    return state;
}
void SystemControlSnapshot::mergeDevicePower(const QVector<PowerDevices::Device>& readings) {
    devices.removeIf([](const DesktopDevice& device) { return device.fromPowerSnapshot; });
    for (auto& device : devices) device.battery = -1;
    if (!bluetoothOn) return;
    QHash<QString, qsizetype> positions;
    for (qsizetype i = 0; i < devices.size(); ++i) {
        const auto address = PowerDevices::normalizedBluetoothAddress(devices[i].id);
        if (!address.isEmpty()) positions.insert(address, i);
    }
    for (const auto& power : PowerDevices::mergeDeviceReadings(readings, 64, false)) {
        if (power.bluetoothAddress.isEmpty() || (!power.connected && !power.paired)) continue;
        const auto found = positions.constFind(power.bluetoothAddress);
        if (found != positions.cend()) {
            auto& device = devices[*found];
            // The fresh native connection status wins over cached power metadata.
            if (device.connected && power.connected) device.battery = power.level;
            if (device.iconKind == 4) device.iconKind = power.iconKind;
        } else if (devices.size() < 50) {
            DesktopDevice device{power.bluetoothAddress, power.name, power.connected,
                                 power.connected ? power.level : -1};
            device.fromPowerSnapshot = true;
            device.iconKind = power.iconKind;
            positions.insert(power.bluetoothAddress, devices.size());
            devices.append(device);
        }
    }
}

QString SystemControlSnapshot::batteryPercentage() const {
    if (!hasBattery || battery < 0 || battery > 100)
        return {};
    return QString::number(battery) + '%';
}

QString SystemControlSnapshot::wifiStatus() const {
    if (!wifiAvailable)
        return QStringLiteral("不可用");
    if (!wifiOn)
        return QStringLiteral("关闭");
    if (!wifiName.isEmpty())
        return wifiName;
    if (wifiConnected)
        return QStringLiteral("已连接");
    return wifiConnectionKnown || networkError.isEmpty()
        ? QStringLiteral("未连接") : QStringLiteral("状态受限");
}
#ifdef Q_OS_WIN
class SystemControls::AudioOutputNotifications {
public:
    explicit AudioOutputNotifications(SystemControls *model) {
        if (FAILED(m_apartment) && m_apartment != RPC_E_CHANGED_MODE)
            return;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    IID_PPV_ARGS(&m_devices))))
            return;
        m_callback = Microsoft::WRL::Make<AudioOutputCallback>(
            [app = QCoreApplication::instance(), owner = QPointer<SystemControls>(model),
             queued = std::make_shared<std::atomic_bool>(false)] {
                if (queued->exchange(true))
                    return;
                // Core Audio calls on a native thread. The model is read only on the Qt thread.
                const bool posted = QMetaObject::invokeMethod(app, [owner, queued] {
                    queued->store(false);
                    if (owner && owner->m_poll.isActive())
                        owner->request();
                }, Qt::QueuedConnection);
                if (!posted)
                    queued->store(false);
            });
        if (m_callback && FAILED(m_devices->RegisterEndpointNotificationCallback(m_callback.Get())))
            m_callback.Reset();
    }

    ~AudioOutputNotifications() {
        if (m_callback)
            m_devices->UnregisterEndpointNotificationCallback(m_callback.Get());
        m_callback.Reset();
        m_devices.Reset();
        if (SUCCEEDED(m_apartment))
            CoUninitialize();
    }

private:
    const HRESULT m_apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<IMMDeviceEnumerator> m_devices;
    ComPtr<AudioOutputCallback> m_callback;
};
#endif

SystemControls::SystemControls(QObject *parent, Backend backend, PowerSource powerSource)
    : QObject(parent), m_bluetoothConnections(std::make_shared<BluetoothConnections>()),
      m_backend(std::move(backend)), m_powerSource(std::move(powerSource)) {
    if (!m_backend && !m_powerSource)
        m_powerSource = [](int maximumAgeMs) { return PowerDevices::requestDeviceSnapshot(maximumAgeMs); };
    connect(&m_powerWatcher, &QFutureWatcherBase::finished, this, [this] {
        if (m_powerGeneration != m_radioGeneration) {
            refreshDevicePower();
            return;
        }
        m_devicePower = m_powerWatcher.result();
        const auto previous = m_state.devices;
        m_state.mergeDevicePower(m_devicePower);
        if (previous != m_state.devices) emit changed();
    });
    m_poll.setInterval(15000);
    m_poll.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_poll, &QTimer::timeout, this, [this] { request(); });
    connect(&m_watcher, &QFutureWatcherBase::finished, this, [this] {
        const bool wasInitialized = m_state.initialized;
        const bool wasBluetoothOn = m_state.bluetoothOn;
        auto result = m_watcher.result();
        m_activeBluetoothId.clear();
        if (m_activeBrightnessGeneration != m_brightnessGeneration) {
            result.brightnessAvailable = m_state.brightnessAvailable;
            result.brightness = m_state.brightness;
            result.brightnessId = m_state.brightnessId;
            result.displayError = m_state.displayError;
        }
        m_state = std::move(result);
        m_activeSliderWrite = {Command::Refresh, {}};
        if (wasInitialized && wasBluetoothOn != m_state.bluetoothOn && m_activeCommand != Command::Bluetooth) {
            ++m_radioGeneration;
            m_devicePower.clear();
            m_forceDevicePower = true;
        }
        if (m_activeCommand == Command::Bluetooth && m_activeRadioGeneration == m_radioGeneration)
            m_radioRequestPending = false;
        if (m_powerSource) m_state.mergeDevicePower(m_devicePower);
        synchronizePolling();
        const QPointer<SystemControls> owner(this);
        const QString error = m_state.error;
        emit changed();
        if (!owner) return;
        refreshDevicePower();
        if (!owner) return;
        if (!error.isEmpty()) {
            emit failed(error);
            if (!owner) return;
        }
        // Keep result observers' reentrant requests in the same coalescing queue.
        if (!m_pending.isEmpty()) start(m_pending.dequeue());
        else m_workActive = false;
    });
}
void SystemControls::refreshDevicePower() {
    if (!m_powerSource || !m_details || m_detail != "bluetooth" || !m_state.bluetoothOn
        || m_powerWatcher.isRunning() || m_radioRequestPending) return;
    // Do not hold volume/radio refreshes behind slow device discovery.
    m_powerGeneration = m_radioGeneration;
    const auto source = m_powerSource;
    const int maximumAge = m_forceDevicePower ? 0 : 10000;
    m_forceDevicePower = false;
    const QPointer<SystemControls> owner(this);
    const auto future = source(maximumAge);
    if (owner) m_powerWatcher.setFuture(future);
}
SystemControls::~SystemControls() {
    m_workAlive->store(false, std::memory_order_relaxed);
    m_poll.stop();
#ifdef Q_OS_WIN
    m_audioOutputNotifications.reset();
#endif
    m_pending.clear();
    m_watcher.disconnect(this);
    m_powerWatcher.disconnect(this);
}
void SystemControls::synchronizePolling() {
    const bool connecting = m_state.wifiConnecting || m_state.bluetoothConnecting
        || std::any_of(m_state.devices.cbegin(), m_state.devices.cend(), [](const auto &device) {
        return device.connecting;
    });
    m_poll.setInterval(m_details || connecting ? 1000 : 15000);
    m_poll.setTimerType(m_details || connecting ? Qt::CoarseTimer : Qt::VeryCoarseTimer);
    if (m_shellEnabled || m_details || connecting) {
        if (!m_poll.isActive()) startPolling();
    } else m_poll.stop();
}
void SystemControls::setEnabled(bool enabled) {
    m_shellEnabled = enabled;
    synchronizePolling();
}
void SystemControls::setDetailsVisible(bool visible, const QString &control,
                                      const QString &brightnessScreen) {
    if (!brightnessScreen.isNull() && m_brightnessScreen.compare(brightnessScreen, Qt::CaseInsensitive) != 0) {
        m_brightnessScreen = brightnessScreen;
        ++m_brightnessGeneration;
        m_brightnessNeedsRefresh = true;
        m_state.brightnessAvailable = false;
        m_state.brightness = 0;
        m_state.brightnessId.clear();
        m_state.displayError.clear();
    }
    m_details = visible;
    m_detail = control;
    const bool wasPolling = m_poll.isActive();
    synchronizePolling();
    if (visible && wasPolling) request();
}
void SystemControls::startPolling() {
    m_poll.start();
#ifdef Q_OS_WIN
    if (!m_backend && !m_audioOutputNotifications)
        m_audioOutputNotifications = std::make_unique<AudioOutputNotifications>(this);
#endif
    request();
}
void SystemControls::request(Command command, const QVariant &argument) {
    enqueue({command, argument, command == Command::Brightness ? m_state.brightnessId : QString{}});
}
QString SystemControls::bluetoothOperation(const QString &deviceId) const {
    const auto operation = [](Command command) { return command == Command::ConnectBluetooth ? QStringLiteral("connect") : QStringLiteral("disconnect"); };
    for (auto it = m_pending.crbegin(); it != m_pending.crend(); ++it)
        if (bluetoothDeviceCommand(it->command) && it->argument.toString() == deviceId) return operation(it->command);
    return m_activeBluetoothId == deviceId && !deviceId.isEmpty() ? operation(m_activeCommand) : QString{};
}
void SystemControls::requestBrightness(int level, const QString &targetId) {
    enqueue({Command::Brightness, level, targetId});
}
QVariant SystemControls::pendingSliderValue(Command command, const QString &targetId) const {
    const auto matches = [command, &targetId](const Request &request) {
        return request.command == command
            && (command != Command::Brightness
                || request.brightnessId.compare(targetId, Qt::CaseInsensitive) == 0);
    };
    const auto pending = std::find_if(m_pending.crbegin(), m_pending.crend(), matches);
    if (pending != m_pending.crend())
        return pending->argument;
    return matches(m_activeSliderWrite) ? m_activeSliderWrite.argument : QVariant{};
}
void SystemControls::enqueue(Request request) {
    if (bluetoothDeviceCommand(request.command)) {
        m_forceDevicePower = true; m_devicePower.clear();
    }
    if (request.command == Command::Bluetooth) {
        ++m_radioGeneration;
        m_radioRequestPending = m_forceDevicePower = true;
        m_devicePower.clear();
    }
    if (m_workActive) {
        // Keep one refresh after an in-flight read; dropping it can leave a
        // hidden or non-polling controller permanently on the previous snapshot.
        for (auto &pending : m_pending)
            if ((bluetoothDeviceCommand(request.command) && bluetoothDeviceCommand(pending.command)
                    && pending.argument == request.argument)
                || (!bluetoothDeviceCommand(request.command) && pending.command == request.command)) {
                pending = std::move(request);
                return;
            }
        if (m_pending.size() < 12)
            m_pending.enqueue(std::move(request));
        return;
    }
    start(std::move(request));
}
void SystemControls::start(Request request) {
    m_workActive = true;
    m_activeCommand = request.command;
    m_activeBluetoothId = bluetoothDeviceCommand(request.command) ? request.argument.toString() : QString{};
    m_activeRadioGeneration = m_radioGeneration;
    request.brightnessScreen = m_brightnessScreen;
    m_activeBrightnessGeneration = m_brightnessGeneration;
    const bool first = !m_state.initialized;
    const bool sliderWrite = request.command == Command::Volume || request.command == Command::Brightness;
    if (sliderWrite)
        m_activeSliderWrite = request;
    const bool readServices = first || !sliderWrite;
    request.readWifiNetworks = readServices && m_details && m_detail == "wifi";
    if (readServices && (first || !m_lastNetwork.isValid() || m_lastNetwork.elapsed() > 15000 ||
        request.readWifiNetworks || m_state.wifiConnecting || request.command == Command::Wifi ||
        request.command == Command::ConnectWifi || request.command == Command::DisconnectWifi))
        request.fields |= 1;
    if (readServices && (first || !m_lastBluetooth.isValid() || m_lastBluetooth.elapsed() > 60000 ||
        (m_details && m_detail == "bluetooth") || m_state.bluetoothConnecting || std::any_of(m_state.devices.cbegin(), m_state.devices.cend(),
            [](const auto &device) { return device.connecting; }) || request.command == Command::Bluetooth || bluetoothDeviceCommand(request.command)))
        request.fields |= 2;
    if ((readServices && (first || m_brightnessNeedsRefresh || (m_details && (m_detail.isEmpty() || m_detail == "display"))))
        || request.command == Command::Brightness) {
        request.fields |= 4;
        m_brightnessNeedsRefresh = false;
    }
    if (request.fields & 1)
        m_lastNetwork.restart();
    if (request.fields & 2)
        m_lastBluetooth.restart();
    if (request.fields & 4)
        m_lastBrightness.restart();
    const auto previous = m_state;
    const auto backend = m_backend;
    const auto alive = m_workAlive;
    const auto connections = m_bluetoothConnections;
    m_watcher.setFuture(QtConcurrent::run(systemControlPool(), [request, previous, backend, alive, connections] {
        if (!alive->load(std::memory_order_relaxed)) return previous;
        if (backend) {
            auto state = backend(request.command, request.argument);
            state.initialized = true;
            return state;
        }
        return perform(request, previous, alive, connections);
    }));
}
QString SystemControls::settingsUri(const QString &control) {
    static const QHash<QString, QString> uris = {{"windows", "ms-settings:"}, {"wifi", "ms-settings:network-wifi"},
                                                 {"bluetooth", "ms-settings:bluetooth"},
                                                 {"sound", "ms-settings:sound"},
                                                 {"outputs", "ms-settings:apps-volume"},
                                                 {"display", "ms-settings:display"},
                                                 {"night", "ms-settings:nightlight"},
                                                 {"color", "ms-settings:display-advancedcolor"},
                                                 {"battery", "ms-settings:batterysaver"},
                                                 {"power", "ms-settings:powersleep"},
                                                 {"focus", "ms-settings:quietmomentshome"},
                                                 {"nearby", "ms-settings:crossdevice"},
                                                 {"backgroundSound", "ms-settings:easeofaccess-audio"},
                                                 {"notifications", "ms-settings:notifications"},
                                                 {"user", "ms-settings:otherusers"},
                                                 {"input", "ms-settings:typing"},
                                                 {"backup", "ms-settings:backup"},
                                                 {"voice", "ms-settings:privacy-speech"},
                                                 {"keyboard", "ms-settings:keyboard"}};
    return uris.value(control);
}
bool SystemControls::openSettings(const QString &control) {
    const QString uri = settingsUri(control);
    return !uri.isEmpty() && QDesktopServices::openUrl(QUrl(uri));
}
bool SystemControls::openAudioOutputSettings(const QString &endpointId) {
    if (!endpointId.isEmpty()) {
        const QUrl properties = QUrl::fromEncoded(
            "ms-settings:sound-properties?endpointId=" + QUrl::toPercentEncoding(endpointId));
        if (QDesktopServices::openUrl(properties))
            return true;
    }
    return openSettings("sound");
}
namespace {
bool sendWindowsKey(unsigned short key, quintptr tag = 0) {
#ifdef Q_OS_WIN
    INPUT input[4]{};
    for (auto &i : input) {
        i.type = INPUT_KEYBOARD;
        i.ki.dwExtraInfo = tag;
    }
    input[0].ki.wVk = VK_LWIN;
    input[1].ki.wVk = key;
    input[2].ki.wVk = key;
    input[2].ki.dwFlags = KEYEVENTF_KEYUP;
    input[3].ki.wVk = VK_LWIN;
    input[3].ki.dwFlags = KEYEVENTF_KEYUP;
    return SendInput(4, input, sizeof(INPUT)) == 4;
#else
    return false;
#endif
}
} // namespace
bool SystemControls::lockScreen() {
#ifdef Q_OS_WIN
    return LockWorkStation() != FALSE;
#else
    return false;
#endif
}
bool SystemControls::projectScreen() { return sendWindowsKey('K'); }
bool SystemControls::openNotificationCenter() { return sendWindowsKey('N', nativeNotificationShortcutTag); }
