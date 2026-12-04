#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include "menubarwindow.h"
#include "shellmotion.h"
#include <QCursor>
#include <QSignalBlocker>
#include "applicationcatalog.h"
#include "finder/FileLocations.h"
#include "finder/NativeShell.h"
#include "media/systemmediasession.h"
#include "shellpreferences.h"
#include "systemcontrols.h"
#include "ui/liquidglassmenu.h"
#include "windowmodel.h"
#include <QApplication>
#include <QtConcurrentRun>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QPainter>
#include <QPixmapCache>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QSet>
#include <QScreen>
#include <QUrl>
#include <QQuickWindow>
#include <QJSValue>
#include <QPointer>
#include <algorithm>
#include <array>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif
namespace {
// SkyLight animator mode 1 uses x(u) = y(u) = 3u² - 2u³.
qreal revealCurve(qreal time, qreal seconds) {
    if (time <= 0 || time >= 1)
        return time;
    const qreal tolerance = 1 / (200 * seconds);
    const auto coordinate = [](qreal u) {
        return u * std::fma(std::fma(-2.0, u, 3.0), u, 0.0);
    };

    qreal u = time;
    for (int i = 0; i < 8; ++i) {
        const qreal error = coordinate(u) - time;
        if (qAbs(error) < tolerance)
            return coordinate(u);
        const qreal slope = std::fma(-6.0, u, 6.0) * u;
        if (qAbs(slope) < 1e-6)
            break;
        u -= error / slope;
    }

    qreal lower = 0;
    qreal upper = 1;
    u = time;
    while (lower < upper) {
        const qreal x = coordinate(u);
        if (qAbs(x - time) < tolerance)
            break;
        if (time > x)
            lower = u;
        else
            upper = u;
        const qreal middle = std::fma(upper - lower, 0.5, lower);
        if (middle == u)
            break;
        u = middle;
    }
    return coordinate(u);
}

constexpr std::array wifiScanSymbols{"wifi-scan-first", "wifi-scan-second", "wifi-scan-third"};

QString statusSymbol(const QString &id, const SystemControlSnapshot &state, bool focus,
                     bool playing, size_t wifiScanFrame) {
    if (id == "wifi") {
        if (state.wifiConnecting && !state.wifiConnected)
            return QString::fromLatin1(wifiScanSymbols.at(wifiScanFrame));
        if (!state.wifiOn) return "wifi-off";
        if (state.wifiConnectionKnown && !state.wifiConnected) return "wifi-disconnected";
        const auto network = std::find_if(state.networks.cbegin(), state.networks.cend(),
            [](const DesktopNetwork &entry) { return entry.connected; });
        const int signal = state.wifiSignal >= 0 ? state.wifiSignal
            : (network != state.networks.cend() ? network->signal : -1);
        if (signal >= 0 && signal <= 33) return "wifi-low";
        if (signal >= 0 && signal <= 66) return "wifi-medium";
    } else if (id == "battery") {
        if (!state.hasBattery || state.battery < 0) return "battery-unavailable";
        if (state.charging) return "battery-charging";
        if (state.acPower) return "battery-ac";
        static const QStringList levels{"battery-empty", "battery-low", "battery-half", "battery-high", "battery"};
        return levels.at(qBound(0, qRound(state.battery / 25.0), 4));
    } else if (id == "sound") {
        if (state.muted || !state.volume) return "sound-muted";
        if (state.volume <= 33) return "sound-low";
        if (state.volume <= 66) return "sound-medium";
    } else if (id == "focus" && focus) {
        return "focus-on";
    } else if (id == "media" && playing) {
        return "media-playing";
    } else if (id == "mirror" && !state.displayMirroring) {
        return "mirror-off";
    }
    return id;
}

void paintStatusSymbol(QPainter &p, const QRectF &box, const QString &symbol, const QColor &ink) {
    const QString key = QStringLiteral("menubar-native:%1:%2").arg(symbol, ink.name(QColor::HexArgb));
    QPixmap pixmap;
    if (!QPixmapCache::find(key, &pixmap)) {
        if (!pixmap.load(QStringLiteral(":/desktop/menubar/%1.png").arg(symbol)))
            return;
        QPainter tint(&pixmap);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(pixmap.rect(), ink);
        tint.end();
        QPixmapCache::insert(key, pixmap);
    }
    const auto size = QSizeF(pixmap.size()).scaled(box.size(), Qt::KeepAspectRatio);
    p.drawPixmap(QRectF(box.center() - QPointF(size.width(), size.height()) / 2, size), pixmap, pixmap.rect());
}

const QStringList &menuOrder() {
    static const QStringList order{"system", "app", "file", "edit", "view", "go", "window", "help"};
    return order;
}

void populateFinderMenu(LiquidGlassMenu *menu, const QVariantList &entries, QWindow *host,
                        const std::function<void(const QString &)> &dispatch, bool canRestoreTile) {
    QStringList recentPaths;
    QList<QPointer<QAction>> recentActions;
    for (const auto &value : entries) {
        const auto entry = value.toMap();
        if (entry.value("separator").toBool()) {
            menu->addSeparator();
            continue;
        }
        const auto title = entry.value("text").toString();
        const auto command = entry.value("command").toString();
        const auto shortcut = entry.value("shortcut").toString();
        const bool enabled = entry.value("enabled", true).toBool()
            && (command != QStringLiteral("shell:window:restore") || canRestoreTile);
        const auto children = entry.value("children").toList();
        if (entry.contains("children")) {
            auto *submenu = new LiquidGlassMenu(menu->font(), menu, LiquidGlassMenu::Presentation::MenuBar);
            submenu->setTitle(title);
            submenu->setHostWindow(host);
            menu->addMenu(submenu)->setEnabled(enabled && !children.isEmpty());
            populateFinderMenu(submenu, children, host, dispatch, canRestoreTile);
            continue;
        }
        auto *action = menu->addAction(shortcut.isEmpty() ? title : title + QLatin1Char('\t') + shortcut);
        action->setData(command);
        action->setEnabled(enabled);
        action->setCheckable(entry.value("checkable").toBool());
        action->setChecked(entry.value("checked").toBool());
        QObject::connect(action, &QAction::triggered, menu, [dispatch, command] { dispatch(command); });
        const QString prefix = QStringLiteral("recentFolder:");
        if (command.startsWith(prefix)) {
            recentPaths.append(command.mid(prefix.size()));
            recentActions.append(action);
        }
    }
    if (recentPaths.isEmpty())
        return;

    menu->setToolTipsVisible(true);
    auto *watcher = new QFutureWatcher<QString>(menu);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, watcher, &QObject::deleteLater);
    QObject::connect(menu, &QObject::destroyed, watcher, &QFutureWatcher<QString>::cancel);
    if (auto *parentMenu = qobject_cast<QMenu *>(menu->parentWidget()))
        QObject::connect(parentMenu, &QMenu::aboutToHide, watcher, &QFutureWatcher<QString>::cancel);
    QObject::connect(watcher, &QFutureWatcher<QString>::resultReadyAt, menu,
                     [watcher, recentActions, recentPaths](int index) {
        const auto &action = recentActions[index];
        if (!action)
            return;
        const QString target = watcher->resultAt(index);
        if (target.isEmpty()) {
            action->setToolTip(QStringLiteral("目前无法访问此文件夹"));
        } else if (target != recentPaths[index]) {
            const QString name = QUrl(target).fileName();
            if (!name.isEmpty())
                action->setText(name);
        }
    });
    watcher->setFuture(QtConcurrent::run([recentPaths](QPromise<QString> &promise) {
        for (const auto &path : recentPaths) {
            if (promise.isCanceled())
                break;
            promise.addResult(FileLocations::normalizeFolder(path));
        }
    }));
}

const QHash<QString, QString> &applicationMenus() {
    static const QHash<QString, QString> menus{
        {"file", "文件"}, {"edit", "编辑"}, {"view", "显示"},
        {"go", "前往"}, {"window", "窗口"}, {"help", "帮助"}};
    return menus;
}


}

MenuBarWindow::MenuBarWindow(ApplicationCatalog *apps, WindowModel *windows, SystemControls *system,
                             std::function<void(const QString &)> action)
    : ShellSurface("desktopMenuBar"), m_apps(apps), m_windows(windows), m_system(system),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("菜单栏"));
    setAcceptDrops(true);
    setProperty("windowTransitionsExcluded", true);
    setGlassRadius(0);
    connect(windows, &WindowModel::changed, this, &MenuBarWindow::rebuild);
    m_finderMenuRefresh.setInterval(100);
    connect(&m_finderMenuRefresh, &QTimer::timeout, this, [this] {
        if (!m_finderMenuWindow || !m_finderMenuWindow->isVisible()) {
            m_menu->hide();
            return;
        }
        const auto context = finderMenuContext(m_finderMenuWindow, m_openMenu);
        if (!context.isEmpty() && context != m_finderMenuContext)
            presentMenu(m_openMenu, m_menu->pos(), context);
    });
    connect(apps, &ApplicationCatalog::changed, this, &MenuBarWindow::rebuild);
    connect(&m_reveal, &QVariantAnimation::valueChanged, this, [this] {
        const qreal duration = m_reveal.duration();
        const qreal time = qBound(0., m_reveal.currentTime() / duration, 1.);
        const qreal start = m_reveal.startValue().toReal();
        const qreal end = m_reveal.endValue().toReal();
        m_hiddenProgress = std::fma(end - start, revealCurve(time, duration / 1000), start);
        move(revealPosition());
    });
    connect(&m_reveal, &QVariantAnimation::finished, this, &MenuBarWindow::updateBackground);
    connect(system, &SystemControls::changed, this, &MenuBarWindow::rebuild);
    connect(SystemMediaSession::instance(), &SystemMediaSession::changed, this,
            &MenuBarWindow::rebuild);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == "shell/theme")
                    m_trayPoll.setInterval(qRound(ShellAppearance::number("bar.trayPollMs")));
                if (key.startsWith("shell/bar/") || key.startsWith("shell/clock/") ||
                    key == "shell/display")
                    applyPreferences();
                else if (key == "shell/focus" || key == "shell/battery/percent")
                    rebuild();
            });
    connect(&m_wifiScan, &QTimer::timeout, this, [this] {
        m_wifiScanFrame = (m_wifiScanFrame + 1) % wifiScanSymbols.size();
        update();
    });
    m_clock.setSingleShot(true);
    m_clock.setTimerType(Qt::PreciseTimer);
    connect(&m_clock, &QTimer::timeout, this, [this] {
        rebuild();
        scheduleClock();
    });
    m_edge.setInterval(qRound(ShellAppearance::number("bar.edgePollMs")));
    connect(&m_edge, &QTimer::timeout, this, [this] { checkHidden(); });
    m_edgeDwell.setSingleShot(true);
    m_edgeDwell.setTimerType(Qt::PreciseTimer);
    connect(&m_edgeDwell, &QTimer::timeout, this, [this] { checkHidden(m_pendingDwell); });
#ifdef Q_OS_WIN
    m_applicationMenuPoll.setInterval(1500);
    connect(&m_applicationMenuPoll, &QTimer::timeout, this, &MenuBarWindow::refreshApplicationMenu);
    connect(&m_applicationMenuScan, &QFutureWatcherBase::finished, this, [this] {
        m_applicationMenuScanning = false;
        if (m_applicationMenuQueryWindow != m_applicationMenuWindow ||
            m_applicationMenuQueryProcess != m_applicationMenuProcess) {
            refreshApplicationMenu();
            return;
        }
        auto items = m_applicationMenuScan.result();
        if (items != m_applicationMenu) {
            m_applicationMenu = std::move(items);
            ++m_applicationMenuRevision;
            rebuild();
        }
    });
    m_trayPoll.setInterval(qRound(ShellAppearance::number("bar.trayPollMs")));
    connect(&m_trayPoll, &QTimer::timeout, this, &MenuBarWindow::refreshTray);
    connect(&m_trayScan, &QFutureWatcherBase::finished, this, [this] {
        auto icons = m_trayScan.result();
        if (icons == m_trayIcons)
            return;
        m_trayIcons = std::move(icons);
        rebuild();
    });
#endif
    applyPreferences();
}
MenuBarWindow::~MenuBarWindow() {
    auto *menu = m_menu;
    m_menu = nullptr;
    delete menu;
    releaseWorkArea();
}
void MenuBarWindow::releaseWorkArea() {
#ifdef Q_OS_WIN
    if (m_registered) {
        APPBARDATA data{sizeof(data)};
        data.hWnd = reinterpret_cast<HWND>(winId());
        SHAppBarMessage(ABM_REMOVE, &data);
        m_registered = false;
        m_reservedMonitor = {};
        m_reservedNative = {};
        m_reservedHeight = 0;
    }
#endif
}
void MenuBarWindow::reserveWorkArea(bool force) {
#ifdef Q_OS_WIN
    if (!ShellPreferences::instance()->value("shell/bar/reserve").toBool())
        return;
    APPBARDATA data{sizeof(data)};
    data.hWnd = reinterpret_cast<HWND>(winId());
    if (!m_registered) {
        data.uCallbackMessage = WM_APP + 321;
        m_registered = SHAppBarMessage(ABM_NEW, &data) != 0;
    }
    if (!m_registered)
        return;
    const qreal dpr = screen()->devicePixelRatio();
    MONITORINFO monitor{sizeof(monitor)};
    if (!m_targetScreen || !GetMonitorInfoW(MonitorFromWindow(data.hWnd, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    const QRect monitorRect(monitor.rcMonitor.left, monitor.rcMonitor.top,
                            monitor.rcMonitor.right - monitor.rcMonitor.left,
                            monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    const int barHeight = qRound(m_rest.height() * dpr);
    if (!force && monitorRect == m_reservedMonitor && barHeight == m_reservedHeight) {
        data.rc = {m_reservedNative.left(), m_reservedNative.top(), m_reservedNative.right() + 1, m_reservedNative.bottom() + 1};
    } else {
        data.rc = monitor.rcMonitor;
        data.uEdge = ABE_TOP;
        SHAppBarMessage(ABM_QUERYPOS, &data);
        data.rc.bottom = data.rc.top + barHeight;
    }
    data.uEdge = ABE_TOP;
    const QRect requested(data.rc.left, data.rc.top, data.rc.right - data.rc.left, data.rc.bottom - data.rc.top);
    if (requested != m_reservedNative || monitorRect != m_reservedMonitor) {
        if (!SHAppBarMessage(ABM_SETPOS, &data))
            return;
        m_reservedNative = QRect(data.rc.left, data.rc.top, data.rc.right - data.rc.left, data.rc.bottom - data.rc.top);
    }
    m_reservedMonitor = monitorRect;
    m_reservedHeight = barHeight;
    const QRect screen = m_targetScreen->geometry();
    m_rest = QRect(screen.left() + qRound((m_reservedNative.left() - monitorRect.left()) / dpr),
                   screen.top() + qRound((m_reservedNative.top() - monitorRect.top()) / dpr),
                   qMax(1, qRound(m_reservedNative.width() / dpr)), m_rest.height());
    setFixedSize(m_rest.size());
    move(revealPosition());
#endif
}
void MenuBarWindow::applyPreferences() {
    if (m_applying)
        return;
    m_applying = true;
    m_edgeDwell.stop();
    auto *prefs = ShellPreferences::instance();
    QScreen *target = QGuiApplication::primaryScreen();
    for (auto *s : QGuiApplication::screens())
        if (s->name() == prefs->value("shell/display").toString())
            target = s;
    m_targetScreen = target;
    if (!prefs->value("shell/bar/enabled", true).toBool()) {
        releaseWorkArea();
        hide();
        m_clock.stop();
        m_wifiScan.stop();
        m_trayPoll.stop();
        m_applicationMenuPoll.stop();
        m_edge.stop();
        m_reveal.stop();
        updateBackground();
        m_controlAnchor = {};
        m_applying = false;
        emit controlAnchorChanged();
        return;
    }
    if (!prefs->value("shell/bar/reserve").toBool())
        releaseWorkArea();
    updateBackground();
    if (target) {
        QFont barFont = font();
        barFont.setPixelSize(textSize());
        const int minimumHeight = qRound(ShellAppearance::number("bar.height"));
        const int contentHeight = QFontMetrics(barFont).height() +
                                  4 * qRound(ShellAppearance::number("bar.verticalPadding"));
        m_rest = QRect(target->geometry().topLeft(),
                       QSize(target->geometry().width(), qMax(minimumHeight, contentHeight)));
        setFixedSize(m_rest.size());
        move(revealPosition());
        show();
        raise();
        reserveWorkArea();
    }
#ifdef Q_OS_WIN
    if (!m_trayPoll.isActive()) {
        refreshTray();
        m_trayPoll.start();
    }
#endif
    scheduleClock();
    if (prefs->value("shell/bar/autoHide").toInt() != 0)
        m_edge.start();
    else {
        m_edge.stop();
        animateHidden(false);
    }
    rebuild();
    m_applying = false;
#ifdef Q_OS_WIN
    m_applicationMenuPoll.start();
    refreshApplicationMenu();
#endif
    emit controlAnchorChanged();
}
int MenuBarWindow::textSize() const { return qRound(ShellAppearance::number("bar.textSize")); }
QPoint MenuBarWindow::revealPosition() const {
    const qreal retained = ShellAppearance::number("bar.height") -
                           ShellAppearance::number("bar.hideTravel");
    return m_rest.topLeft() -
           QPoint(0, qRound(qMax(0., m_rest.height() - retained) * m_hiddenProgress));
}
void MenuBarWindow::scheduleClock() {
    const int interval =
        ShellPreferences::instance()->value("shell/clock/seconds").toBool() ? 1000 : 60000;
    m_clock.start(interval - int(QDateTime::currentMSecsSinceEpoch() % interval));
}
void MenuBarWindow::rebuild() {
    auto *prefs = ShellPreferences::instance();
    const auto active = m_windows->activeWindow();
    if (m_menu && m_menu->isVisible() && m_openMenu != "system" &&
        (m_menuOwner != active.id || m_menuOwnerProcess != active.process))
        m_menu->hide();
    const bool ownApplication = active.process == QCoreApplication::applicationPid();
    m_application = ownApplication ? QGuiApplication::applicationDisplayName()
                                 : active.id ? QFileInfo(active.executable).completeBaseName() : QStringLiteral("访达");
    for (const auto &app : m_apps->applications())
        if (!ownApplication && !active.executable.isEmpty() &&
            QDir::fromNativeSeparators(app.target)
                    .compare(QDir::fromNativeSeparators(active.executable), Qt::CaseInsensitive) ==
                0) {
            m_application = app.name;
            break;
        }
    const bool finder = active.id && ownApplication && active.executable == "builtin:finder";
    if (finder)
        m_application = QStringLiteral("访达");
    const quintptr menuWindow = finder ? 0 : active.id;
    const quint32 menuProcess = menuWindow ? active.process : 0;
    if (m_applicationMenuWindow != menuWindow || m_applicationMenuProcess != menuProcess) {
        m_applicationMenuWindow = menuWindow;
        m_applicationMenuProcess = menuProcess;
        m_applicationMenu = ApplicationMenu::readNative(menuWindow, menuProcess);
        ++m_applicationMenuRevision;
        refreshApplicationMenu();
    }
    m_applicationMenuHits.clear();
    QStringList parts, widestParts;
    QFont clockFont = font();
    clockFont.setPixelSize(textSize());
    clockFont.setWeight(QFont::Medium);
    const QFontMetrics clockMetrics(clockFont);
    const QLocale locale;
    const QDateTime now = QDateTime::currentDateTime();
    if (prefs->value("shell/clock/date", true).toBool()) {
        parts << now.toString("M月d日");
        widestParts << QStringLiteral("00月00日");
    }
    if (prefs->value("shell/clock/weekday", true).toBool()) {
        parts << locale.dayName(now.date().dayOfWeek(), QLocale::ShortFormat);
        QString widestDay;
        for (int day = 1; day <= 7; ++day) {
            const auto name = locale.dayName(day, QLocale::ShortFormat);
            if (clockMetrics.horizontalAdvance(name) > clockMetrics.horizontalAdvance(widestDay))
                widestDay = name;
        }
        widestParts << widestDay;
    }
    const bool hour24 = prefs->value("shell/clock/24hour", true).toBool();
    const bool seconds = prefs->value("shell/clock/seconds").toBool();
    parts << now.toString(hour24 ? (seconds ? "HH:mm:ss" : "HH:mm")
                                : (seconds ? "AP h:mm:ss" : "AP h:mm"));
    if (!hour24) {
        const QString am = QTime(0, 0).toString("AP"), pm = QTime(12, 0).toString("AP");
        widestParts << (clockMetrics.horizontalAdvance(am) > clockMetrics.horizontalAdvance(pm)
                            ? am : pm);
    }
    widestParts << (seconds ? QStringLiteral("00:00:00") : QStringLiteral("00:00"));
    QChar widestDigit = '0';
    for (QChar digit = '1'; digit <= QChar('9'); digit = QChar(digit.unicode() + 1))
        if (clockMetrics.horizontalAdvance(digit) > clockMetrics.horizontalAdvance(widestDigit))
            widestDigit = digit;
    m_time = parts.join(' ');
    const int clockWidth = clockMetrics.horizontalAdvance(widestParts.join(' ').replace('0', widestDigit));
    m_items.clear();
    m_hits.clear();
    QFont regularFont = clockFont;
    regularFont.setWeight(QFont::Normal);
    const QFontMetrics regularMetrics(regularFont);
    const qreal edge = ShellAppearance::number("bar.edgePadding");
    const qreal pad = ShellAppearance::number("bar.itemPadding");
    const qreal gap = ShellAppearance::number("bar.itemGap");
    const qreal menuPadding = ShellAppearance::number("bar.menuPadding");
    const qreal insetY = ShellAppearance::number("bar.verticalPadding");
    const qreal itemHeight = qMax(1., height() - 2 * insetY);
    const qreal iconItemWidth = qMax(itemHeight, textSize() + pad);
    qreal left = edge, right = width() - edge;
    auto rightItem = [&](const QString &id, const QString &title, qreal itemWidth) {
        right -= itemWidth;
        const QRectF item(right, insetY, itemWidth, itemHeight);
        m_items[id] = item;
        addHit(item, id, title,
               [this, id] { m_action(id == "clock" ? "notifications" : "panel:" + id); });
        right -= gap;
    };
    const qreal clockSpace = right - left - 2 * iconItemWidth - 2 * gap;
    if (clockSpace >= clockMetrics.horizontalAdvance(QChar(0x2026)) + pad)
        rightItem("clock", m_time, qMin(clockSpace, clockWidth + 2 * pad));
    rightItem("control", QStringLiteral("控制中心"), iconItemWidth + gap);
    auto add = [&](const QString &id, const QString &label, qreal itemWidth, bool enabled = true) {
        if (itemWidth <= 0 || left + itemWidth > right)
            return;
        const QRectF item(left, insetY, itemWidth, itemHeight);
        m_items[id] = item;
        left += itemWidth + gap;
        addHit(item, id, label,
               [this, id, item] { showMenu(id, mapToGlobal(item.bottomLeft().toPoint())); }, enabled);
    };
    add("system", QStringLiteral("系统菜单"), iconItemWidth);
    const qreal appLimit = qMin(right - left, width() * ShellAppearance::number("bar.appWidthFraction"));
    QFont appFont = clockFont;
    appFont.setWeight(QFont::DemiBold);
    const qreal appWidth = QFontMetricsF(appFont).horizontalAdvance(m_application) + 2 * menuPadding;
    add("app", m_application, qMin(appLimit, appWidth), finder);
    if (finder) {
        for (const QString &id : menuOrder().mid(2)) {
            const auto title = applicationMenus().value(id);
            add(id, title, regularMetrics.horizontalAdvance(title) + 2 * menuPadding);
        }
    } else {
        for (qsizetype i = 0; i < m_applicationMenu.size(); ++i) {
            const auto &item = m_applicationMenu.at(i);
            const auto id = QStringLiteral("application-menu:%1:%2").arg(m_applicationMenuRevision).arg(i);
            add(id, item.title, regularMetrics.horizontalAdvance(item.title) + 2 * menuPadding, item.enabled);
            if (m_items.contains(id))
                m_applicationMenuHits.insert(id, item);
        }
    }
    const auto &state = m_system->snapshot();
    static const QHash<QString, QString> statusTitles{
        {"search", "聚焦搜索"}, {"wifi", "Wi‑Fi"}, {"battery", "电池"},
        {"display", "显示器"}, {"media", "播放中"}, {"sound", "声音"},
        {"bluetooth", "蓝牙"}, {"focus", "专注模式"}, {"mirror", "屏幕镜像"},
        {"nearby", "隔空投送"}, {"user", "快速用户切换"}, {"input", "输入法"},
        {"backup", "时间机器"}
    };
    for (const QString &id :
         QStringList{"search", "wifi", "battery", "display", "media", "sound", "bluetooth",
                     "focus", "mirror", "user", "input"}) {
        const int policy = prefs->value("shell/bar/" + id).toInt();
        bool usingNow = true;
        if (id == "wifi")
            usingNow = state.wifiAvailable && (state.wifiOn || state.wifiConnecting);
        else if (id == "bluetooth")
            usingNow = state.bluetoothAvailable && state.bluetoothOn;
        else if (id == "battery")
            usingNow = state.hasBattery;
        else if (id == "sound")
            usingNow = state.audioAvailable && !state.muted;
        else if (id == "media")
            usingNow = SystemMediaSession::instance()->snapshot().available;
        else if (id == "focus")
            usingNow = prefs->value("shell/focus").toBool();
        else if (id == "mirror")
            usingNow = state.displayMirroring;
        if (policy == 0 || (policy == 2 && !usingNow))
            continue;
        const QString text = id == "battery" && prefs->value("shell/battery/percent", true).toBool()
                                 ? state.batteryPercentage() : QString{};
        const qreal size = iconItemWidth + (text.isEmpty() ? 0 : regularMetrics.horizontalAdvance(text) + pad);
        if (right - size < left)
            continue;
        QString title = statusTitles.value(id, id);
        if (id == "battery") {
            title = state.batteryPercentage();
            if (title.isEmpty())
                title = state.batteryPresenceKnown && !state.hasBattery
                    ? QStringLiteral("无电池") : QStringLiteral("电池");
            if (state.hasBattery && state.charging)
                title = QStringLiteral("%1，正在充电").arg(title);
            else if (state.hasBattery && state.acPower)
                title = QStringLiteral("%1，已连接电源").arg(title);
        }
        rightItem(id, title, size);
    }
    if (isVisible() && m_items.contains("wifi") && state.wifiConnecting && !state.wifiConnected) {
        if (!m_wifiScan.isActive())
            m_wifiScan.start(qRound(ShellAppearance::number("bar.wifiScanMs")));
    } else {
        m_wifiScan.stop();
        m_wifiScanFrame = 0;
    }
    m_trayPageCount = 1;
    if (!m_trayIcons.isEmpty()) {
        const qreal available = qMax(0., right - left);
        const qreal minimum = qMin(iconItemWidth, textSize() + pad);
        const qsizetype minimumSlots = qFloor(available / (minimum + gap));
        const bool needsPages = minimumSlots < m_trayIcons.size();
        const qsizetype perPage = needsPages ? minimumSlots - 1 : m_trayIcons.size();
        if (perPage > 0) {
            m_trayPageCount = (m_trayIcons.size() + perPage - 1) / perPage;
            m_trayPage = qBound(qsizetype(0), m_trayPage, m_trayPageCount - 1);
            const auto first = m_trayPage * perPage;
            const auto end = qMin(first + perPage, m_trayIcons.size());
            const qreal slot = qMin(iconItemWidth, available / (perPage + needsPages) - gap);
            const auto addTray = [&](const QString &id, const QString &title, auto action) {
                right -= slot;
                const QRectF item(right, insetY, slot, itemHeight);
                m_items.insert(id, item);
                addHit(item, id, title, action);
                right -= gap;
            };
            if (needsPages) {
                addTray(QStringLiteral("tray-pages"),
                        QStringLiteral("通知区域 %1/%2").arg(m_trayPage + 1).arg(m_trayPageCount),
                        [this] { advanceTrayPage(1); });
            }
            for (qsizetype i = end; i > first; --i) {
                const auto icon = m_trayIcons.at(i - 1);
                addTray(icon.key(), icon.title, [this, icon] {
                    const auto anchor = anchorFor(icon.key());
                    sendTrayEvent(icon, NotificationArea::Event::Keyboard, mapFromGlobal(anchor.center()));
                });
            }
        }
    }
    if (!m_trayPressed.isEmpty() && !m_items.contains(m_trayPressed))
        clearTrayPress();
    setHoveredHit(underMouse() ? hitAt(mapFromGlobal(QCursor::pos())) : -1);
    setProperty("menuBarActiveApplication", m_application);
    updateControlAnchor();
    update();
}
void MenuBarWindow::refreshApplicationMenu() {
    if (!isVisible() || m_applicationMenuScanning ||
        !ApplicationMenu::hasForeground(m_applicationMenuWindow, m_applicationMenuProcess))
        return;
    m_applicationMenuScanning = true;
    m_applicationMenuQueryWindow = m_applicationMenuWindow;
    m_applicationMenuQueryProcess = m_applicationMenuProcess;
    m_applicationMenuScan.setFuture(QtConcurrent::run(ApplicationMenu::read,
        m_applicationMenuQueryWindow, m_applicationMenuQueryProcess));
}

void MenuBarWindow::refreshTray() {
    if (!m_trayScan.isRunning())
        m_trayScan.setFuture(QtConcurrent::run(NotificationArea::icons));
}

void MenuBarWindow::advanceTrayPage(int delta) {
    m_trayPage = (m_trayPage + delta + m_trayPageCount) % m_trayPageCount;
    rebuild();
}

const NotificationAreaIcon *MenuBarWindow::trayIconAt(const QPointF &point) const {
    const int index = hitAt(point);
    if (index >= 0) {
        const auto &id = m_hits.at(index).id;
        if (id.startsWith("tray:")) {
            for (const auto &icon : m_trayIcons)
                if (icon.key() == id)
                    return &icon;
        }
    }
    return nullptr;
}

void MenuBarWindow::sendTrayEvent(const NotificationAreaIcon &icon, NotificationArea::Event event,
                                 const QPoint &point) {
#ifdef Q_OS_WIN
    POINT position{qRound(point.x() * devicePixelRatioF()), qRound(point.y() * devicePixelRatioF())};
    if (ClientToScreen(reinterpret_cast<HWND>(winId()), &position))
        NotificationArea::send(icon, event, QPoint(position.x, position.y));
#else
    Q_UNUSED(icon);
    Q_UNUSED(event);
    Q_UNUSED(point);
#endif
}

bool MenuBarWindow::event(QEvent *event) {
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide)
        clearTrayPress();
    if (event->type() == QEvent::Hide && m_menu && m_menu->isVisible())
        m_menu->hide();
    return ShellSurface::event(event);
}

void MenuBarWindow::clearTrayPress() {
    if (m_trayPressed.isEmpty())
        return;
    m_trayPressed.clear();
    m_trayPressedButton = Qt::NoButton;
    update();
}

void MenuBarWindow::mousePressEvent(QMouseEvent *event) {
    if (!m_trayPressed.isEmpty()) {
        event->accept();
        return;
    }
    if (const auto *icon = trayIconAt(event->position())) {
        if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) {
            m_trayPressed = icon->key();
            m_trayPressedButton = event->button();
            setHoveredHit(hitAt(event->position()));
            update();
            sendTrayEvent(*icon, event->button() == Qt::LeftButton ? NotificationArea::Event::Press
                                                                 : NotificationArea::Event::ContextPress,
                          event->position().toPoint());
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::RightButton && m_items.value("tray-pages").contains(event->position())) {
        m_trayPressed = QStringLiteral("tray-pages");
        m_trayPressedButton = event->button();
        setHoveredHit(hitAt(event->position()));
        update();
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const int hit = hitAt(event->position());
        m_menuPressHandled = false;
        if (hit >= 0 && m_hits[hit].enabled) {
            const QString id = m_hits[hit].id;
            if (menuOrder().contains(id) || m_applicationMenuHits.contains(id)) {
                m_menuPressHandled = true;
                cancelPressedHit();
                event->accept();
                showMenu(id, event->globalPosition().toPoint());
                return;
            }
        }
    }
    ShellSurface::mousePressEvent(event);
}

void MenuBarWindow::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_trayPressed.isEmpty()) {
        event->accept();
        if (event->button() != m_trayPressedButton)
            return;

        const QString pressed = m_trayPressed;
        clearTrayPress();
        const auto *icon = trayIconAt(event->position());
        if (pressed == "tray-pages" && event->button() == Qt::RightButton
            && m_items.value("tray-pages").contains(event->position())) {
            advanceTrayPage(-1);
        } else if (icon && icon->key() == pressed) {
            if (event->button() == Qt::LeftButton)
                sendTrayEvent(*icon, NotificationArea::Event::Release, event->position().toPoint());
            else if (event->button() == Qt::RightButton)
                sendTrayEvent(*icon, NotificationArea::Event::ContextRelease, event->position().toPoint());
        }
        return;
    }
    if (event->button() == Qt::LeftButton && std::exchange(m_menuPressHandled, false)) {
        event->accept();
        return;
    }
    ShellSurface::mouseReleaseEvent(event);
}

void MenuBarWindow::mouseDoubleClickEvent(QMouseEvent *event) {
    if (!m_trayPressed.isEmpty()) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        if (const auto *icon = trayIconAt(event->position())) {
            m_trayPressed = icon->key();
            m_trayPressedButton = event->button();
            setHoveredHit(hitAt(event->position()));
            update();
            sendTrayEvent(*icon, NotificationArea::Event::DoubleClick, event->position().toPoint());
            event->accept();
            return;
        }
    }
    const int hit = hitAt(event->position());
    if (event->button() == Qt::LeftButton && hit >= 0 && m_hits[hit].enabled
        && (menuOrder().contains(m_hits[hit].id) || m_applicationMenuHits.contains(m_hits[hit].id))) {
        m_menuPressHandled = true;
        event->accept();
        return;
    }
    ShellSurface::mouseDoubleClickEvent(event);
}

QRect MenuBarWindow::anchorFor(const QString &id) const {
    const QRectF rect = m_items.value(id, m_items.value("control"));
    return isVisible() && !rect.isEmpty()
        ? QRect(mapToGlobal(rect.topLeft().toPoint()), rect.size().toSize()) : QRect();
}
QScreen *MenuBarWindow::targetScreen() const { return m_targetScreen; }

void MenuBarWindow::updateControlAnchor() {
    const QRect anchor = anchorFor(m_controlItem.isEmpty() ? QStringLiteral("control") : m_controlItem);
    if (anchor == m_controlAnchor)
        return;
    m_controlAnchor = anchor;
    if (!m_applying)
        emit controlAnchorChanged();
}
bool MenuBarWindow::isItemAt(const QString &id, const QPoint &globalPoint) const {
    return isVisible() && m_items.value(id).contains(mapFromGlobal(globalPoint));
}

bool MenuBarWindow::opensControlAt(const QPoint &globalPoint) const {
    const int hit = isVisible() ? hitAt(mapFromGlobal(globalPoint)) : -1;
    static const QSet<QString> controlTriggers{"control", "media", "sound", "display", "mirror",
                                               "focus", "nearby", "battery", "bluetooth", "wifi"};
    return hit >= 0 && controlTriggers.contains(m_hits[hit].id);
}
void MenuBarWindow::setControlPanelOpen(bool open, const QString &item) {
    const QString activeItem = open ? (item.isEmpty() ? QStringLiteral("control") : item) : QString{};
    if (m_controlPanelOpen == open && m_controlItem == activeItem)
        return;
    m_controlPanelOpen = open;
    m_controlItem = activeItem;
    if (open && isVisible() && m_hidden)
        animateHidden(false);
    update();
}
void MenuBarWindow::updateBackground() {
    const bool background = ShellPreferences::instance()->value("shell/bar/background").toBool();
    setGlassObjectVisible(0, background);
    setDesktopCaptureEnabled(background && (!m_hidden || m_reveal.state() == QAbstractAnimation::Running));
}
void MenuBarWindow::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const bool focus = ShellPreferences::instance()->value("shell/focus").toBool();
    const bool playing = SystemMediaSession::instance()->snapshot().playing;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        const auto &id = it.key();
        const QRectF r = it.value();
        const int index = hitAt(r.center());
        const bool controlHighlighted = m_controlPanelOpen
            && id == (m_items.contains(m_controlItem) ? m_controlItem : QStringLiteral("control"));
        const bool hovered = index >= 0 && index == m_hover && m_hits[index].enabled;
        const bool pointerHighlighted = m_trayPressed.isEmpty()
            ? hovered || (index >= 0 && index == m_keyboard)
            : hovered && id == m_trayPressed;
        const bool menuHighlighted = m_openMenu.isEmpty() ? pointerHighlighted : id == m_openMenu;
        if (menuHighlighted || controlHighlighted) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(225, 247, 255, 32));
            p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        }
        const qreal pad = ShellAppearance::number("bar.itemPadding");
        if (id.startsWith("tray:")) {
            const auto *icon = trayIconAt(r.center());
            if (icon) {
                const QColor color = ink();
                const QString key = QStringLiteral("tray-ink:%1:%2")
                    .arg(icon->image.cacheKey()).arg(icon->templateLike ? color.name(QColor::HexArgb) : QString());
                QPixmap glyph;
                if (!QPixmapCache::find(key, &glyph)) {
                    glyph = QPixmap::fromImage(icon->image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
                    if (icon->templateLike) {
                        QPainter mask(&glyph);
                        mask.setCompositionMode(QPainter::CompositionMode_SourceIn);
                        mask.fillRect(glyph.rect(), color);
                    }
                    QPixmapCache::insert(key, glyph);
                }
                const qreal available = qMax(1., qMin(r.width(), r.height()) - pad / 2);
                const qreal extent = qMin(available, qreal(textSize()) + pad / 2);
                const QSizeF size = QSizeF(glyph.size()).scaled(QSizeF(extent, extent), Qt::KeepAspectRatio);
                p.drawPixmap(QRectF(r.center() - QPointF(size.width(), size.height()) / 2, size), glyph, glyph.rect());
            }
        } else if (id == "tray-pages") {
            label(p, r, QStringLiteral("…"), textSize(), true, {}, Qt::AlignCenter);
        } else if (id == "clock" || id == "app") {
            QFont displayFont = font();
            displayFont.setPixelSize(textSize());
            displayFont.setWeight(id == "clock" ? QFont::Medium : QFont::DemiBold);
            const QString title = id == "clock" ? m_time : m_application;
            const QRectF textRect = r.adjusted(pad / 2, 0, -pad / 2, 0);
            const QString visible = QFontMetrics(displayFont).elidedText(
                title, Qt::ElideRight, qMax(0, qFloor(textRect.width())));
            p.setFont(displayFont);
            p.setPen(ink());
            p.drawText(textRect, Qt::AlignCenter, visible);
        } else if (const auto menuItem = m_applicationMenuHits.constFind(id);
                   menuItem != m_applicationMenuHits.cend()) {
            label(p, r, menuItem->title, textSize(), false, menuItem->enabled ? ink() : mutedInk(), Qt::AlignCenter);
        } else if (applicationMenus().contains(id)) {
            label(p, r, applicationMenus().value(id), textSize(), false, {}, Qt::AlignCenter);
        } else {
            const auto &state = m_system->snapshot();
            const QString percentage = id == "battery" &&
                    ShellPreferences::instance()->value("shell/battery/percent", true).toBool()
                ? state.batteryPercentage() : QString{};
            const bool showPercent = !percentage.isEmpty();
            const qreal iconSize = qMin(r.width(), id == "battery"
                ? ShellAppearance::number("bar.batterySymbolWidth") : qreal(textSize()) + pad);
            QFont percentageFont = font();
            percentageFont.setPixelSize(textSize());
            percentageFont.setWeight(QFont::Normal);
            const qreal percentageWidth = showPercent
                ? qCeil(QFontMetricsF(percentageFont).horizontalAdvance(percentage)) : 0;
            const qreal gap = showPercent ? pad / 2 : 0;
            const qreal groupWidth = iconSize + gap + percentageWidth;
            const qreal groupLeft = r.center().x() - groupWidth / 2;
            const QRectF iconSlot(groupLeft + percentageWidth + gap, r.top(), iconSize, r.height());
            const qreal boxHeight = id == "search" || id == "control"
                ? qreal(textSize()) + pad / 2 : ShellAppearance::number("bar.statusSymbolHeight");
            const qreal boxWidth = id == "wifi" ? ShellAppearance::number("bar.wifiSymbolWidth") : iconSize;
            const QSizeF boxSize(boxWidth, qMin(r.height(), boxHeight));
            const QRectF box(iconSlot.center() - QPointF(boxSize.width(), boxSize.height()) / 2, boxSize);
            if (id == "search" || id == "control") {
                drawReferenceIcon(p, box, id, ink());
            } else {
                QColor color = ink();
                if ((id == "bluetooth" && !state.bluetoothOn) || (id == "display" && !state.brightnessAvailable))
                    color = mutedInk();
                if (id == "bluetooth" && state.bluetoothConnecting)
                    color = ShellPreferences::instance()->accent();
                if (id == "battery" && state.energySaverActive && !state.charging && !state.acPower)
                    color = ShellAppearance::color("bar.batterySaver", darkModeEnabled());
                paintStatusSymbol(p, box, statusSymbol(id, state, focus, playing, m_wifiScanFrame), color);
            }
            if (showPercent)
                label(p, QRectF(groupLeft, r.top(), percentageWidth, r.height()),
                      percentage, textSize(), false, {}, Qt::AlignCenter);
        }
    }
}
void MenuBarWindow::loadFinderMenuDetails(const QString &name, const QString &path, const QPointer<QQuickWindow> &owner,
                                          const std::function<void(const QString &)> &dispatch) {
    if (path.isEmpty())
        return;
    if (name == "edit") {
        QHash<QString, QPointer<QAction>> actions;
        for (auto *action : m_menu->actions()) {
            const auto command = action->data().toString();
            if (command == "undo" || command == "redo")
                actions.insert(command, action);
        }
        auto *watcher = new QFutureWatcher<QVariantMap>(m_menu);
        connect(m_menu, &QMenu::aboutToHide, watcher, &QFutureWatcherBase::cancel);
        connect(watcher, &QFutureWatcherBase::finished, m_menu, [watcher, owner, actions] {
            watcher->deleteLater();
            if (!owner || watcher->isCanceled())
                return;
            const auto commands = watcher->result();
            for (auto it = actions.cbegin(); it != actions.cend(); ++it) {
                const auto title = commands.value(it.key()).toString();
                if (auto *action = it.value().data(); action && !title.isEmpty()) {
                    action->setText(title + QLatin1Char('\t') + action->text().section(QLatin1Char('\t'), 1));
                    action->setEnabled(true);
                }
            }
        });
        watcher->setFuture(QtConcurrent::run(NativeShell::readBackgroundMenu, path));
    } else if (name == "file") {
        for (auto *action : m_menu->actions()) {
            auto *submenu = action->menu();
            if (!action->isEnabled() || !submenu || submenu->actions().isEmpty())
                continue;
            const QPointer<QAction> other = submenu->actions().front();
            if (other->data().toString() != "openWith:")
                continue;
            const QPointer<QMenu> child(submenu);
            auto *watcher = new QFutureWatcher<QVariantList>(m_menu);
            connect(m_menu, &QMenu::aboutToHide, watcher, &QFutureWatcherBase::cancel);
            connect(watcher, &QFutureWatcherBase::finished, m_menu, [this, watcher, child, other, owner, dispatch] {
                watcher->deleteLater();
                if (!owner || !child || !other || watcher->isCanceled() || !m_menu->actions().contains(child->menuAction()))
                    return;
                const auto handlers = watcher->result();
                for (const auto &item : handlers) {
                    const auto handler = item.toMap();
                    auto *option = new QAction(handler.value("name").toString(), child);
                    child->insertAction(other, option);
                    const auto command = QStringLiteral("openWith:") + handler.value("id").toString();
                    connect(option, &QAction::triggered, child, [dispatch, command] { dispatch(command); });
                }
                if (!handlers.isEmpty())
                    child->insertSeparator(other);
            });
            watcher->setFuture(QtConcurrent::run(NativeShell::readOpenWithMenu, path));
            break;
        }
    }
}

QVariantMap MenuBarWindow::finderMenuContext(QQuickWindow *owner, const QString &name) const {
    QVariant description;
    if (!owner || !QMetaObject::invokeMethod(owner, "finderTrackedMenu",
                                             Q_RETURN_ARG(QVariant, description), Q_ARG(QVariant, name)))
        return {};
    auto context = description.metaType() == QMetaType::fromType<QJSValue>()
        ? description.value<QJSValue>().toVariant().toMap() : description.toMap();
    if (!context.isEmpty())
        context.insert("canRestoreTile", m_windows->canRestoreTile(owner->winId()));
    return context;
}

void MenuBarWindow::showMenu(const QString &name, const QPoint &point) {
    presentMenu(name, point, {});
}

void MenuBarWindow::presentMenu(const QString &name, const QPoint &point,
                                const QVariantMap &updatedFinderContext) {
    const auto active = m_windows->activeWindow();
    if (auto item = m_applicationMenuHits.constFind(name); item != m_applicationMenuHits.cend()) {
        if (item->enabled && active.id == m_applicationMenuWindow &&
            active.process == m_applicationMenuProcess && ApplicationMenu::hasForeground(active.id, active.process))
            (void)QtConcurrent::run(ApplicationMenu::trigger, active.id, active.process, *item);
        return;
    }
    if (name != "system" && (active.process != QCoreApplication::applicationPid() ||
        active.executable != "builtin:finder" || !menuOrder().contains(name)))
        return;
    if (m_menu && m_menu->isVisible() && m_openMenu == name && updatedFinderContext.isEmpty())
        return;
    ++m_menuTrackingRevision;
    if (!m_menu) {
        m_menu = new LiquidGlassMenu(font(), this, LiquidGlassMenu::Presentation::MenuBar);
        connect(m_menu, &QMenu::aboutToHide, this, [this] {
            ++m_menuTrackingRevision;
            m_finderMenuRefresh.stop();
            m_finderMenuWindow.clear();
            m_finderMenuContext.clear();
            m_openMenu.clear();
            setHoveredHit(isVisible() ? hitAt(mapFromGlobal(QCursor::pos())) : -1);
            update();
        });
    }
    const QSize minimum = m_menu->minimumSize();
    const QSize maximum = m_menu->maximumSize();
    bool replacing = false;
    const auto resetMenu = [&] {
        replacing = m_menu->isVisible();
        if (replacing) {
            // QMenu can resize after each QAction is removed or inserted.
            m_menu->setUpdatesEnabled(false);
            m_menu->setFixedSize(m_menu->size());
        }
        m_menu->setActiveAction(nullptr);
        m_openMenu = name;
        setHoveredHit(-1);
        m_menuOwner = active.id;
        m_menuOwnerProcess = active.process;
        update();
        m_menu->setFont(font());
        m_menu->setProperty("finderFileMenu", name == QStringLiteral("file"));
        m_menu->clear();
    };
    const auto presentMenu = [&] {
        if (replacing) {
            m_menu->setMinimumSize(minimum);
            m_menu->setMaximumSize(maximum);
            m_menu->setUpdatesEnabled(true);
        }
        const QRect anchor = anchorFor(name);
        m_menu->popup(anchor.isValid() ? QPoint(anchor.left() - 5, frameGeometry().bottom() + 2) : point);
    };
    auto add = [&](const QString &title, const QString &command) {
        auto *a = m_menu->addAction(title);
        connect(a, &QAction::triggered, m_menu, [this, command] { m_action(command); });
        return a;
    };
    if (name != "system") {
        QPointer<QQuickWindow> owner;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->winId() == WId(active.id)) { owner = qobject_cast<QQuickWindow*>(candidate); break; }
        const auto context = updatedFinderContext.isEmpty()
            ? finderMenuContext(owner, name) : updatedFinderContext;
        if (!context.isEmpty()) {
            const auto entries = context.value("entries").toList();
            if (owner && owner->isVisible() && !entries.isEmpty()) {
                const auto *previous = updatedFinderContext.isEmpty() ? nullptr : m_menu->activeAction();
                const QString activeCommand = previous ? previous->data().toString() : QString{};
                resetMenu();
                m_finderMenuWindow = owner;
                m_finderMenuContext = context;
                m_menu->setHostWindow(owner);
                const auto dispatch = [this, owner, id = active.id](const QString &command) {
                    if (!owner || !owner->isVisible() || command.isEmpty())
                        return;
                    const bool external = command.startsWith("shell:");
                    m_windows->activate(id);
                    QTimer::singleShot(0, this, [this, owner, command, external, id] {
                        if (!owner || !owner->isVisible())
                            return;
                        const QString operation = command.mid(6);
                        if (external && operation.startsWith("window:"))
                            m_windows->tile(id, operation.mid(7));
                        else if (external)
                            m_action(operation);
                        else
                            QMetaObject::invokeMethod(owner, "performFinderCommand", Q_ARG(QVariant, command));
                    });
                };
                populateFinderMenu(m_menu, entries, owner, dispatch, context.value("canRestoreTile").toBool());
                presentMenu();
                if (!activeCommand.isEmpty()) {
                    for (auto *action : m_menu->actions()) {
                        if (action->isEnabled() && action->data().toString() == activeCommand) {
                            m_menu->setActiveAction(action);
                            break;
                        }
                    }
                }
                loadFinderMenuDetails(name, context.value("nativeDetailsPath").toString(), owner, dispatch);
                if (!m_finderMenuRefresh.isActive())
                    m_finderMenuRefresh.start();
            }
        }
        return;
    }
    m_finderMenuRefresh.stop();
    m_finderMenuWindow.clear();
    m_finderMenuContext.clear();
    resetMenu();
    m_menu->setHostWindow(nullptr);
    add(QStringLiteral("关于本机"), "aboutComputer");
    add(QStringLiteral("系统信息"), "systemInformation");
    m_menu->addSeparator();
    add(QStringLiteral("系统设置…"), "settings");
    add(QStringLiteral("Microsoft Store…"), "store");
    auto *recent = new LiquidGlassMenu(font(), m_menu, LiquidGlassMenu::Presentation::MenuBar);
    recent->setTitle(QStringLiteral("最近使用的项目"));
    m_menu->addMenu(recent);
    m_menu->addSeparator();
    const int recentLimit = ShellPreferences::instance()->value("shell/recentCount", 2).toInt() * 5;
    int count = 0;
    for (const QString &id :
         ShellPreferences::instance()->value("shell/recent").toStringList()) {
        if (count++ >= recentLimit)
            break;
        const auto app = m_apps->application(id);
        if (app.id.isEmpty())
            continue;
        auto *a = recent->addAction(app.name);
        connect(a, &QAction::triggered, recent, [this, id] { m_apps->launch(id); });
    }
    if (recent->isEmpty()) {
        auto *a = recent->addAction(QStringLiteral("无最近项目"));
        a->setEnabled(false);
    }
    add(QStringLiteral("强制退出…\t⌥⌘⎋"), "taskmanager");
    m_menu->addSeparator();
    add(QStringLiteral("睡眠"), "power:sleep");
    add(QStringLiteral("重启…"), "power:restart");
    add(QStringLiteral("关机…"), "power:shutdown");
    m_menu->addSeparator();
    add(QStringLiteral("锁屏\t⌃⌘Q"), "power:lock");
    const auto account = qEnvironmentVariable("USERNAME");
    add(account.isEmpty() ? QStringLiteral("退出登录…\t⇧⌘Q")
                          : QStringLiteral("退出登录“%1”…\t⇧⌘Q").arg(account), "power:signout");
    presentMenu();
}
bool MenuBarWindow::eventFilter(QObject *target, QEvent *event) {
    if (m_popupTitlePress && qobject_cast<QWidget *>(target)) {
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            m_popupTitlePress.reset();
            event->accept();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton && mouse->timestamp() == *m_popupTitlePress) {
                event->accept();
                return true;
            }
            m_popupTitlePress.reset();
        }
    }
    if (isVisible() && m_menu && m_menu->isVisible()) {
        if (event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            m_menuPointer = mouse->globalPosition().toPoint();
            const int index = hitAt(mapFromGlobal(m_menuPointer));
            if (index >= 0 && m_hits[index].enabled && menuOrder().contains(m_hits[index].id)) {
                if (!m_menuMotionQueued) {
                    m_menuMotionQueued = true;
                    const auto revision = m_menuTrackingRevision;
                    QTimer::singleShot(0, this, [this, revision] {
                        m_menuMotionQueued = false;
                        if (revision != m_menuTrackingRevision || !isVisible() || !m_menu->isVisible())
                            return;
                        const int hit = hitAt(mapFromGlobal(m_menuPointer));
                        if (hit < 0 || !m_hits[hit].enabled)
                            return;
                        const QString id = m_hits[hit].id;
                        if (id != m_openMenu && menuOrder().contains(id))
                            showMenu(id, m_menuPointer);
                    });
                }
                return true;
            }
        } else if (event->type() == QEvent::KeyPress) {
            ++m_menuTrackingRevision;
            // When a submenu owns keyboard tracking, Left should close that
            // submenu and Right should keep navigating inside it.
            if (QApplication::activePopupWidget() == m_menu) {
                const auto *key = static_cast<QKeyEvent *>(event);
                const bool left = key->key() == Qt::Key_Left;
                const bool hasSubmenu = m_menu->activeAction() && m_menu->activeAction()->menu();
                if (left || (key->key() == Qt::Key_Right && !hasSubmenu)) {
                    QStringList available;
                    for (const auto &id : menuOrder())
                        if (m_items.contains(id))
                            available.append(id);
                    const auto index = available.indexOf(m_openMenu);
                    if (index >= 0 && available.size() > 1) {
                        const auto next = (index + (left ? available.size() - 1 : 1)) % available.size();
                        const auto &requested = available.at(next);
                        showMenu(requested, anchorFor(requested).bottomLeft());
                        const auto actions = m_menu->actions();
                        const auto first = std::find_if(actions.cbegin(), actions.cend(), [](const auto *action) {
                            return action->isVisible() && action->isEnabled() && !action->isSeparator();
                        });
                        if (first != actions.cend())
                            m_menu->setActiveAction(*first);
                        return true;
                    }
                }
            }
        } else if (qobject_cast<QWidget *>(target) &&
                   (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)) {
            ++m_menuTrackingRevision;
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const QPoint global = mouse->globalPosition().toPoint();
            const int hit = hitAt(mapFromGlobal(global));
            if (mouse->button() == Qt::LeftButton && hit >= 0 && m_hits[hit].enabled) {
                const QString id = m_hits[hit].id;
                if (menuOrder().contains(id) || m_applicationMenuHits.contains(id)) {
                    const auto press = mouse->timestamp();
                    m_popupTitlePress = press;
                    // A closed popup can lose the native mouse release along with its grab.
                    QTimer::singleShot(0, this, [this, press] {
                        if (m_popupTitlePress == press)
                            m_popupTitlePress.reset();
                    });
                    const bool nativeMenu = m_applicationMenuHits.contains(id);
                    if (id == m_openMenu || nativeMenu) {
                        m_menu->dismissFromAnchor();
                        if (nativeMenu)
                            showMenu(id, global);
                    } else {
                        showMenu(id, global);
                    }
                    event->accept();
                    return true;
                }
            }
        }
    }
    return ShellSurface::eventFilter(target, event);
}
void MenuBarWindow::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    setSurfaceRect(rect(), 0);
    rebuild();
}
void MenuBarWindow::moveEvent(QMoveEvent *event) {
    ShellSurface::moveEvent(event);
    updateControlAnchor();
}
void MenuBarWindow::changeEvent(QEvent *event) {
    ShellSurface::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::LocaleChange)
        applyPreferences();
}
bool MenuBarWindow::hidePolicy(int policy, const QRect &window, const QRect &display,
                               const QString &windowDisplay, const QString &targetDisplay) {
    if (policy == 1)
        return true;
    const bool fullscreenOnBarDisplay = !window.isEmpty() && !display.isEmpty() &&
        !targetDisplay.isEmpty() && windowDisplay.compare(targetDisplay, Qt::CaseInsensitive) == 0 &&
        window.adjusted(-1, -1, 1, 1).contains(display);
    if (policy == 3)
        return !fullscreenOnBarDisplay;
    return policy == 2 && fullscreenOnBarDisplay;
}
void MenuBarWindow::checkHidden(EdgeDwell elapsed) {
    if (!isVisible() || m_controlPanelOpen || (m_menu && m_menu->isVisible())) {
        m_edgeDwell.stop();
        return;
    }
    auto *prefs = ShellPreferences::instance();
    QRect display;
    QString windowDisplay;
    const auto active = m_windows->activeWindow();
#ifdef Q_OS_WIN
    if (active.id && !active.minimized) {
        MONITORINFOEXW monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(active.id),
                                              MONITOR_DEFAULTTONEAREST), &monitor)) {
            windowDisplay = QString::fromWCharArray(monitor.szDevice);
            display = QRect(monitor.rcMonitor.left, monitor.rcMonitor.top,
                            monitor.rcMonitor.right - monitor.rcMonitor.left,
                            monitor.rcMonitor.bottom - monitor.rcMonitor.top);
        }
    }
#endif
    // While sliding, the menu bar HWND can be mostly on another monitor above its target.
    const QString targetDisplay = m_targetScreen ? m_targetScreen->name() : QString{};
    const bool hide = hidePolicy(prefs->value("shell/bar/autoHide").toInt(), active.bounds,
                                 display, windowDisplay, targetDisplay);
    const QPoint cursor = QCursor::pos();
    const bool top = cursor.x() >= m_rest.left() && cursor.x() <= m_rest.right() &&
                     cursor.y() <= m_rest.top() + ShellAppearance::number("bar.revealEdge");
    const bool inside = geometry().contains(cursor);
    const int revealInset = qRound(ShellAppearance::number("bar.revealInset"));
    const bool edge = top && m_rest.adjusted(0, -revealInset, 0, 0).contains(cursor);
    updateRevealTarget(hide, edge || inside, hideDwellMs(m_rest, cursor.y()), elapsed);
}

int MenuBarWindow::hideDwellMs(const QRectF &barFrame, qreal pointerY) {
    // MenuBarAgent uses the display origin and the menu bar height plus 14 points.
    constexpr qreal distanceLimit = 100;
    const qreal distance = qMax(barFrame.top() - pointerY,
                              pointerY - (barFrame.bottom() + 14));
    if (distance > distanceLimit)
        return 0;
    const qreal proximity = 1 - qMax(0., distance) / distanceLimit;
    const qreal squared = proximity * proximity;
    return qRound(50 + 250 * squared * squared);
}

void MenuBarWindow::updateRevealTarget(bool hide, bool pointerInRevealArea, int hideDelay,
                                       EdgeDwell elapsed) {
    const bool next = hide && !pointerInRevealArea;
    if (next == m_hidden) {
        m_edgeDwell.stop();
        return;
    }
    const auto direction = next ? EdgeDwell::Hide : EdgeDwell::Reveal;
    const int dwellMs = next ? hideDelay : qRound(ShellAppearance::number("bar.revealDwellMs"));
    if (hide && elapsed != direction && dwellMs > 0) {
        if (!m_edgeDwell.isActive() || m_pendingDwell != direction ||
            dwellMs < m_edgeDwell.remainingTime()) {
            m_pendingDwell = direction;
            m_edgeDwell.start(dwellMs);
        }
        return;
    }
    animateHidden(next);
}

void MenuBarWindow::animateHidden(bool hidden) {
    m_edgeDwell.stop();
    m_hidden = hidden;
    m_reveal.stop();
    const qreal start = m_hiddenProgress;
    const int duration = ShellMotion::duration("motion.barRevealMs", qAbs((hidden ? 1. : 0.) - start));
    if (!duration) {
        m_hiddenProgress = hidden ? 1. : 0.;
        move(revealPosition());
        updateBackground();
        return;
    }
    {
        const QSignalBlocker blocker(&m_reveal);
        m_reveal.setDuration(duration);
        m_reveal.setStartValue(start);
        m_reveal.setEndValue(hidden ? 1. : 0.);
        m_reveal.setCurrentTime(0);
    }
    m_reveal.start();
    updateBackground();
}
bool MenuBarWindow::nativeEvent(const QByteArray &kind, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    auto *msg = static_cast<MSG *>(message);
    if (msg->message == WM_APP + 321 && msg->wParam == ABN_POSCHANGED) {
        if (!m_applying)
            QTimer::singleShot(0, this, [this] {
                if (!m_applying) {
                    m_applying = true;
                    reserveWorkArea(true);
                    m_applying = false;
                }
            });
        *result = 0;
        return true;
    }
#endif
    return ShellSurface::nativeEvent(kind, message, result);
}



void MenuBarWindow::dragEnterEvent(QDragEnterEvent *event) {
    const QString id = QString::fromUtf8(event->mimeData()->data("application/x-macdows-control"));
    if (QStringList{"wifi", "bluetooth", "media", "sound", "display", "focus", "mirror", "battery"}.contains(id))
        event->acceptProposedAction();
}
void MenuBarWindow::dropEvent(QDropEvent *event) {
    const QString id = QString::fromUtf8(event->mimeData()->data("application/x-macdows-control"));
    if (!QStringList{"wifi", "bluetooth", "media", "sound", "display", "focus", "mirror", "battery"}.contains(id)) return;
    if (ShellPreferences::instance()->setValue("shell/bar/" + id, 1)) event->acceptProposedAction();
}
