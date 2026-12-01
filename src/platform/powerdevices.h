#pragma once
#include <QElapsedTimer>
#include <QFuture>
#include <QMutex>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

namespace PowerDevices {
struct Device {
    QString name;
    int level = -1;   // Negative means the driver did not provide a battery level.
    int iconKind = 4; // Mouse, keyboard, audio, generic.
    QString id;
    QString bluetoothAddress;
    bool connected = true;
    bool paired = false;
    QString nativeId;
    bool lowEnergy = false;
    bool randomAddress = false;
    bool operator==(const Device& other) const {
        return name == other.name && level == other.level && iconKind == other.iconKind
            && id == other.id && bluetoothAddress == other.bluetoothAddress
            && connected == other.connected && paired == other.paired
            && nativeId == other.nativeId && lowEnergy == other.lowEnergy && randomAddress == other.randomAddress;
    }
};
struct Status {
    int level = -1;
    bool charging = false;
    bool hasBattery = false;
};
Status powerStatus();
int bluetoothIconKind(const QString &name, unsigned long deviceClass);
QString normalizedBluetoothAddress(const QString& value);
QString bluetoothAddressForDevice(const QString& protocol, const QString& endpointAddress,
                                  const QString& instanceId);
// Merge only stable identities; equal or partially equal names are not identities.
QVector<Device> mergeDeviceReadings(const QVector<Device>& readings, int limit, bool connectedOnly = true);
QVector<Device> pairedBluetoothDevices();
QVector<Device> deviceSnapshot();
QVector<Device> connectedDevices(int limit);

class DeviceSnapshotCache final {
public:
    using Provider = std::function<QVector<Device>()>;
    explicit DeviceSnapshotCache(Provider provider = {});
    QFuture<QVector<Device>> request(int maximumAgeMs = 30000);
private:
    struct State;
    std::shared_ptr<State> m_state;
};
// A single bounded background read shared by all battery cards and the shell.
QFuture<QVector<Device>> requestDeviceSnapshot(int maximumAgeMs = 30000);
}
