#pragma once
#include "shell/controls/systemcontrols.h"
#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
inline int runDesktopControlsProbe(QApplication &app, const QString &path) {
    QCoreApplication::setOrganizationName("macdowsOS-regression");
    QCoreApplication::setApplicationName("controls-probe");
    QStandardPaths::setTestModeEnabled(true);
    SystemControls controls;
    int phase = 0;
    const bool connectPairedLE = app.arguments().contains("--connect-paired-le");
    bool hardwareWrites = false, finished = false;
    QString requestedDevice, connectionOutcome;
    QJsonArray stages;
    const auto save = [&](bool timeout) {
        if (finished) return;
        finished = true;
        if (timeout && !requestedDevice.isEmpty()) connectionOutcome = "probe-timeout";
        const auto &state = controls.snapshot(); QJsonArray networks, devices, paired;
        for (const auto &device : PowerDevices::pairedBluetoothDevices())
            paired.append(QJsonObject{{"id",device.bluetoothAddress},{"lowEnergy",device.lowEnergy},{"randomAddress",device.randomAddress}});
        for (const auto &network : state.networks) networks.append(QJsonObject{{"ssid",network.name},{"signal",network.signal},{"observed",network.observed},{"connected",network.connected}});
        for (const auto &device : state.devices) devices.append(QJsonObject{{"id",device.id},{"name",device.name},{"connected",device.connected},{"connecting",device.connecting},{"battery",device.battery}});
        const QJsonObject result{{"initialized",state.initialized},{"timedOut",timeout},{"wifiAvailable",state.wifiAvailable},
            {"wifiScanLimited",state.wifiScanLimited},{"networkError",state.networkError},{"networks",networks},
            {"bluetoothAvailable",state.bluetoothAvailable},{"bluetoothOn",state.bluetoothOn},{"bluetoothError",state.bluetoothError},
            {"bluetoothConnecting",state.bluetoothConnecting},
            {"devices",devices},{"pairedCapabilities",paired},{"error",state.error},{"stages",stages},{"screenshot",false},
            {"hardwareWrites",hardwareWrites},{"connectionOutcome",connectionOutcome}};
        QFile file(path); if (!file.open(QIODevice::WriteOnly)) {app.exit(3);return;}
        file.write(QJsonDocument(result).toJson()); file.close(); app.exit(timeout ? 2 : 0);
    };
    QObject::connect(&controls, &SystemControls::changed, &app, [&] {
        if (!controls.snapshot().initialized) return;
        const auto &state = controls.snapshot();
        stages.append(QJsonObject{{"phase",phase},{"networks",state.networks.size()},{"devices",state.devices.size()},
            {"error",state.error},{"networkError",state.networkError},{"bluetoothError",state.bluetoothError}});
        if (phase == 0) {phase = 1; controls.setDetailsVisible(true,"bluetooth");}
        else if (phase == 1) {
            phase = 2;
            if (!connectPairedLE) { QTimer::singleShot(250, &app, [&] {save(false);}); return; }
            const auto paired = PowerDevices::pairedBluetoothDevices();
            const auto target = std::find_if(paired.cbegin(), paired.cend(), [](const auto &device) {
                return device.lowEnergy && device.paired;
            });
            if (target == paired.cend()) { connectionOutcome = "no-paired-le"; save(false); return; }
            if (target->connected) { connectionOutcome = "already-connected"; save(false); return; }
            requestedDevice = target->bluetoothAddress;
            hardwareWrites = true;
            controls.request(SystemControls::Command::ConnectBluetooth, requestedDevice);
        } else if (phase == 2 && !requestedDevice.isEmpty() && controls.bluetoothOperation(requestedDevice).isEmpty()) {
            const auto target = std::find_if(state.devices.cbegin(), state.devices.cend(), [&](const auto &device) {
                return PowerDevices::normalizedBluetoothAddress(device.id) == requestedDevice;
            });
            if (target != state.devices.cend() && target->connected) {connectionOutcome = "connected"; save(false);}
            else if (!state.bluetoothError.isEmpty() || !state.error.isEmpty()
                || (target != state.devices.cend() && !target->connecting)) {connectionOutcome = "failed"; save(false);}
        }
    });
    QTimer timeout; timeout.setSingleShot(true); timeout.setInterval(connectPairedLE ? 25000 : 20000);
    QObject::connect(&timeout, &QTimer::timeout, &app, [&] {save(true);}); timeout.start();
    controls.setDetailsVisible(true,"wifi");
    const int result = app.exec(); controls.setDetailsVisible(false); controls.setEnabled(false); return result;
}
