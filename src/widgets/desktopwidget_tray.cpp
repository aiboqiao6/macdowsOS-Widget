#include "widgets/desktopwidget.h"
#include "app/appsettings.h"
#include "shell/shellpreferences.h"
#include "rendering/renderdiagnostics.h"
#include <QApplication>
#include <QCursor>
#include <QAction>
#include "ui/liquidglassmenu.h"
#include <QPainter>
#include <QPixmap>
#include <QSystemTrayIcon>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QSignalBlocker>
#include "platform/powerdevices.h"
#include "shell/shellappearance.h"

QSystemTrayIcon* DesktopWidget::m_trayIcon = nullptr;
QAction* DesktopWidget::m_visibilityAction = nullptr;
QAction* DesktopWidget::m_rearrangeAction = nullptr;
QAction* DesktopWidget::m_startupAction = nullptr;
QTimer* DesktopWidget::s_trayClickTimer = nullptr;
QTimer* DesktopWidget::s_trayPowerTimer = nullptr;
QPointer<LiquidGlassMenu> DesktopWidget::s_trayMenu;

void DesktopWidget::initializeDesktopServices()
{
    setupTrayIcon();
}

QIcon DesktopWidget::createTrayIcon()
{
    const int edge = qRound(ShellAppearance::number("tray.iconSize"));
    QPixmap pixmap(edge, edge);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const auto power = PowerDevices::powerStatus();
    drawBatteryIcon(painter, QRectF(edge * ShellAppearance::number("tray.iconXRatio"),
                                  edge * ShellAppearance::number("tray.iconYRatio"),
                                  edge * ShellAppearance::number("tray.iconWidthRatio"),
                                  edge * ShellAppearance::number("tray.iconHeightRatio")),
                    power.hasBattery ? power.level : -1, power.charging);
    return QIcon(pixmap);
}

void DesktopWidget::setupTrayIcon()
{
    if (m_trayIcon || !QSystemTrayIcon::isSystemTrayAvailable())
        return;

    auto* menu = new LiquidGlassMenu(QApplication::font());
    s_trayMenu = menu;

    m_visibilityAction = menu->addAction(QString());
    connect(m_visibilityAction, &QAction::triggered, qApp, &DesktopWidget::toggleWidgetVisibility);

    auto* libraryAction = menu->addAction(QStringLiteral("添加小组件…"));
    connect(libraryAction, &QAction::triggered, qApp, &DesktopWidget::showWidgetLibrary);

    m_rearrangeAction = menu->addAction(QString());
    connect(m_rearrangeAction, &QAction::triggered, qApp, &DesktopWidget::rearrangeWidgets);

    auto* settingsAction = menu->addAction(QStringLiteral("设置…"));
    connect(settingsAction, &QAction::triggered, qApp, &DesktopWidget::showSettingsDialog);

    menu->addSeparator();
    for (const auto& item : QList<QPair<QString, QString>>{{"shell/dock/enabled", "显示程序坞"}, {"shell/bar/enabled", "显示菜单栏"}}) {
        auto* toggle = menu->addAction(item.second); toggle->setCheckable(true);
        toggle->setChecked(ShellPreferences::instance()->value(item.first, true).toBool());
        connect(toggle, &QAction::triggered, menu, [key=item.first](bool on) { ShellPreferences::instance()->setValue(key, on); });
        connect(ShellPreferences::instance(), &ShellPreferences::changed, toggle, [toggle, key=item.first](const QString& changed) { if (changed==key) toggle->setChecked(ShellPreferences::instance()->value(key).toBool()); });
    }
    m_startupAction = menu->addAction(QStringLiteral("开机自启动"));
    m_startupAction->setCheckable(true);
    m_startupAction->setChecked(isStartupEnabled());
    connect(m_startupAction, &QAction::toggled, qApp, &DesktopWidget::setStartupEnabled);

    menu->addSeparator();
    auto* logsAction = menu->addAction(QStringLiteral("打开渲染日志文件夹"));
    logsAction->setEnabled(!RenderDiagnostics::logPath().isEmpty());
    connect(logsAction, &QAction::triggered, qApp, []() {
        const QString path = RenderDiagnostics::logPath();
        if (!path.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    });
    menu->addSeparator();
    auto* quitAction = menu->addAction(QStringLiteral("退出"));
    connect(quitAction, &QAction::triggered, qApp, []() {
        if (confirmCustomWidgetEditorClose()) qApp->quit();
    });

    m_trayIcon = new QSystemTrayIcon(qApp);
    refreshTrayPower();
    s_trayPowerTimer = new QTimer(qApp);
    s_trayPowerTimer->setInterval(qRound(ShellAppearance::number("tray.powerPollMs")));
    connect(s_trayPowerTimer, &QTimer::timeout, qApp, &DesktopWidget::refreshTrayPower);
    s_trayPowerTimer->start();
    // Windows may replace setContextMenu() with a native solid menu. Always
    // enter our QWidget popup path so the GL material and fades actually run.
    m_trayIcon->setProperty("glassContextMenu", QVariant::fromValue<QObject*>(menu));
    s_trayClickTimer = new QTimer(qApp);
    s_trayClickTimer->setSingleShot(true);
    s_trayClickTimer->setInterval(QApplication::doubleClickInterval());
    connect(s_trayClickTimer, &QTimer::timeout, qApp, &DesktopWidget::toggleWidgetVisibility);
    connect(m_trayIcon, &QSystemTrayIcon::activated, qApp,
            [menu](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Context) {
                    s_trayClickTimer->stop();
                    // QMenu owns focus while the popup is open.
                    menu->popup(QCursor::pos());
                    return;
                }
                if (reason == QSystemTrayIcon::Trigger)
                    s_trayClickTimer->start();
                else if (reason == QSystemTrayIcon::DoubleClick) {
                    s_trayClickTimer->stop();
                    toggleWidgetVisibility();
                }
            });
    m_trayIcon->show();
    updateTrayVisibilityLabel();
    updateRearrangeLabel();
}

void DesktopWidget::updateTrayVisibilityLabel()
{
    if (!m_visibilityAction)
        return;
    bool anyVisible = false;
    for (DesktopWidget* widget : s_instances)
        anyVisible = anyVisible || widget->isVisible();
    m_visibilityAction->setEnabled(!s_instances.isEmpty());
    m_visibilityAction->setText(anyVisible ? QStringLiteral("隐藏所有组件")
                                           : QStringLiteral("显示所有组件"));
}

void DesktopWidget::toggleWidgetVisibility()
{
    bool anyVisible = false;
    for (DesktopWidget* widget : s_instances)
        anyVisible = anyVisible || widget->isVisible();
    for (DesktopWidget* widget : s_instances) {
        if (anyVisible) {
            widget->hide();
        } else {
            widget->show();
            widget->captureDesktopBackdrop();
        }
    }
    updateTrayVisibilityLabel();
    saveAllConfigurations();
}

void DesktopWidget::updateRearrangeLabel()
{
    if (m_rearrangeAction) {
        m_rearrangeAction->setText(QStringLiteral("重新排列组件"));
        m_rearrangeAction->setEnabled(!s_instances.isEmpty());
    }
}

void DesktopWidget::rearrangeWidgets()
{
    arrangeGroup();
    saveAllConfigurations();
    updateRearrangeLabel();
}

void DesktopWidget::refreshTrayPower()
{
    if (!m_trayIcon) return;
    const auto power = PowerDevices::powerStatus();
    const QString tooltip = power.hasBattery
        ? QStringLiteral("macdowsOS Desktop  ·  %1%").arg(power.level)
        : QStringLiteral("macdowsOS Desktop  ·  电源适配器");
    const QString state = QStringLiteral("%1:%2:%3").arg(power.hasBattery).arg(power.level).arg(power.charging);
    if (m_trayIcon->property("powerState").toString() == state) return;
    m_trayIcon->setProperty("powerState", state);
    m_trayIcon->setIcon(createTrayIcon());
    m_trayIcon->setToolTip(tooltip);
}
