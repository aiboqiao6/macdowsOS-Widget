#pragma once
#include "platform/powerdevices.h"
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QQueue>
#include <QTimer>
#include <QVariant>
#include <QVector>
#include <functional>
#include <atomic>
#include <memory>
class BluetoothConnections;
struct DesktopNetwork {
    QString name, profile;
    int signal = 0;
    bool secure = false, connected = false;
    bool observed = true;
};
struct DesktopDevice {
    QString id, name;
    bool connected = false;
    int battery = -1;
    bool fromPowerSnapshot = false;
    int iconKind = 4;
    bool connecting = false;
    bool operator==(const DesktopDevice& other) const {
        return id == other.id && name == other.name && connected == other.connected
            && battery == other.battery && fromPowerSnapshot == other.fromPowerSnapshot
            && iconKind == other.iconKind && connecting == other.connecting;
    }
};
struct DesktopAudioOutput {
    QString id, name;
    bool current = false;
};
struct SystemControlSnapshot {
    bool wifiAvailable = false, wifiOn = false, bluetoothAvailable = false, bluetoothOn = false;
    // A pending connection can outlive the device's presence in the current enumeration.
    bool bluetoothConnecting = false;
    bool wifiConnected = false, wifiConnectionKnown = false, wifiConnecting = false;
    int wifiSignal = -1;
    QString wifiName, wifiAdapter, networkError, bluetoothError;
    bool wifiScanLimited = false;
    QString wifiStatus() const;
    void mergeDevicePower(const QVector<PowerDevices::Device>& readings);
    QVector<DesktopNetwork> networks;
    QVector<DesktopDevice> devices;
    bool audioAvailable = false, muted = false;
    int volume = 0;
    QString audioError;
    QVector<DesktopAudioOutput> outputs;
    bool batteryPresenceKnown = false, hasBattery = false, charging = false;
    bool acPowerKnown = false, acPower = false;
    bool energySaverKnown = false, energySaverActive = false;
    int battery = -1, remainingMinutes = -1;
    QString batteryPercentage() const;
    bool brightnessAvailable = false, displayMirroring = false;
    int brightness = 0;
    QString brightnessId, displayError;
    QString error;
    bool initialized = false;
};
class SystemControls final : public QObject {
    Q_OBJECT
  public:
    enum class Command {
        Refresh,
        Wifi,
        Bluetooth,
        ConnectBluetooth,
        DisconnectBluetooth,
        ConnectWifi,
        DisconnectWifi,
        Volume,
        Mute,
        Brightness,
        AudioOutput
    };
    using Backend = std::function<SystemControlSnapshot(Command, const QVariant &)>;
    using PowerSource = std::function<QFuture<QVector<PowerDevices::Device>>(int maximumAgeMs)>;
    explicit SystemControls(QObject *parent = nullptr, Backend backend = {}, PowerSource powerSource = {});
    ~SystemControls() override;
    const SystemControlSnapshot &snapshot() const { return m_state; }
    void request(Command command = Command::Refresh, const QVariant &argument = {});
    void requestBrightness(int level, const QString &targetId);
    QVariant pendingSliderValue(Command command, const QString &targetId = {}) const;
    QString bluetoothOperation(const QString &deviceId) const;
    void setDetailsVisible(bool visible, const QString &control = {},
                           const QString &brightnessScreen = {});
    void setEnabled(bool enabled);
    static QString settingsUri(const QString &control);
    static bool openSettings(const QString &control);
    static bool openAudioOutputSettings(const QString &endpointId);
    static bool projectScreen();
    static bool lockScreen();
    static bool openNotificationCenter();
    static constexpr quintptr nativeNotificationShortcutTag = 0x4d444e43;
  signals:
    void changed();
    void failed(const QString &reason);

  private:
    friend class WidgetRegression;
    struct Request {
        Command command;
        QVariant argument;
        QString brightnessId;
        QString brightnessScreen;
        int fields = 0;
        bool readWifiNetworks = false;
    };
    static SystemControlSnapshot perform(Request request, SystemControlSnapshot previous,
                                         const std::shared_ptr<std::atomic_bool>& alive,
                                         const std::shared_ptr<BluetoothConnections>& bluetooth);
    void enqueue(Request request);
    void start(Request request);
    void startPolling();
    void synchronizePolling();
    void refreshDevicePower();
#ifdef Q_OS_WIN
    class AudioOutputNotifications;
    std::unique_ptr<AudioOutputNotifications> m_audioOutputNotifications;
#endif
    std::shared_ptr<BluetoothConnections> m_bluetoothConnections;
    QString m_activeBluetoothId;
    Backend m_backend;
    std::shared_ptr<std::atomic_bool> m_workAlive = std::make_shared<std::atomic_bool>(true);
    bool m_workActive = false;
    PowerSource m_powerSource;
    QVector<PowerDevices::Device> m_devicePower;
    QFutureWatcher<QVector<PowerDevices::Device>> m_powerWatcher;
    Command m_activeCommand = Command::Refresh;
    quint64 m_radioGeneration = 0, m_powerGeneration = 0, m_activeRadioGeneration = 0;
    bool m_radioRequestPending = false, m_forceDevicePower = false;
    QElapsedTimer m_lastNetwork, m_lastBluetooth, m_lastBrightness;
    bool m_shellEnabled = false, m_details = false;
    QString m_detail, m_brightnessScreen;
    quint64 m_brightnessGeneration = 0, m_activeBrightnessGeneration = 0;
    bool m_brightnessNeedsRefresh = false;
    SystemControlSnapshot m_state;
    QTimer m_poll;
    QFutureWatcher<SystemControlSnapshot> m_watcher;
    Request m_activeSliderWrite{Command::Refresh, {}};
    QQueue<Request> m_pending;
};
