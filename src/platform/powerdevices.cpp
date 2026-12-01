#include "platform/powerdevices.h"
#include <QHash>
#include <QDebug>
#include <QSet>
#include <QMutexLocker>
#include <QPromise>
#include <QRegularExpression>
#include <QUuid>
#include <chrono>
#include <iterator>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <bluetoothapis.h>
#  include <bthdef.h>
#  include <setupapi.h>
#  include <devpropdef.h>
#pragma comment(lib, "setupapi.lib")
#  include <functiondiscovery.h>
#  include <functiondiscoverycategories.h>
#  include <propkey.h>
#  include <propsys.h>
#  include <winrt/Windows.Devices.Enumeration.h>
#  include <winrt/Windows.Foundation.Collections.h>
#  include <winrt/Windows.Foundation.h>
#endif

namespace PowerDevices {
namespace {
#ifdef Q_OS_WIN
int batteryValue(const PROPVARIANT& value)
{
    switch (value.vt) {
    case VT_UI1: return value.bVal;
    case VT_I1:  return value.cVal;
    case VT_UI2: return value.uiVal;
    case VT_I2:  return value.iVal;
    case VT_UI4: return static_cast<int>(value.ulVal);
    case VT_I4:  return value.lVal;
    default:     return -1;
    }
}

QString stringValue(const PROPVARIANT& value)
{
    if (value.vt == VT_LPWSTR && value.pwszVal)
        return QString::fromWCharArray(value.pwszVal);
    if (value.vt == VT_BSTR && value.bstrVal)
        return QString::fromWCharArray(value.bstrVal);
    if (value.vt == VT_CLSID && value.puuid) {
        wchar_t id[40]{};
        if (StringFromGUID2(*value.puuid, id, 40)) return QString::fromWCharArray(id);
    }
    return {};
}

QString propertyString(IPropertyStore* properties, const PROPERTYKEY& key)
{
    PROPVARIANT value{};
    PropVariantInit(&value);
    QString result;
    if (SUCCEEDED(properties->GetValue(key, &value))) result = stringValue(value);
    PropVariantClear(&value);
    return result;
}

struct WindowsPeripheralProperty {
    QString name;
    QString category, id, bluetoothAddress;
    int level = -1;
    bool connected = false;
};

QString stringListValue(const PROPVARIANT& value)
{
    if (value.vt == (VT_VECTOR | VT_LPWSTR)) {
        QStringList parts;
        for (ULONG i = 0; i < value.calpwstr.cElems; ++i) {
            if (value.calpwstr.pElems[i])
                parts.append(QString::fromWCharArray(value.calpwstr.pElems[i]));
        }
        return parts.join(QChar(' '));
    }
    return stringValue(value);
}

bool boolValue(const PROPVARIANT& value)
{
    return (value.vt == VT_BOOL && value.boolVal == VARIANT_TRUE)
           || (value.vt == VT_UI1 && value.bVal != 0)
           || (value.vt == VT_UI4 && value.ulVal != 0);
}

int iconKindForBluetoothDevice(const QString& name, ULONG classOfDevice);

QVector<WindowsPeripheralProperty> windowsPeripheralProperties()
{
    QVector<WindowsPeripheralProperty> result;
    const HRESULT apartmentResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninitialize = apartmentResult == S_OK || apartmentResult == S_FALSE;

    IFunctionDiscovery* discovery = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(FunctionDiscovery), nullptr,
                                   CLSCTX_INPROC_SERVER,
                                   __uuidof(IFunctionDiscovery),
                                   reinterpret_cast<void**>(&discovery)))) {
        IFunctionInstanceCollection* collection = nullptr;
        // 通过 Windows 设备发现读取驱动提供的 System.Devices.BatteryLife。
        if (SUCCEEDED(discovery->GetInstanceCollection(FCTN_CATEGORY_DEVICES,
                                                       nullptr, TRUE,
                                                       &collection))) {
            DWORD count = 0;
            if (SUCCEEDED(collection->GetCount(&count))) {
                count = qMin<DWORD>(count, 512);
                for (DWORD i = 0; i < count; ++i) {
                    IFunctionInstance* instance = nullptr;
                    if (FAILED(collection->Item(i, &instance)) || !instance)
                        continue;

                    IPropertyStore* properties = nullptr;
                    if (SUCCEEDED(instance->OpenPropertyStore(STGM_READ, &properties))) {
                        PROPVARIANT name{}, category{}, level{}, connected{};
                        PropVariantInit(&name);
                        PropVariantInit(&category);
                        PropVariantInit(&level);
                        PropVariantInit(&connected);
                        if (SUCCEEDED(properties->GetValue(PKEY_Devices_FriendlyName, &name))) {
                            WindowsPeripheralProperty device;
                            device.name = stringValue(name).trimmed();
                            if (SUCCEEDED(properties->GetValue(PKEY_Devices_Category, &category)))
                                device.category = stringListValue(category);
                            if (SUCCEEDED(properties->GetValue(PKEY_Devices_BatteryLife, &level))) {
                                const int percentage = batteryValue(level);
                                if (percentage >= 0 && percentage <= 100)
                                    device.level = percentage;
                            }
                            if (SUCCEEDED(properties->GetValue(PKEY_Devices_Connected, &connected)))
                                device.connected = boolValue(connected);
                            // 旧驱动未提供连接标志时仍保留电量记录，后续可与蓝牙枚举结果关联。
                            const QString description = device.name + QChar(' ') + device.category;
                            if (!device.name.isEmpty()
                                && (device.level >= 0 || iconKindForBluetoothDevice(description, 0) != 4)) {
                                // Read identity only for peripherals we might actually display.
                                const QString instanceId = propertyString(properties, PKEY_Devices_DeviceInstanceId);
                                device.bluetoothAddress = bluetoothAddressForDevice({}, {}, instanceId);
                                if (device.bluetoothAddress.isEmpty())
                                    device.bluetoothAddress = bluetoothAddressForDevice(
                                        propertyString(properties, PKEY_Devices_Aep_ProtocolId),
                                        propertyString(properties, PKEY_Devices_Aep_DeviceAddress), instanceId);
                                if (!device.bluetoothAddress.isEmpty())
                                    device.id = QStringLiteral("bluetooth:") + device.bluetoothAddress;
                                else {
                                    const QUuid container(propertyString(properties, PKEY_Devices_ContainerId));
                                    device.id = !container.isNull() ? QStringLiteral("container:") + container.toString()
                                                                   : instanceId.toCaseFolded();
                                }
                                if (!device.connected && !device.bluetoothAddress.isEmpty()) {
                                    PROPVARIANT endpoint{};
                                    PropVariantInit(&endpoint);
                                    if (SUCCEEDED(properties->GetValue(PKEY_Devices_Aep_IsConnected, &endpoint)))
                                        device.connected = boolValue(endpoint);
                                    PropVariantClear(&endpoint);
                                }
                                if (device.connected || device.level >= 0) result.append(device);
                            }
                        }
                        PropVariantClear(&connected);
                        PropVariantClear(&level);
                        PropVariantClear(&category);
                        PropVariantClear(&name);
                        properties->Release();
                    }
                    instance->Release();
                }
            }
            collection->Release();
        }
        discovery->Release();
    }

    if (uninitialize)
        CoUninitialize();
    return result;
}

int iconKindForBluetoothDevice(const QString& name, ULONG classOfDevice)
{
    const QString lowered = name.toLower();
    if (lowered.contains(QStringLiteral("mouse")) || lowered.contains(QStringLiteral("鼠标")))
        return 1;
    if (lowered.contains(QStringLiteral("keyboard")) || lowered.contains(QStringLiteral("键盘")))
        return 2;
    if (lowered.contains(QStringLiteral("head")) || lowered.contains(QStringLiteral("airpod"))
        || lowered.contains(QStringLiteral("buds")) || lowered.contains(QStringLiteral("耳机")))
        return 3;

    const ULONG major = GET_COD_MAJOR(classOfDevice);
    const ULONG minor = GET_COD_MINOR(classOfDevice);
    if (major == COD_MAJOR_PERIPHERAL) {
        if ((minor & COD_PERIPHERAL_MINOR_POINTER_MASK) != 0)
            return 1;
        if ((minor & COD_PERIPHERAL_MINOR_KEYBOARD_MASK) != 0)
            return 2;
    }
    if (major == COD_MAJOR_AUDIO)
        return 3;
    if (major == 0x01)
        return 5;
    return 4;
}
// Read paired PnP roots directly when the Windows AEP broker is slow/unavailable.
// bthguid.h DEVPKEY_Bluetooth_DeviceFlags (pid 3) uses bthdef.h BDIF_* bits.
QVector<Device> pairedBluetoothPnpDevices()
{
    QVector<Device> devices;
    const DEVPROPKEY flagsKey{{0x2bd67d8b,0x8beb,0x48d5,{0x87,0xe0,0x6c,0xda,0x34,0x28,0x04,0x0a}},3};
    for (const auto enumerator : {L"BTHENUM", L"BTHLE"}) {
        const HDEVINFO set = SetupDiGetClassDevsW(nullptr, enumerator, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (set == INVALID_HANDLE_VALUE) continue;
        SP_DEVINFO_DATA info{}; info.cbSize = sizeof(info);
        for (DWORD index = 0; devices.size() < 64 && SetupDiEnumDeviceInfo(set, index, &info); ++index) {
            wchar_t instance[512]{};
            if (!SetupDiGetDeviceInstanceIdW(set, &info, instance, DWORD(std::size(instance)), nullptr)) continue;
            const QString nativeId = QString::fromWCharArray(instance);
            const QString address = bluetoothAddressForDevice({}, {}, nativeId);
            if (address.isEmpty()) continue; // Skip service children and unrelated PnP devices.
            ULONG flags = 0; DEVPROPTYPE type = 0;
            if (!SetupDiGetDevicePropertyW(set, &info, &flagsKey, &type,
                reinterpret_cast<PBYTE>(&flags), sizeof(flags), nullptr, 0) || type != DEVPROP_TYPE_UINT32) continue;
            const bool lowEnergy = nativeId.startsWith(QStringLiteral("BTHLE\\"), Qt::CaseInsensitive);
            const ULONG pairedMask = lowEnergy ? BDIF_LE_PAIRED | BDIF_LE_SECURE_CONNECTION_PAIRED
                                              : BDIF_PAIRED | BDIF_SSP_PAIRED | BDIF_BR_SECURE_CONNECTION_PAIRED;
            if (!(flags & pairedMask)) continue;
            wchar_t name[512]{};
            if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_FRIENDLYNAME, nullptr,
                reinterpret_cast<PBYTE>(name), sizeof(name), nullptr) || name[0] == L'\0')
                SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_DEVICEDESC, nullptr,
                    reinterpret_cast<PBYTE>(name), sizeof(name), nullptr);
            Device device;
            device.name = QString::fromWCharArray(name).trimmed();
            if (device.name.isEmpty()) device.name = QStringLiteral("蓝牙设备");
            device.id = QStringLiteral("bluetooth:") + address;
            device.bluetoothAddress = address; device.nativeId = nativeId;
            device.lowEnergy = lowEnergy; device.paired = true;
            device.randomAddress = lowEnergy && (flags & BDIF_LE_RANDOM_ADDRESS_TYPE);
            device.connected = (flags & (lowEnergy ? BDIF_LE_CONNECTED : BDIF_CONNECTED)) != 0;
            device.iconKind = iconKindForBluetoothDevice(device.name, 0);
            devices.append(std::move(device));
        }
        SetupDiDestroyDeviceInfoList(set);
    }
    return devices;
}

QVector<Device> pairedBluetoothEndpoints()
{
    QVector<Device> devices;
    QElapsedTimer timing;
    if (qEnvironmentVariableIsSet("WIDGET_PROFILE_DEVICES")) timing.start();
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
        using namespace winrt::Windows::Devices::Enumeration;
        using namespace winrt::Windows::Foundation;
        // Enumerate paired endpoints only. No pairing, connection or GATT read is requested.
        const winrt::hstring selector =
            L"(System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\" OR "
            L"System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\") AND "
            L"System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#True";
        const auto properties = winrt::single_threaded_vector<winrt::hstring>({
            L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.ProtocolId",
            L"System.Devices.Aep.IsConnected", L"System.Devices.BatteryLife", L"System.Devices.Aep.Bluetooth.Le.AddressType"});
        auto query = DeviceInformation::FindAllAsync(selector, properties,
                                                    DeviceInformationKind::AssociationEndpoint);
        if (query.wait_for(std::chrono::seconds(2)) != AsyncStatus::Completed) {
            query.Cancel();
            if (timing.isValid()) qInfo() << "peripheral_aep" << "timeout" << timing.elapsed();
            return devices;
        }
        for (const auto& endpoint : query.GetResults()) {
            try {
                if (devices.size() >= 64) break;
                const auto fields = endpoint.Properties();
                const auto property = [&](const wchar_t* key) -> IInspectable {
                    return fields.HasKey(key) ? fields.Lookup(key) : nullptr;
                };
                Device device;
                device.name = QString::fromWCharArray(endpoint.Name().c_str()).trimmed();
                if (device.name.isEmpty()) continue;
                auto protocol = property(L"System.Devices.Aep.ProtocolId").try_as<IPropertyValue>();
                const QString type = protocol && protocol.Type() == PropertyType::Guid
                    ? QString::fromWCharArray(winrt::to_hstring(protocol.GetGuid()).c_str())
                    : protocol && protocol.Type() == PropertyType::String
                        ? QString::fromWCharArray(protocol.GetString().c_str()) : QString();
                const auto address = winrt::unbox_value_or<winrt::hstring>(
                    property(L"System.Devices.Aep.DeviceAddress"), L"");
                device.bluetoothAddress = bluetoothAddressForDevice(
                    type, QString::fromWCharArray(address.c_str()), {});
                if (device.bluetoothAddress.isEmpty()) continue;
                device.id = QStringLiteral("bluetooth:") + device.bluetoothAddress;
                device.connected = winrt::unbox_value_or<bool>(
                    property(L"System.Devices.Aep.IsConnected"), false);
                device.paired = true;
                device.nativeId = QString::fromWCharArray(endpoint.Id().c_str());
                device.lowEnergy = type.contains(QStringLiteral("bb7bb05e"), Qt::CaseInsensitive);
                const auto addressType = property(L"System.Devices.Aep.Bluetooth.Le.AddressType").try_as<IPropertyValue>();
                if (addressType) {
                    if (addressType.Type() == PropertyType::UInt8) device.randomAddress = addressType.GetUInt8() == 1;
                    else if (addressType.Type() == PropertyType::UInt32) device.randomAddress = addressType.GetUInt32() == 1;
                    else if (addressType.Type() == PropertyType::Int32) device.randomAddress = addressType.GetInt32() == 1;
                }
                device.iconKind = iconKindForBluetoothDevice(device.name, 0);
                const auto battery = property(L"System.Devices.BatteryLife").try_as<IPropertyValue>();
                if (battery) {
                    qint64 level = -1;
                    switch (battery.Type()) {
                    case PropertyType::UInt8: level = battery.GetUInt8(); break;
                    case PropertyType::Int16: level = battery.GetInt16(); break;
                    case PropertyType::UInt16: level = battery.GetUInt16(); break;
                    case PropertyType::Int32: level = battery.GetInt32(); break;
                    case PropertyType::UInt32: level = battery.GetUInt32(); break;
                    default: break;
                    }
                    if (level >= 0 && level <= 100) device.level = int(level);
                }
                devices.append(device);
            } catch (const winrt::hresult_error&) {
                // A disappearing endpoint must not discard the remaining snapshot.
            }
        }
    } catch (const winrt::hresult_error& error) {
        // Classic Bluetooth and driver properties remain available independently.
        if (timing.isValid()) qInfo() << "peripheral_aep" << "error" << error.code().value << timing.elapsed();
        return devices;
    }
    if (timing.isValid()) qInfo() << "peripheral_aep" << "completed" << devices.size() << timing.elapsed();
    return devices;
}

#endif
}

Status powerStatus()
{
    Status result;
#ifdef Q_OS_WIN
    SYSTEM_POWER_STATUS native{};
    if (GetSystemPowerStatus(&native)) {
        result.hasBattery = native.BatteryFlag != 128 && native.BatteryLifePercent != 255;
        if (result.hasBattery)
            result.level = qBound(0, int(native.BatteryLifePercent), 100);
        result.charging = result.hasBattery && native.ACLineStatus == 1;
    }
#endif
    return result;
}

int bluetoothIconKind(const QString &name, unsigned long deviceClass)
{
#ifdef Q_OS_WIN
    return iconKindForBluetoothDevice(name, deviceClass);
#else
    Q_UNUSED(name);
    Q_UNUSED(deviceClass);
    return 4;
#endif
}

QString normalizedBluetoothAddress(const QString& value)
{
    QString address = value.trimmed().toLower();
    if (address.contains(QChar(':')) || address.contains(QChar('-'))) {
        static const QRegularExpression formatted(QStringLiteral("^(?:[0-9a-f]{2}:){5}[0-9a-f]{2}$|^(?:[0-9a-f]{2}-){5}[0-9a-f]{2}$"));
        if (!formatted.match(address).hasMatch()) return {};
        address.remove(QChar(':'));
        address.remove(QChar('-'));
    }
    if (address.isEmpty() || address.size() > 12) return {};
    for (const QChar ch : address)
        if (!((ch >= QChar('0') && ch <= QChar('9')) || (ch >= QChar('a') && ch <= QChar('f'))))
            return {};
    address = address.rightJustified(12, QChar('0'));
    return address == QStringLiteral("000000000000") ? QString() : address;
}

QString bluetoothAddressForDevice(const QString& protocol, const QString& endpointAddress,
                                  const QString& instanceId)
{
    // Microsoft's AEP protocol IDs distinguish Bluetooth addresses from network MACs.
    // https://learn.microsoft.com/windows/uwp/devices-sensors/enumerate-devices-over-a-network
    const QUuid type(protocol);
    if (type == QUuid(QStringLiteral("{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}"))
        || type == QUuid(QStringLiteral("{bb7bb05e-5972-42b5-94fc-76eaa7084d49}"))) {
        const QString address = normalizedBluetoothAddress(endpointAddress);
        if (!address.isEmpty()) return address;
    }
    // Only an explicitly Bluetooth PnP instance can supply the fallback address.
    if (!instanceId.startsWith(QStringLiteral("BTHENUM\\"), Qt::CaseInsensitive)
        && !instanceId.startsWith(QStringLiteral("BTHLE\\"), Qt::CaseInsensitive))
        return {};
    static const QRegularExpression device(QStringLiteral("(?:^|\\\\)DEV_([0-9a-f]{12})(?:\\\\|$)"),
                                            QRegularExpression::CaseInsensitiveOption);
    return normalizedBluetoothAddress(device.match(instanceId).captured(1));
}

QVector<Device> mergeDeviceReadings(const QVector<Device>& readings, int limit, bool connectedOnly)
{
    if (limit <= 0) return {};
    QVector<Device> merged;
    QHash<QString, qsizetype> identities;
    QSet<QString> conflictingLevels;
    for (Device device : readings) {
        device.name = device.name.trimmed();
        if (device.name.isEmpty()) continue;
        if (device.level < 0 || device.level > 100) device.level = -1;
        device.bluetoothAddress = normalizedBluetoothAddress(device.bluetoothAddress);
        const QString identity = !device.bluetoothAddress.isEmpty()
            ? QStringLiteral("bt:") + device.bluetoothAddress
            : device.id.isEmpty() ? QString() : QStringLiteral("id:") + device.id.toCaseFolded();
        const auto existing = identities.constFind(identity);
        if (!identity.isEmpty() && existing != identities.cend()) {
            auto& current = merged[*existing];
            current.connected |= device.connected;
            current.paired |= device.paired;
            if (current.nativeId.isEmpty() || device.lowEnergy) {
                current.nativeId = device.nativeId;
                current.lowEnergy = device.lowEnergy;
                current.randomAddress = device.randomAddress;
            }
            if (current.iconKind == 4) current.iconKind = device.iconKind;
            if (!conflictingLevels.contains(identity)) {
                if (current.level >= 0 && device.level >= 0 && current.level != device.level) {
                    current.level = -1;
                    conflictingLevels.insert(identity);
                } else if (current.level < 0) current.level = device.level;
            }
        } else {
            if (!identity.isEmpty()) identities.insert(identity, merged.size());
            merged.append(device);
        }
    }
    QVector<Device> result;
    for (int priority = 0; priority < (connectedOnly ? 1 : 3); ++priority)
        for (const auto& device : merged)
            if ((device.connected ? 0 : device.paired ? 1 : 2) == priority && result.size() < limit)
                result.append(device);
    return result;
}

QVector<Device> pairedBluetoothDevices()
{
#ifdef Q_OS_WIN
    auto devices = pairedBluetoothPnpDevices();
    return devices.isEmpty() ? pairedBluetoothEndpoints() : devices;
#else
    return {};
#endif
}

QVector<Device> deviceSnapshot()
{
    QVector<Device> readings;

#ifdef Q_OS_WIN
    for (const auto& property : windowsPeripheralProperties()) {
        const QString description = property.name + QChar(' ') + property.category;
        const int iconKind = iconKindForBluetoothDevice(description, 0);
        const QString lowered = description.toLower();
        const bool internalBattery = lowered.contains(QStringLiteral("acpi"))
                                     || lowered.contains(QStringLiteral("control method battery"))
                                     || lowered.contains(QStringLiteral("电池"));
        if (internalBattery || (iconKind == 4 && property.level < 0)) continue;
        Device device{property.name, property.level, iconKind};
        device.id = property.id;
        device.bluetoothAddress = property.bluetoothAddress;
        device.connected = property.connected;
        readings.append(device);
    }
    readings += pairedBluetoothPnpDevices();
    readings += pairedBluetoothEndpoints();
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
    search.dwSize = sizeof(search);
    search.fReturnConnected = TRUE;
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    search.fIssueInquiry = FALSE;
    search.cTimeoutMultiplier = 1;
    BLUETOOTH_DEVICE_INFO info{};
    info.dwSize = sizeof(info);
    auto finder = BluetoothFindFirstDevice(&search, &info);
    if (finder) {
        int count = 0;
        do {
            if (info.fConnected || info.fAuthenticated || info.fRemembered) {
                Device device;
                device.name = QString::fromWCharArray(info.szName).trimmed();
                device.iconKind = iconKindForBluetoothDevice(device.name, info.ulClassofDevice);
                device.bluetoothAddress = normalizedBluetoothAddress(QString::number(info.Address.ullLong, 16));
                device.id = QStringLiteral("bluetooth:") + device.bluetoothAddress;
                device.connected = info.fConnected;
                device.paired = info.fAuthenticated || info.fRemembered;
                readings.append(device);
            }
        } while (++count < 64 && BluetoothFindNextDevice(finder, &info));
        BluetoothFindDeviceClose(finder);
    }
#endif
    return mergeDeviceReadings(readings, 64, false);
}

QVector<Device> connectedDevices(int limit)
{
    return limit <= 0 ? QVector<Device>{} : mergeDeviceReadings(deviceSnapshot(), limit);
}

struct DeviceSnapshotCache::State {
    QMutex mutex;
    QElapsedTimer age;
    QFuture<QVector<Device>> future;
    Provider provider;
    quint64 requested = 0;
    bool hasSnapshot = false, working = false;
};

DeviceSnapshotCache::DeviceSnapshotCache(Provider provider) : m_state(std::make_shared<State>())
{
    m_state->provider = provider ? std::move(provider) : [] { return deviceSnapshot(); };
}

QFuture<QVector<Device>> DeviceSnapshotCache::request(int maximumAgeMs)
{
    const auto state = m_state;
    QMutexLocker lock(&state->mutex);
    maximumAgeMs = qBound(0, maximumAgeMs, 30000);
    if (state->working) {
        // Invalidate the current read; all callers await the coalesced replacement.
        // A radio change must not receive a read started before that change.
        if (maximumAgeMs == 0) ++state->requested;
        return state->future;
    }
    if (state->hasSnapshot && state->age.elapsed() < maximumAgeMs) return state->future;
    ++state->requested;
    state->working = true;
    state->future = QtConcurrent::run([state](QPromise<QVector<Device>>& promise) {
        for (;;) {
            quint64 generation;
            {
                QMutexLocker lock(&state->mutex);
                generation = state->requested;
            }
            QVector<Device> readings;
            try { readings = mergeDeviceReadings(state->provider(), 64, false); }
            catch (...) { /* Missing device data is never replaced with invented values. */ }
            {
                QMutexLocker lock(&state->mutex);
                if (generation != state->requested) continue;
                state->age.restart();
                state->hasSnapshot = true;
                state->working = false;
                promise.addResult(readings);
            }
            return;
        }
    });
    return state->future;
}

QFuture<QVector<Device>> requestDeviceSnapshot(int maximumAgeMs)
{
    static DeviceSnapshotCache cache;
    return cache.request(maximumAgeMs);
}
}
