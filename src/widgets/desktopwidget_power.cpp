#include "widgets/desktopwidget.h"
#include "platform/powerdevices.h"
#include "widgets/cardmetrics.h"

void DesktopWidget::refreshBattery()
{
    const int previousLevel = m_batteryLevel;
    const bool previousCharging = m_charging;
    const bool previousHasBattery = m_hasBattery;
    const auto status = PowerDevices::powerStatus();
    m_hasBattery = status.hasBattery;
    m_charging = status.charging;
    m_batteryLevel = status.level;

    // 外设连接变化较慢，首次立即读取，之后每三十秒刷新。
    if (m_devicePollCount == 0)
        refreshConnectedDevices();
    m_devicePollCount = (m_devicePollCount + 1) % 15;

    const bool changed = previousLevel != m_batteryLevel
                         || previousCharging != m_charging
                         || previousHasBattery != m_hasBattery;
    // The application tray polls power independently of battery cards.
    if (changed)
        update();
}

void DesktopWidget::refreshConnectedDevices()
{
    if (m_deviceWatcher.isRunning())
        return;
    // Device discovery is shared with the shell and other battery cards.
    m_deviceWatcher.setFuture(PowerDevices::requestDeviceSnapshot());
}
