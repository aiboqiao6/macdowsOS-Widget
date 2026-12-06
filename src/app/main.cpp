#include "shell/applicationcatalog.h"
#include "platform/startupregistration.h"
#include "ui/macdialog.h"
#include "widgets/desktopwidget.h"
#include "ui/firstrunwizard.h"
#include "app/appsettings.h"
#include "app/fontsettings.h"
#include "config.h"
#include "shell/desktopbranding.h"
#include "shell/desktopcontroller.h"
#include <QCommandLineParser>
#include <QDebug>
#include "rendering/renderdiagnostics.h"

#include <QApplication>
#include "ui/liquidglassmenu.h"
#include "ui/windowtransitions.h"
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QScreen>
#include <QTimer>
#include <QQuickWindow>
#include <QSurfaceFormat>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

int main(int argc, char* argv[])
{
    // 必须在创建 QApplication 前启用小数缩放，保持 Qt 帧缓冲与桌面捕获的像素尺寸一致。
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

#ifdef Q_OS_WIN
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#endif
    QQuickWindow::setDefaultAlphaBuffer(true);
    auto surfaceFormat = QSurfaceFormat::defaultFormat();
    surfaceFormat.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    surfaceFormat.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(surfaceFormat);
    AppFonts::configurePlatformFontEngine();
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("macdowsOS Desktop"));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("open"), QStringLiteral("在文件资源管理器中打开文件夹"), QStringLiteral("folder")});
    parser.addOption({QStringLiteral("reveal"), QStringLiteral("在文件资源管理器中定位文件"), QStringLiteral("file")});
    parser.addPositionalArgument(QStringLiteral("folder"), QStringLiteral("要打开的文件夹"), QStringLiteral("[folder...]"));
    parser.process(app);
    auto folders = parser.positionalArguments();
    if (parser.isSet(QStringLiteral("open")))
        folders.prepend(parser.value(QStringLiteral("open")));
    const bool reveal = parser.isSet(QStringLiteral("reveal"));
    if (reveal && !folders.isEmpty())
        return 2;
    if (reveal)
        folders.append(parser.value(QStringLiteral("reveal")));
    if (!folders.isEmpty()) {
        int exitCode = 0;
        for (const auto &path : folders) {
            if (path.isEmpty() || path.contains(QChar::Null)) {
                exitCode = 2;
                continue;
            }
            const QString target = QDir::cleanPath(QDir::current().absoluteFilePath(path));
            const QString option = reveal ? QStringLiteral("--reveal") : QStringLiteral("--open");
            if (!ApplicationCatalog::launchFiles({option, target}))
                exitCode = 2;
        }
        return exitCode;
    }
#ifdef Q_OS_WIN
    // 全局互斥量保证托盘与配置只有一个进程管理；创建失败时退出，避免重复组件及并发写入。
    SetLastError(ERROR_SUCCESS);
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE,
        L"Global\\macdowsOS.Widget.Singleton.1");
    if (!instanceMutex)
        return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        qWarning("Another macdowsOS Desktop or legacy Widget instance is already running");
        MessageBoxW(nullptr,
            L"macdowsOS Desktop 或旧版 macdowsOS Widget 已在后台运行。\\n\\n"
            L"请从系统托盘打开已运行的程序。",
            L"macdowsOS Desktop 已在运行", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return 0;
    }
#endif

    QString migrationError;
    if (!DesktopBranding::initialize(&migrationError)) {
        qCritical().noquote() << migrationError;
        return 1;
    }
    app.setApplicationVersion(QString::fromLatin1(AppConfig::Version));
    app.setOrganizationName(QStringLiteral("macdowsOS"));
    if (!RenderDiagnostics::initialize())
        qWarning("Could not open the local rendering diagnostic log");
    for (QScreen* screen : QGuiApplication::screens()) {
        const QRect area = screen->geometry();
        RenderDiagnostics::write("display", QString("name=%1 geometry=%2,%3,%4x%5 DPR=%6 refreshHz=%7 depth=%8")
            .arg(screen->name()).arg(area.x()).arg(area.y()).arg(area.width()).arg(area.height())
            .arg(screen->devicePixelRatio()).arg(screen->refreshRate()).arg(screen->depth()));
    }
#ifdef Q_OS_WIN
    for (DWORD index = 0; ; ++index) {
        DISPLAY_DEVICEW adapter{};
        adapter.cb = sizeof(adapter);
        if (!EnumDisplayDevicesW(nullptr, index, &adapter, 0))
            break;
        RenderDiagnostics::write("display.adapter", QString("name=%1 GPU=%2 device=%3 flags=0x%4")
            .arg(QString::fromWCharArray(adapter.DeviceName), QString::fromWCharArray(adapter.DeviceString),
                 QString::fromWCharArray(adapter.DeviceID)).arg(adapter.StateFlags, 0, 16));
    }
#endif
    // 恢复窗口前注册内置苹方字体，确保控件、图库和桌面组件使用一致的字形度量。
    const QString pingFangFamily = DesktopWidget::pingFangFontFamily();
    QFont applicationFont(pingFangFamily);
    DesktopWidget::applyFontSmoothing(applicationFont);
    app.setFont(applicationFont);
    LiquidGlassMenu::installApplicationMenus();
    MacUi::install();
    WindowTransitions::install();
    // 组件隐藏后由托盘维持应用生命周期。
    app.setQuitOnLastWindowClosed(false);

    const QString configPath = QDir(QStandardPaths::writableLocation(
        QStandardPaths::AppConfigLocation)).filePath(QStringLiteral("widgets.json"));
    const bool firstRun = !QFileInfo::exists(configPath);
    QString startupMigrationError;
    if (!StartupRegistration::migrateLegacy(QCoreApplication::applicationFilePath(), &startupMigrationError))
        qWarning().noquote() << startupMigrationError;
    if (firstRun) {
        FirstRunWizard wizard;
        if (!wizard.run()) {
            DesktopWidget::shutdown();
            RenderDiagnostics::write("session.exit", "reason=first-run-cancelled exitCode=0");
            RenderDiagnostics::shutdown();
#ifdef Q_OS_WIN
            ReleaseMutex(instanceMutex);
            CloseHandle(instanceMutex);
#endif
            return 0;
        }
    }
    {
        DesktopWidget::setGlobalFontSmoothing(AppSettings().value("appearance/fontSmoothing", 4).toInt());
        const AppSettings saved;
        RenderDiagnostics::write("render.settings", QString("renderScale=%1 liveBackdrop=%2 lowPower=%3 mouseThrough=%4 material=liquidGlass fontSmoothing=%5")
            .arg(saved.value("performance/renderScale").toDouble())
            .arg(saved.value("appearance/liveBackdrop").toBool())
            .arg(saved.value("interaction/lowPowerRefresh").toBool())
            .arg(saved.value("interaction/mouseThrough").toBool())
            .arg(saved.value("appearance/fontSmoothing").toInt()));
    }

    // An explicit empty desktop is valid. Defaults are for absent/invalid layouts.
    bool validWidgetConfiguration = false;
    QList<DesktopWidget*> widgets = DesktopWidget::restoreWidgets(&validWidgetConfiguration);
    if (!validWidgetConfiguration) {
        widgets.append(new DesktopWidget(nullptr, DesktopWidget::CardKind::Battery, true));
        widgets.append(new DesktopWidget(nullptr, DesktopWidget::CardKind::Weather, false));
        widgets.append(new DesktopWidget(nullptr, DesktopWidget::CardKind::Clock, false));
        widgets.append(new DesktopWidget(nullptr, DesktopWidget::CardKind::Dictionary, false));
        for (DesktopWidget* widget : widgets)
            widget->show();
        widgets.first()->saveConfiguration();
    }
    DesktopWidget::initializeDesktopServices();
    if (firstRun)
        QTimer::singleShot(0, &app, &DesktopWidget::showSettingsDialog);
    auto* desktop = new DesktopController(&app);
    desktop->start();
    const int result = app.exec();
    delete desktop;
    DesktopWidget::shutdown();
    if (!AppSettings::flushPendingWrites())
        qWarning("Preference changes could not be saved before application exit");
    RenderDiagnostics::write("session.exit", QString("exitCode=%1").arg(result));
    RenderDiagnostics::shutdown();
#ifdef Q_OS_WIN
    ReleaseMutex(instanceMutex);
    CloseHandle(instanceMutex);
#endif
    return result;
}
