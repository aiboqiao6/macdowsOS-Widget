#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include "menubarwindow.h"
#include "shellmotion.h"
#include <QCursor>
#include <QSignalBlocker>
#include "applicationcatalog.h"
#include "finder/FileLocations.h"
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
                if (key == "shell/motion" && !ShellMotion::enabled())
                    animateHidden(m_hidden);
                if (key == "shell/theme")
                    m_trayPoll.setInterval(qRound(ShellAppearance::number("bar.trayPollMs")));
                if (key.startsWith("shell/bar/") || key.startsWith("shell/clock/") ||
                    key == "shell/display")
                    applyPreferences();
                else if (key == "shell/focus" || key == "shell/battery/percent")
                    rebuild();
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
    GetMonitorInfoW(MonitorFromWindow(data.hWnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const QRect monitorRect(monitor.rcMonitor.left, monitor.rcMonitor.top,
                            monitor.rcMonitor.right - monitor.rcMonitor.left,
                            monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    const int barHeight = qRound(m_rest.height() * dpr);
    if (!force && monitorRect == m_reservedMonitor && barHeight == m_reservedHeight)
        return;
    data.uEdge = ABE_TOP;
    data.rc = monitor.rcMonitor;
    SHAppBarMessage(ABM_QUERYPOS, &data);
    data.rc.bottom = data.rc.top + barHeight;
    SHAppBarMessage(ABM_SETPOS, &data);
    m_reservedMonitor = monitorRect;
    m_reservedHeight = barHeight;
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
        m_trayPoll.stop();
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
    if (active.executable == "builtin:finder") m_application = QStringLiteral("访达");
    QStringList parts, widestParts;
    QFont clockFont = font();
    clockFont.setPixelSize(textSize());
    clockFont.setWeight(QFont::DemiBold);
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
    auto add = [&](const QString &id, const QString &label, qreal itemWidth) {
        if (itemWidth <= 0 || left + itemWidth > right)
            return;
        const QRectF item(left, insetY, itemWidth, itemHeight);
        m_items[id] = item;
        left += itemWidth + gap;
        addHit(item, id, label,
               [this, id, item] { showMenu(id, mapToGlobal(item.bottomLeft().toPoint())); });
    };
    add("system", QStringLiteral("系统菜单"), iconItemWidth);
    const qreal appLimit = qMin(right - left, width() * ShellAppearance::number("bar.appWidthFraction"));
    add("app", m_application, qMin(appLimit, clockMetrics.horizontalAdvance(m_application) + 2 * pad));
    for (const QString &id : menuOrder().mid(2)) {
        const auto title = applicationMenus().value(id);
        add(id, title, regularMetrics.horizontalAdvance(title) + 2 * pad);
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
            usingNow = state.wifiAvailable && state.wifiOn;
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
        else if (id == "mirror" || id == "nearby" || id == "backup")
            usingNow = false;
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
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        const auto &id = it.key();
        const QRectF r = it.value();
        const int index = hitAt(r.center());
        const bool controlHighlighted = m_controlPanelOpen
            && id == (m_items.contains(m_controlItem) ? m_controlItem : QStringLiteral("control"));
        const bool hovered = index >= 0 && index == m_hover;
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
            displayFont.setWeight(QFont::DemiBold);
            const QString title = id == "clock" ? m_time : m_application;
            const QRectF textRect = r.adjusted(pad / 2, 0, -pad / 2, 0);
            const QString visible = QFontMetrics(displayFont).elidedText(
                title, Qt::ElideRight, qMax(0, qFloor(textRect.width())));
            const int alignment = id == "clock" ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignCenter;
            label(p, textRect, visible, textSize(), true, {}, alignment);
        } else if (applicationMenus().contains(id)) {
            label(p, r, applicationMenus().value(id), textSize(), false, {}, Qt::AlignCenter);
        } else {
            const auto &state = m_system->snapshot();
            const QString percentage = id == "battery" &&
                    ShellPreferences::instance()->value("shell/battery/percent", true).toBool()
                ? state.batteryPercentage() : QString{};
            const bool showPercent = !percentage.isEmpty();
            const qreal iconSize = qMin(r.height(), qreal(textSize()) + pad);
            const QRectF iconSlot = showPercent
                ? QRectF(r.left(), r.top(), iconSize, r.height()) : r;
            const qreal boxHeight = qMin(iconSize, qreal(textSize()) + pad / 2);
            const QSizeF boxSize(iconSize, boxHeight);
            const QRectF box(iconSlot.center() - QPointF(boxSize.width(), boxSize.height()) / 2, boxSize);
            const QString icon = id == "battery" && state.charging
                ? QStringLiteral("battery-charging") : id;
            if (!drawReferenceIcon(p, box, icon, ink())) {
                if (id == "system")
                    p.drawImage(box, QImage(":/desktop/finder.png"));
                else if (id == "battery")
                    batteryGlyph(p, box, state.hasBattery ? state.battery : -1);
                else
                    glyph(p, box, id);
            }
            if (showPercent)
                label(p, r.adjusted(iconSize + pad / 2, 0, 0, 0), percentage, textSize());
        }
    }
}
void MenuBarWindow::showMenu(const QString &name, const QPoint &point) {
    ++m_menuTrackingRevision;
    if (!m_menu) {
        m_menu = new LiquidGlassMenu(font(), this, LiquidGlassMenu::Presentation::MenuBar);
        connect(m_menu, &QMenu::aboutToHide, this, [this] {
            ++m_menuTrackingRevision;
            m_openMenu.clear();
            setHoveredHit(isVisible() ? hitAt(mapFromGlobal(QCursor::pos())) : -1);
            update();
        });
    }
    const QSize minimum = m_menu->minimumSize();
    const QSize maximum = m_menu->maximumSize();
    const auto active = m_windows->activeWindow();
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
        m_menu->clear();
    };
    const auto presentMenu = [&] {
        if (replacing) {
            m_menu->setMinimumSize(minimum);
            m_menu->setMaximumSize(maximum);
            // The popup repaints its GL surface synchronously at the new geometry.
            m_menu->setUpdatesEnabled(true);
        }
        const QRect anchor = anchorFor(name);
        m_menu->popup(anchor.isValid() ? QPoint(anchor.left(), anchor.bottom() + 1) : point);
    };
    auto add = [&](const QString &title, const QString &command) {
        auto *a = m_menu->addAction(title);
        connect(a, &QAction::triggered, m_menu, [this, command] { m_action(command); });
        return a;
    };
    if (active.executable == QStringLiteral("builtin:finder") && name != QStringLiteral("system")) {
        QPointer<QQuickWindow> owner;
        for (auto *candidate : QGuiApplication::allWindows())
            if (candidate->isVisible() && candidate->winId() == WId(active.id)) { owner = qobject_cast<QQuickWindow*>(candidate); break; }
        QVariant description;
        if (owner && QMetaObject::invokeMethod(owner, "finderMenuEntries", Q_RETURN_ARG(QVariant, description), Q_ARG(QVariant, name))) {
            const auto entries = description.metaType() == QMetaType::fromType<QJSValue>()
                ? description.value<QJSValue>().toVariant().toList() : description.toList();
            if (owner && owner->isVisible() && !entries.isEmpty()) {
                // Do not remove the current menu while Finder queries Explorer and the clipboard.
                resetMenu();
                m_menu->setHostWindow(owner);
                populateFinderMenu(m_menu, entries, owner, [this, owner, id = active.id](const QString &command) {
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
                }, m_windows->canRestoreTile(active.id));
                presentMenu();
                return;
            }
        }
    }
    resetMenu();
    m_menu->setHostWindow(nullptr);
    if (name == "system") {
        add(QStringLiteral("关于本机"), "aboutComputer");
        add(QStringLiteral("系统信息"), "systemInformation");
        m_menu->addSeparator();
        add(QStringLiteral("系统设置…"), "settings");
        add(QStringLiteral("Microsoft Store…"), "store");
        auto *recent = new LiquidGlassMenu(font(), m_menu, LiquidGlassMenu::Presentation::MenuBar);
        recent->setTitle(QStringLiteral("最近使用的项目"));
        m_menu->addMenu(recent);
        m_menu->addSeparator();
        const int maximum = ShellPreferences::instance()->value("shell/recentCount", 2).toInt() * 5;
        int count = 0;
        for (const QString &id :
             ShellPreferences::instance()->value("shell/recent").toStringList()) {
            if (count++ >= maximum)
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
    } else if (name == "app") {
        auto *title = add(m_application, "");
        title->setEnabled(false);
        m_menu->addSeparator();
        const auto active = m_windows->activeWindow();
        add(QStringLiteral("显示所有窗口"), "overview:" + active.executable);
        add(QStringLiteral("隐藏 ") + m_application, "hideApp");
        add(QStringLiteral("隐藏其他"), "hideOthers");
        add(QStringLiteral("显示全部"), "showAll");
        add(QStringLiteral("在资源管理器中显示"), "revealActive");
        m_menu->addSeparator();
        add(QStringLiteral("关闭窗口"), "closeActive");
    } else if (name == "file") {
        add(QStringLiteral("新建访达窗口"), "finder:new");
        add(QStringLiteral("打开应用程序…"), "launchpad");
        m_menu->addSeparator();
        add(QStringLiteral("显示活动应用的位置"), "revealActive");
        add(QStringLiteral("关闭活动窗口"), "closeActive");
    } else if (name == "go") {
        for (const auto &location : QList<QPair<QString, QString>>{{"个人", "home"},
                                                                   {"桌面", "desktop"},
                                                                   {"文稿", "documents"},
                                                                   {"下载", "downloads"},
                                                                   {"图片", "pictures"},
                                                                   {"音乐", "music"},
                                                                   {"影片", "videos"},
                                                                   {"应用程序", "applications"}})
            add(location.first, "location:" + location.second);
        m_menu->addSeparator();
        add(QStringLiteral("电脑"), "location:computer");
        add(QStringLiteral("网络"), "location:network");
        add(QStringLiteral("废纸篓"), "location:trash");
    } else if (name == "edit") {
        for (const auto &pair : QList<QPair<QString, QString>>{{"撤销", "undo"},
                                                               {"重做", "redo"},
                                                               {"剪切", "cut"},
                                                               {"复制", "copy"},
                                                               {"粘贴", "paste"},
                                                               {"全选", "all"}})
            add(pair.first, "edit:" + pair.second);
    } else if (name == "view") {
        add(QStringLiteral("显示桌面"), "showDesktop");
        add(QStringLiteral("调度中心"), "overview");
        add(QStringLiteral("聚焦搜索"), "search");
        add(QStringLiteral("添加小组件…"), "library");
        m_menu->addSeparator();
        auto *stage = add(QStringLiteral("台前调度"), "toggleStage");
        stage->setCheckable(true);
        stage->setChecked(m_windows->stageEnabled());
    } else if (name == "window") {
        for (const auto &pair : QList<QPair<QString, QString>>{{"最小化", "minimize"},
                                                               {"缩放", "maximize"},
                                                               {"还原", "restore"},
                                                               {"平铺左半屏", "left"},
                                                               {"平铺右半屏", "right"}})
            add(pair.first, "window:" + pair.second);
        m_menu->addSeparator();
        for (const auto &w : m_windows->windows()) {
            auto *a = m_menu->addAction(w.title);
            a->setCheckable(true);
            a->setChecked(w.active);
            connect(a, &QAction::triggered, m_menu, [this, id = w.id] { m_windows->activate(id); });
        }
    } else if (name == "help") {
        add(QStringLiteral("macdowsOS Desktop 帮助"), "help");
        add(QStringLiteral("关于 macdowsOS Desktop"), "settings:About");
    }
    presentMenu();
}
bool MenuBarWindow::eventFilter(QObject *target, QEvent *event) {
    if (isVisible() && m_menu && m_menu->isVisible()) {
        if (event->type() == QEvent::MouseMove) {
            const auto revision = ++m_menuTrackingRevision;
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const QPoint position = mouse->globalPosition().toPoint();
            const int index = hitAt(mapFromGlobal(position));
            if (index >= 0 && m_hits[index].enabled) {
                const QString requested = m_hits[index].id;
                if (requested != m_openMenu && menuOrder().contains(requested)) {
                    QTimer::singleShot(0, this, [this, revision, requested, position] {
                        if (revision != m_menuTrackingRevision || !isVisible() || !m_menu->isVisible())
                            return;
                        const QRectF item = m_items.value(requested);
                        if (item.contains(mapFromGlobal(position)))
                            showMenu(requested, mapToGlobal(item.bottomLeft().toPoint()));
                    });
                    return true;
                }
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
        } else if (event->type() == QEvent::MouseButtonPress) {
            ++m_menuTrackingRevision;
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
