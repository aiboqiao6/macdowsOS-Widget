#include "WindowManager.h"
#include <QFileInfo>
#include <QUrl>
#include "FileLocations.h"
#include "WindowsIntegration.h"
#include "shell/shellappearance.h"

#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QTimer>
#include <QDebug>
#include <QScreen>
#include <QStyleHints>
#include <QCursor>
#include <memory>
#include <QIcon>
#include <QHash>
#include <QJSValue>
#include <QGuiApplication>
#include <QPointer>
#include <QUuid>
#include <Windows.h>
#include <dwmapi.h>
#include <algorithm>

namespace {
struct PendingExplorerWindow {
    QPointer<QQuickWindow> window;
    ~PendingExplorerWindow() { delete window.data(); }
};

QScreen *explorerScreen(const MONITORINFO &monitor)
{
    // On Windows, Qt scales the screen size and keeps its native origin.
    const QPoint origin(monitor.rcMonitor.left, monitor.rcMonitor.top);
    for (auto *screen : QGuiApplication::screens()) {
        if (screen->geometry().topLeft() == origin)
            return screen;
    }
    return nullptr;
}

QRect explorerWindowGeometry(HWND source, const MONITORINFO &monitor, const QScreen &screen)
{
    RECT frame{};
    if (IsIconic(source) || IsZoomed(source)) {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (!GetWindowPlacement(source, &placement))
            return {};
        frame = placement.rcNormalPosition;
        if (!(GetWindowLongPtrW(source, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
            // Convert the restored bounds from work-area to screen coordinates.
            OffsetRect(&frame, monitor.rcWork.left - monitor.rcMonitor.left,
                       monitor.rcWork.top - monitor.rcMonitor.top);
        }
    } else if (FAILED(DwmGetWindowAttribute(source, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))
               && !GetWindowRect(source, &frame)) {
        return {};
    }
    if (frame.right <= frame.left || frame.bottom <= frame.top)
        return {};

    const QPoint origin = screen.geometry().topLeft();
    const qreal scale = screen.devicePixelRatio();
    const QPoint topLeft(qRound((frame.left - origin.x()) / scale),
                         qRound((frame.top - origin.y()) / scale));
    const QPoint bottomRight(qRound((frame.right - origin.x()) / scale),
                             qRound((frame.bottom - origin.y()) / scale));
    return QRect(origin + topLeft, QSize(bottomRight.x() - topLeft.x(), bottomRight.y() - topLeft.y()));
}
}

WindowManager::WindowManager(QQmlEngine *engine, QObject *parent)
    : QObject(parent), m_engine(engine) {}

bool WindowManager::openWindow(const QString &path)
{
    FileLocations locations;
    const QString folder = path.isEmpty() ? locations.defaultWindowUrl() : locations.normalizeFolder(path);
    return showWindow(createWindow(folder));
}

bool WindowManager::search(const QString &query, const QString &folder)
{
    if (query.trimmed().isEmpty())
        return false;
    const bool computer = folder.isEmpty();
    const QString path = computer ? FileLocations().homeUrl() : FileLocations::normalizeFolder(folder);
    const QVariantMap tab{{QStringLiteral("path"), path},
                          {QStringLiteral("search"), query},
                          {QStringLiteral("searchComputer"), computer},
                          {QStringLiteral("searchExpanded"), true},
                          {QStringLiteral("recursiveSearch"), true}};
    return showWindow(createWindow(path, {tab}));
}

bool WindowManager::revealFile(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() && !file.isDir() && !file.isSymLink())
        return false;
    if (file.isRoot())
        return openWindow(file.absoluteFilePath());
    const QString folder = FileLocations().normalizeFolder(file.absolutePath());
    const QStringList selection{QUrl::fromLocalFile(file.absoluteFilePath()).toString()};
    const QVariantMap tab{{QStringLiteral("path"), folder},
                          {QStringLiteral("selection"), selection},
                          {QStringLiteral("showHidden"), file.isHidden()}};
    return showWindow(createWindow(folder, {tab}, 0));
}

ExplorerWindowActivation WindowManager::prepareExplorerWindow(const ExplorerWindowState &state)
{
    if (state.tabs.isEmpty() || state.activeTab < 0 || state.activeTab >= state.tabs.size())
        return {};
    FileLocations locations;
    const QString defaultFolder = locations.defaultWindowUrl();
    QVariantList tabs;
    QString first;
    for (const auto &tab : state.tabs) {
        const QString path = tab.path.isEmpty() ? defaultFolder : locations.normalizeFolder(tab.path);
        if (path.isEmpty())
            return {};
        if (tabs.isEmpty())
            first = path;
        tabs.append(QVariantMap{{QStringLiteral("path"), path}, {QStringLiteral("selection"), tab.selection}});
    }
    auto *window = createWindow(first, tabs, state.activeTab, state.sourceWindow ? &state : nullptr);
    if (!window)
        return {};
    const auto pending = std::make_shared<PendingExplorerWindow>();
    pending->window = window;
    return [this, pending, presentation = state.presentation] {
        if (auto *window = pending->window.data()) {
            pending->window.clear();
            showWindow(window, presentation);
        }
    };
}

bool WindowManager::openTransferredTab(QQuickWindow *source, const QVariantMap &state)
{
    return openTransferredTab({source, std::nullopt, {}}, state);
}

bool WindowManager::detachDraggedTab(QQuickWindow *source, const QVariantMap &state,
                                     const QPoint &cursor, const QPoint &offset)
{
    return openTransferredTab({source, cursor, offset}, state);
}

bool WindowManager::openTransferredTab(const TabPlacement &placement, const QVariantMap &state)
{
    auto *source = placement.source;
    if (!m_windows.contains(source) || !source->isVisible() || !source->property("canCreateTab").toBool())
        return false;
    return showWindow(createWindow(state.value(QStringLiteral("path")).toString(), {state}, 0, nullptr, &placement));
}

int WindowManager::tabDragDistance() const
{
    return QGuiApplication::styleHints()->startDragDistance();
}

QVariantMap WindowManager::updateTabDrag(QQuickWindow *source, bool scrollAtEdge)
{
    const QPoint position = QCursor::pos();
    if (!source || !m_windows.contains(source) || !source->isVisible()
        || (m_tabDragSource && m_tabDragSource != source))
        return {{QStringLiteral("tracking"), false}, {QStringLiteral("index"), -1}};
    m_tabDragSource = source;
    POINT physicalCursor{};
    QQuickWindow *hit = nullptr;
    if (source->property("canCreateTab").toBool() && GetCursorPos(&physicalCursor)) {
        const HWND root = GetAncestor(WindowFromPoint(physicalCursor), GA_ROOT);
        for (auto *window : m_windows) {
            if (window->isVisible() && window->visibility() != QWindow::Minimized
                && reinterpret_cast<HWND>(window->winId()) == root) {
                hit = window;
                break;
            }
        }
    }

    QVariantMap location;
    QVariant result;
    if (hit && QMetaObject::invokeMethod(hit, "tabDropIndexAt", Q_RETURN_ARG(QVariant, result),
                                        Q_ARG(QVariant, QVariant(hit->mapFromGlobal(position))),
                                        Q_ARG(QVariant, QVariant(hit != source)),
                                        Q_ARG(QVariant, QVariant(scrollAtEdge)))) {
        if (result.metaType() == QMetaType::fromType<QJSValue>())
            result = result.value<QJSValue>().toVariant();
        location = result.toMap();
    }

    const int index = location.value(QStringLiteral("index"), -1).toInt();
    auto *target = index >= 0 ? hit : nullptr;
    if (m_tabDropWindow != target) {
        resetTabDropIndicator();
        m_tabDropWindow = target;
    }
    if (target)
        target->setProperty("tabDropIndicator", index);
    return {{QStringLiteral("tracking"), true}, {QStringLiteral("window"), QVariant::fromValue(hit)},
            {QStringLiteral("index"), index},
            {QStringLiteral("inStrip"), location.value(QStringLiteral("inStrip"), false)},
            {QStringLiteral("position"), position},
            {QStringLiteral("sourcePosition"), source->mapFromGlobal(position)}};
}

void WindowManager::clearTabDropIndicator(QQuickWindow *source)
{
    if (m_tabDragSource != source)
        return;
    m_tabDragSource.clear();
    resetTabDropIndicator();
}

void WindowManager::resetTabDropIndicator()
{
    if (m_tabDropWindow)
        m_tabDropWindow->setProperty("tabDropIndicator", -1);
    m_tabDropWindow.clear();
}

QList<QQuickWindow *> WindowManager::mergeCandidates(QQuickWindow *destination) const
{
    QList<QQuickWindow *> candidates;
    if (!m_windows.contains(destination) || !destination->isVisible()
        || !destination->property("canCreateTab").toBool())
        return candidates;

    struct MergeOrder {
        QHash<HWND, QQuickWindow *> windows;
        QList<QQuickWindow *> &candidates;
    } order{{}, candidates};
    for (auto *window : m_windows) {
        if (window != destination && window->isVisible() && window->visibility() != QWindow::Minimized
            && window->property("canCreateTab").toBool()) {
            order.windows.insert(reinterpret_cast<HWND>(window->winId()), window);
        }
    }
    if (!order.windows.isEmpty()) {
        EnumWindows([](HWND handle, LPARAM data) -> BOOL {
            auto &order = *reinterpret_cast<MergeOrder *>(data);
            if (auto *window = order.windows.value(handle))
                order.candidates.append(window);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&order));
    }
    return candidates;
}

bool WindowManager::canMergeFinderWindows(QQuickWindow *destination) const
{
    return !mergeCandidates(destination).isEmpty();
}

bool WindowManager::mergeFinderWindows(QQuickWindow *destination)
{
    const auto candidates = mergeCandidates(destination);
    if (candidates.isEmpty())
        return false;
    QVariantList tabs;
    for (auto *window : candidates) {
        QVariant state;
        if (!QMetaObject::invokeMethod(window, "tabTransferStates", Q_RETURN_ARG(QVariant, state)))
            return false;
        if (state.metaType() == QMetaType::fromType<QJSValue>())
            state = state.value<QJSValue>().toVariant();
        const auto sourceTabs = state.toList();
        if (sourceTabs.isEmpty())
            return false;
        tabs.append(sourceTabs);
    }
    QVariant appended;
    if (!QMetaObject::invokeMethod(destination, "appendTransferredTabs", Q_RETURN_ARG(QVariant, appended),
                                   Q_ARG(QVariant, tabs)) || !appended.toBool())
        return false;
    for (auto *window : candidates)
        window->close();
    return true;
}

QQuickWindow *WindowManager::createWindow(const QString &folder, const QVariantList &tabs, qsizetype activeTab,
                                         const ExplorerWindowState *explorer, const TabPlacement *tabPlacement)
{
    if (folder.isEmpty())
        return nullptr;
    QQuickWindow *tabSource = tabPlacement ? tabPlacement->source : nullptr;
    const auto cursor = tabPlacement ? tabPlacement->cursor : std::nullopt;
    QQmlComponent component(m_engine, QUrl(QStringLiteral("qrc:/qt/qml/macdowsos files/main.qml")));
    QPointer<QQuickWindow> previous = tabSource ? tabSource
        : qobject_cast<QQuickWindow *>(QGuiApplication::focusWindow());
    if (!m_windows.contains(previous.data()))
        previous.clear();
    const HWND source = explorer ? reinterpret_cast<HWND>(explorer->sourceWindow) : nullptr;
    MONITORINFO sourceMonitor{};
    sourceMonitor.cbSize = sizeof(sourceMonitor);
    QPointer<QScreen> screen;
    if (source && GetMonitorInfoW(MonitorFromWindow(source, MONITOR_DEFAULTTONULL), &sourceMonitor))
        screen = explorerScreen(sourceMonitor);
    const QRect sourceGeometry = screen ? explorerWindowGeometry(source, sourceMonitor, *screen) : QRect{};
    if (cursor)
        screen = QGuiApplication::screenAt(*cursor);
    if (!screen)
        screen = previous ? previous->screen() : QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (previous && previous->screen() != screen)
        previous.clear();
    QVariantMap initialProperties{
        {QStringLiteral("initialPath"), folder},
        {QStringLiteral("workArea"), screen ? screen->availableGeometry() : QRect{}}
    };
    if (tabSource) {
        initialProperties.insert(QStringLiteral("initialTransferredTab"), tabs.constFirst());
        for (const char *property : {"sidebarRequested", "sidebarWidth", "toolbarVisible", "statusBarVisible",
                                     "locationBarVisible", "previewRequested", "showTabBar"}) {
            initialProperties.insert(QString::fromLatin1(property), tabSource->property(property));
        }
    }
    QObject *object = component.createWithInitialProperties(initialProperties);
    auto *window = qobject_cast<QQuickWindow *>(object);
    if (!window) {
        qWarning() << component.errors();
        delete object;
        return nullptr;
    }
    if (tabSource)
        window->setProperty("initialTransferredTab", QVariant::fromValue(QJSValue(QJSValue::NullValue)));
    if (!tabs.isEmpty() && !tabSource) {
        QVariant initialized;
        if (!QMetaObject::invokeMethod(window, "initializeExplorerTabs", Q_RETURN_ARG(QVariant, initialized),
                                       Q_ARG(QVariant, tabs), Q_ARG(QVariant, int(activeTab))) || !initialized.toBool()) {
            delete window;
            return nullptr;
        }
    }
    window->setIcon(QIcon(QStringLiteral(":/desktop/finder.png")));
    QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
    window->QObject::setParent(this);
    if (screen) {
        window->setScreen(screen);
        const auto area = screen->availableGeometry();
        QSize preferredSize = window->size();
        if (sourceGeometry.isValid())
            preferredSize = sourceGeometry.size();
        else if (tabSource && tabSource->visibility() == QWindow::Windowed)
            preferredSize = tabSource->size();
        const QSize size = preferredSize.expandedTo(window->minimumSize()).boundedTo(area.size());
        const int offset = qRound(ShellAppearance::number("finder.cascadeOffset"));
        const QPoint defaultPosition = previous ? previous->position() + QPoint(offset, offset)
                                                : area.center() - QPoint(size.width() / 2, size.height() / 2);
        QPoint preferred = sourceGeometry.isValid() ? sourceGeometry.topLeft() : defaultPosition;
        if (cursor)
            preferred = *cursor - tabPlacement->offset;
        window->setGeometry(QRect(
            qBound(area.left(), preferred.x(), area.right() + 1 - size.width()),
            qBound(area.top(), preferred.y(), area.bottom() + 1 - size.height()),
            size.width(), size.height()));
    }
    const auto refreshWorkArea = [window] {
        if (const auto *current = window->screen()) {
            const auto area = current->availableGeometry();
            window->setProperty("workArea", area);
            if (window->visibility() == QWindow::Windowed) {
                const QSize legal = window->size().boundedTo(area.size());
                if (legal != window->size())
                    window->resize(legal);
            }
        }
    };
    const auto workAreaConnection = std::make_shared<QMetaObject::Connection>();
    const auto watchScreen = [window, refreshWorkArea, workAreaConnection](QScreen *current) {
        QObject::disconnect(*workAreaConnection);
        if (current)
            *workAreaConnection = QObject::connect(current, &QScreen::availableGeometryChanged,
                                                   window, refreshWorkArea);
        refreshWorkArea();
    };
    connect(window, &QWindow::screenChanged, window, watchScreen);
    watchScreen(window->screen());
    // Explorer can change while the Finder component is loading.
    if (explorer && !WindowsIntegration::matchesExplorerFrame(*explorer)) {
        delete window;
        return nullptr;
    }
    return window;
}

bool WindowManager::showWindow(QQuickWindow *window, ExplorerWindowState::Presentation presentation)
{
    if (!window)
        return false;
    registerWindow(window);
    m_windows.insert(window);
    connect(window, &QObject::destroyed, this, [this, window] {
        m_windows.remove(window);
        if (!m_tabDragSource)
            resetTabDropIndicator();
    });
    if (presentation == ExplorerWindowState::Presentation::Minimized) {
        window->showMinimized();
        return true;
    }
    if (presentation == ExplorerWindowState::Presentation::Maximized)
        window->showMaximized();
    else
        window->show();
    window->requestActivate();
    return true;
}

void WindowManager::releaseWindow(QQuickWindow *window)
{
    if (!m_windows.remove(window)) return;
    clearTabDropIndicator(window);
    // Let Qt finish delivering the close event before destroying QML/native surfaces.
    window->deleteLater();

}



WindowManager::~WindowManager() {
    const auto windows = m_windows;
    m_windows.clear();
    for (auto *window : windows) {
        QObject::disconnect(window, nullptr, this, nullptr);
        delete window;
    }
}
void WindowManager::registerWindow(QQuickWindow *window) {
    if (!window) return;
    window->setProperty("desktopApplicationWindow", true);
    window->setProperty("desktopApplicationId", "builtin:finder");
    if (window->property("desktopFinderWindowToken").toString().isEmpty())
        window->setProperty("desktopFinderWindowToken", QUuid::createUuid().toString(QUuid::WithoutBraces));
    window->setIcon(QIcon(QStringLiteral(":/desktop/finder.png")));
}

QVariantList WindowManager::windowMenuEntries(QQuickWindow *active) const {
    QVariantList entries;
    for (auto *window : QGuiApplication::allWindows()) {
        if (window->property("desktopApplicationId").toString() != QStringLiteral("builtin:finder")
            || !window->isVisible()) continue;
        const auto token = window->property("desktopFinderWindowToken").toString();
        if (token.isEmpty()) continue;
        entries.append(QVariantMap{{QStringLiteral("text"), window->title()},
            {QStringLiteral("command"), QStringLiteral("window:") + token},
            {QStringLiteral("enabled"), true}, {QStringLiteral("checkable"), true},
            {QStringLiteral("checked"), window == active}});
    }
    std::sort(entries.begin(), entries.end(), [](const QVariant &a, const QVariant &b) {
        const auto first = a.toMap(), second = b.toMap();
        const int comparison = QString::localeAwareCompare(first.value(QStringLiteral("text")).toString(), second.value(QStringLiteral("text")).toString());
        return comparison ? comparison < 0 : first.value(QStringLiteral("command")).toString() < second.value(QStringLiteral("command")).toString();
    });
    return entries;
}

bool WindowManager::activateWindow(const QString &token) {
    if (token.isEmpty()) return false;
    for (auto *candidate : QGuiApplication::allWindows()) {
        if (candidate->property("desktopApplicationId").toString() != QStringLiteral("builtin:finder")
            || candidate->property("desktopFinderWindowToken").toString() != token || !candidate->isVisible()) continue;
        QPointer<QWindow> window(candidate);
        if (window->visibility() == QWindow::Minimized) window->showNormal();
        if (window) window->raise();
        if (window) window->requestActivate();
        return bool(window);
    }
    return false;
}

void WindowManager::bringAllToFront() {
    QPointer<QQuickWindow> active;
    for (auto *candidate : QGuiApplication::allWindows()) {
        if (candidate->property("desktopApplicationId").toString() != QStringLiteral("builtin:finder")
            || !candidate->isVisible()) continue;
        QPointer<QWindow> window(candidate);
        if (window->isActive()) active = qobject_cast<QQuickWindow*>(window.data());
        if (window->visibility() == QWindow::Minimized) window->showNormal();
        if (window) window->raise();
    }
    if (active) active->requestActivate();
}

void WindowManager::applyToFinderWindows(const QString &operation)
{
    QList<QPointer<QQuickWindow>> windows;
    for (auto *window : m_windows)
        if (window->isVisible() && window->objectName() == QStringLiteral("finderWindow"))
            windows.append(window);

    for (const auto &window : windows) {
        if (!window) continue;
        if (operation == QStringLiteral("closeAll"))
            window->close();
        else if (operation == QStringLiteral("minimizeAll"))
            window->showMinimized();
        else if (operation == QStringLiteral("zoomAll")
                 && (window->visibility() == QWindow::Windowed || window->visibility() == QWindow::Maximized))
            window->setVisibility(window->visibility() == QWindow::Maximized ? QWindow::Windowed : QWindow::Maximized);
    }
}

bool WindowManager::activateExisting() {
    for (auto *window : QGuiApplication::allWindows()) {
        if (window->property("desktopApplicationId").toString() == QStringLiteral("builtin:finder")
            && window->isVisible() && window->isActive())
            return activateWindow(window->property("desktopFinderWindowToken").toString());
    }
    for (auto *window : m_windows) {
        if (window->visibility() == QWindow::Minimized) window->showNormal();
        window->show();
        window->raise();
        window->requestActivate();
        return true;
    }
    return false;
}
