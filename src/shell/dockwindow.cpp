#include "dockwindow.h"
#include "dockfolderstack.h"
#include "shellappearance.h"
#include "shellmotion.h"
#include "shellfileoperations.h"
#include <QToolTip>
#include "shellicons.h"
#include "shellpreferences.h"
#include "ui/liquidglassmenu.h"
#include "windowmodel.h"
#include "windowmotion.h"
#include <QApplication>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QDir>
#include <QPointer>
#include <QDrag>
#include <QHideEvent>
#include <QDragEnterEvent>
#include <QFileInfo>
#include "ui/macdialog.h"
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QStandardPaths>
#include <QTransform>
#include <QUrl>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <optional>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#include <windowsx.h>
#endif
// Tooltips use the same material and backdrop capture as the other shell surfaces.
class DockTooltip final : public ShellSurface {
public:
    DockTooltip() : ShellSurface("desktopDockTooltip") {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setWindowFlag(Qt::WindowTransparentForInput);
        setAnimationEnabled(false);
    }
    void display(const QString& text, const QRect& bounds) {
        const bool changed = m_text != text;
        m_text = text;
        setAccessibleName(text);
        if (!isVisible()) present(bounds);
        else if (geometry() != bounds) {
            setFixedSize(bounds.size());
            move(bounds.topLeft());
        }
        if (changed) update();
    }
protected:
    void paintOverlay(QPainter& painter) override {
        const int pixels = qRound(ShellAppearance::number("dock.tooltipFont"));
        auto textFont = font();
        textFont.setPixelSize(pixels);
        const QString text = QFontMetrics(textFont).elidedText(m_text, Qt::ElideMiddle,
            qMax(1, width() - qRound(ShellAppearance::number("dock.tooltipTextPadding"))));
        label(painter, rect(), text, pixels, false, {}, Qt::AlignCenter);
    }
    void resizeEvent(QResizeEvent* event) override {
        ShellSurface::resizeEvent(event);
        setSurfaceRect(rect(), ShellAppearance::number("dock.tooltipRadius"));
    }
private:
    QString m_text;
};

namespace {
#ifdef Q_OS_WIN
// OLE pumps the source thread's messages while QDrag::exec() is active.
// The returned action alone cannot distinguish Escape from an ignored drop.
class DockDragRelease {
public:
    DockDragRelease() : previous(s_active) {
        s_active = this;
        hook = SetWindowsHookExW(WH_GETMESSAGE, observe, nullptr, GetCurrentThreadId());
    }
    ~DockDragRelease() {
        if (hook)
            UnhookWindowsHookEx(hook);
        s_active = previous;
    }
    DockDragRelease(const DockDragRelease &) = delete;
    DockDragRelease &operator=(const DockDragRelease &) = delete;

    std::optional<POINT> releasedAt() const {
        return canceled ? std::nullopt : release;
    }

private:
    static LRESULT CALLBACK observe(int code, WPARAM removed, LPARAM data) {
        if (code == HC_ACTION && s_active) {
            const auto &message = *reinterpret_cast<const MSG *>(data);
            if ((message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN)
                && message.wParam == VK_ESCAPE)
                s_active->canceled = true;
            else if (removed == PM_REMOVE && (message.message == WM_LBUTTONUP || message.message == WM_NCLBUTTONUP))
                s_active->release = message.pt;
        }
        return CallNextHookEx(nullptr, code, removed, data);
    }

    static inline thread_local DockDragRelease *s_active = nullptr;
    DockDragRelease *previous;
    HHOOK hook = nullptr;
    bool canceled = false;
    std::optional<POINT> release;
};
#endif

bool sameExe(const QString &a, const QString &b) {
    const QString left = a == "builtin:settings" ? QCoreApplication::applicationFilePath() : a;
    const QString right = b == "builtin:settings" ? QCoreApplication::applicationFilePath() : b;
    return !left.isEmpty() && QDir::fromNativeSeparators(left).compare(
                                 QDir::fromNativeSeparators(right), Qt::CaseInsensitive) == 0;
}
QRectF interpolateRect(const QRectF &from, const QRectF &to, qreal progress) {
    return QRectF(from.topLeft() + (to.topLeft() - from.topLeft()) * progress,
                  from.size() + (to.size() - from.size()) * progress);
}
// DockBar fSize, fishSpeed and moveSpeed in the 26B131 Dock.
constexpr qreal kFishRadiusInTiles = 3.;
constexpr qreal kFishSpeedMs = 42.;
constexpr qreal kFishDragDurationMs = 270.;
const qreal kFishPeakWidth = 2 * qSin(M_PI / (4 * kFishRadiusInTiles));
constexpr int kLaunchBounceArcsMs[] = {500, 326, 212};
constexpr int kLaunchBounceDurationMs =
    kLaunchBounceArcsMs[0] + kLaunchBounceArcsMs[1] + kLaunchBounceArcsMs[2];

QRectF collapsedTile(const QRectF &bounds, int position, bool folder) {
    if (folder) {
        // Dock stacks open a slot along the shelf while keeping their full height.
        return position == 0
            ? QRectF(bounds.center().x(), bounds.top(), 0, bounds.height())
            : QRectF(bounds.left(), bounds.center().y(), bounds.width(), 0);
    }
    const QPointF pivot = position == 0 ? QPointF(bounds.center().x(), bounds.bottom())
        : QPointF(position == 1 ? bounds.left() : bounds.right(), bounds.center().y());
    return QRectF(pivot, QSizeF(0, 0));
}
Qt::DropAction dockDropAction(const QDropEvent *event,const QString& folder = {}) {
    const auto actions = event->possibleActions();
    if (event->mimeData()->hasFormat("application/x-macdows-dock") &&
        actions.testFlag(Qt::MoveAction))
        return Qt::MoveAction;
    if (!folder.isEmpty()) return ShellFileOperations::dropAction(event,folder);
    // Pinning and opening never transfer ownership of external files. Returning
    // MoveAction would allow a source to remove its originals after the drop.
    if (actions.testFlag(Qt::CopyAction))
        return Qt::CopyAction;
    if (actions.testFlag(Qt::LinkAction))
        return Qt::LinkAction;
    return Qt::IgnoreAction;
}
} // namespace
DockWindow::DockWindow(ApplicationCatalog *apps, WindowModel *windows,
                       std::function<void(const QString &)> action)
    : ShellSurface("desktopDock"), m_apps(apps), m_windows(windows), m_action(std::move(action)) {
    m_base = ShellAppearance::number("dock.defaultIcon");
    m_tooltip = new DockTooltip;
    m_stack = new DockFolderStack(apps, this);
    m_stack->visualChanged = [this] { update(); };
    setAccessibleName(QStringLiteral("程序坞"));
    setLiquidGlassSurface(LiquidGlassStyle::Surface::Dock);
    setAcceptDrops(true);
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, &DockWindow::tick);
#ifdef Q_OS_WIN
    m_inputRegionSettle.setSingleShot(true);
    m_inputRegionSettle.setInterval(120);
    connect(this, &QtGlassFlowScene::frameRendered, this, [this] {
        m_renderedInputRegion = m_inputRegion;
    });
    connect(this, &QOpenGLWidget::aboutToCompose, this, &DockWindow::coverComposedFrame);
    connect(&m_inputRegionSettle, &QTimer::timeout, this, [this] {
        commitInputRegion(m_composedInputRegion);
    });
#endif
    m_edgePoll.setInterval(qRound(ShellAppearance::number("dock.edgePollMs")));
    m_edgePoll.setTimerType(Qt::CoarseTimer);
    m_folderSpring.setSingleShot(true);
    m_folderSpring.setInterval(qRound(ShellAppearance::number("dock.stack.springOpenMs")));
    connect(&m_folderSpring,&QTimer::timeout,this,[this] {
        if (!m_dropActive || m_dropFolder.isEmpty()) return;
        for (const auto& item:m_items) if (item.app.target==m_dropFolder) {
            m_stack->openFolder(m_dropFolder,folderStackAnchor(int(&item-m_items.constData())),m_position,true);
            break;
        }
    });
    connect(&m_edgePoll, &QTimer::timeout, this, &DockWindow::updateAutoHide);
    connect(apps, &ApplicationCatalog::changed, this, &DockWindow::refreshItems);
    connect(windows, &WindowModel::changed, this, &DockWindow::refreshItems);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("shell/dock/") || key == "shell/display" ||
                    key == "shell/recent" || key == "shell/iconStyle" || key == "shell/folderColor")
                    applyPreferences();
            });
    applyPreferences();
}
DockWindow::~DockWindow() { delete m_stack; delete m_tooltip; }

QStringList DockWindow::pinned() const {
    auto value = ShellPreferences::instance()->value("shell/dock/pins");
    return value.isValid() && !value.isNull()
               ? value.toStringList()
               : QStringList{"builtin:finder", "builtin:launchpad", "builtin:settings"};
}
void DockWindow::pin(const QString &id, int before) {
    if (m_apps->application(id).id.isEmpty())
        return;
    auto list = pinned();
    list.removeAll(id);
    list.insert(before < 0 ? list.size() : qBound(0, before, int(list.size())), id);
    ShellPreferences::instance()->setValue("shell/dock/pins", list);
}
void DockWindow::unpin(const QString &id) {
    auto list = pinned();
    list.removeAll(id);
    ShellPreferences::instance()->setValue("shell/dock/pins", list);
}
void DockWindow::applyPreferences() {
    auto *p = ShellPreferences::instance();
    const int position = p->value("shell/dock/position").toInt();
    if (m_position != position) {
        m_itemTransition.invalidate();
        m_itemProgress = 1;
        m_retiringItems.clear();
        m_hoverInputValid = false;
        m_layoutAnchorValid = false;
        resetMagnification();
        m_pointer = QPointF(-1000, -1000);
    }
    m_position = position;
    m_screen = QGuiApplication::primaryScreen();
    for (auto *s : QGuiApplication::screens())
        if (s->name() == p->value("shell/display").toString())
            m_screen = s;
    refreshItems();
    if (p->value("shell/dock/enabled", true).toBool()) {
        show();
        raise();
        m_edgePoll.start();
        updateAutoHide();
    } else {
        finishDrag();
        m_tick.stop();
        m_edgePoll.stop();
        hide();
    }
}
void DockWindow::refreshItems() {
    QHash<QString, int> oldOrder;
    for (int i = 0; i < m_items.size(); ++i)
        oldOrder.insert(m_items[i].app.id, i);
    QVector<Item> next;
    const QStringList pins = pinned();
    auto append = [&](DesktopApplication app, bool pinned, bool special = false, int group = 0) {
        if (app.id.isEmpty())
            return;
        for (const auto &i : next)
            if (i.app.id == app.id ||
                sameExe(i.app.target, app.target))
                return;
        Item item;
        item.dockIcon = ShellIcons::dockIcon(app);
        item.app = std::move(app);
        item.pinned = pinned;
        item.special = special;
        item.group = group;
        item.running = !m_windows->forApplication(item.app.target).isEmpty();
        const int previous = oldOrder.value(item.app.id, -1);
        if (previous >= 0)
            item.launchBounce = m_items[previous].launchBounce;
        next.append(std::move(item));
    };
    QStringList folderPins;
    for (const QString &id : pins) {
        const auto app = m_apps->application(id);
        if (app.folder) folderPins.append(id);
        else append(app, true);
    }
    const int firstRunning = next.size();
    for (const auto &w : m_windows->windows()) {
        bool represented = false;
        for (const auto &i : next)
            if (sameExe(i.app.target, w.executable))
                represented = true;
        if (!represented && !w.executable.isEmpty()) {
            DesktopApplication app;
            if (w.process == QCoreApplication::applicationPid())
                app = m_apps->application("builtin:settings");
            else {
                app.id = w.executable;
                app.target = w.executable;
                app.name = QFileInfo(w.executable).completeBaseName();
                app.icon = w.icon.isNull() ? QImage(":/desktop/application.png") : w.icon;
            }
            append(app, false, false, 1);
        }
    }
    if (ShellPreferences::instance()->value("shell/dock/recents", true).toBool()) {
        int count = 0;
        for (const QString &id :
             ShellPreferences::instance()->value("shell/recent").toStringList()) {
            if (count >= qRound(ShellAppearance::number("dock.recentLimit"))) break;
            const int previousCount = next.size();
            append(m_apps->application(id), false, false, 1);
            if (next.size() != previousCount) ++count;
        }
    }
    for (const auto& id : folderPins) append(m_apps->application(id), true, false, 2);
    if (!ShellPreferences::instance()->value("shell/dock/minimizeIntoApp", true).toBool())
        for (const auto &window : m_windows->windows())
            if (window.minimized) {
                Item item;
                item.app = m_apps->application(window.executable);
                item.app.id = "window:" + QString::number(window.id);
                item.app.name = window.title;
                item.app.icon =
                    window.icon.isNull() ? QImage(":/desktop/application.png") : window.icon;
                item.app.nativeIcon = {};
                item.dockIcon = ShellIcons::dockIcon(item.app);
                item.window = window.id;
                item.special = true;
                item.group = 2;
                next.append(item);
            }
    // Z-order and running/recent status should not change an existing app's slot.
    const auto runningEnd = std::find_if(next.begin() + firstRunning, next.end(),
                                        [](const Item &item) { return item.group != 1; });
    std::stable_sort(next.begin() + firstRunning, runningEnd, [&](const Item &left, const Item &right) {
        return oldOrder.value(left.app.id, int(m_items.size())) < oldOrder.value(right.app.id, int(m_items.size()));
    });
    auto folder =
        m_apps->application(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    folder.name = QStringLiteral("下载");
    folder.icon = QImage(":/desktop/downloads.png");
    append(folder, true, true, 2);
    append(m_apps->application("builtin:trash"), true, true, 2);
    const bool orderChanged = !std::equal(m_items.cbegin(), m_items.cend(), next.cbegin(), next.cend(),
        [](const Item &left, const Item &right) { return left.app.id == right.app.id && left.group == right.group; });
    const bool animateItems = orderChanged && isVisible() && !m_shelf.isEmpty()
        && ShellPreferences::instance()->motion();
    if (!orderChanged && m_itemTransition.isValid()) {
        for (int i = 0; i < next.size(); ++i) {
            next[i].transitionOrigin = m_items[i].transitionOrigin;
            next[i].transitionOpacity = m_items[i].transitionOpacity;
        }
    }
    if (animateItems) {
        QSet<QString> incoming;
        for (auto &item : next) {
            incoming.insert(item.app.id);
            const int oldIndex = oldOrder.value(item.app.id, -1);
            if (oldIndex >= 0) {
                item.transitionOrigin = m_items[oldIndex].rect;
                item.transitionOpacity = m_items[oldIndex].opacity;
            } else {
                const auto retiring = std::find_if(m_retiringItems.cbegin(), m_retiringItems.cend(),
                    [&](const Item &old) { return old.app.id == item.app.id; });
                if (retiring != m_retiringItems.cend()) {
                    item.transitionOrigin = interpolateRect(retiring->rect, collapsedTile(retiring->rect, m_position, retiring->app.folder), m_itemProgress);
                    item.transitionOpacity = retiring->opacity * (1 - m_itemProgress);
                } else {
                    item.transitionOrigin = {};
                    item.transitionOpacity = 0;
                }
            }
        }
        for (auto &item : m_retiringItems) {
            if (incoming.contains(item.app.id)) {
                item.opacity = 0;
                continue;
            }
            item.rect = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
            item.opacity *= 1 - m_itemProgress;
        }
        m_retiringItems.removeIf([](const Item &item) { return item.opacity <= 0; });
        for (const auto &item : std::as_const(m_items))
            if (!incoming.contains(item.app.id) && item.opacity > 0 && item.app.id != m_draggedId)
                m_retiringItems.append(item);
        m_shelfOrigin = m_shelf;
        m_separatorOrigins = m_separators;
        m_itemProgress = 0;
        m_itemTransition.start();
    } else if (orderChanged) {
        m_itemTransition.invalidate();
        m_itemProgress = 1;
        m_retiringItems.clear();
    }
    if (orderChanged) {
        const auto matchIndex = [&](int index) {
            if (index < 0 || index >= m_items.size())
                return -1;
            const QString &id = m_items[index].app.id;
            const auto match = std::find_if(next.cbegin(), next.cend(), [&](const Item &item) { return item.app.id == id; });
            return match == next.cend() ? -1 : int(match - next.cbegin());
        };
        m_pressed = matchIndex(m_pressed);
    }
    m_items = std::move(next);
    QVector<QPair<QString,QImage>> folders;
    for (const auto& item:m_items) if (item.app.folder && !item.app.id.startsWith("builtin:")) folders.append({item.app.target,item.dockIcon});
    m_stack->updateFolderPreviews(folders);
    setProperty("dockItemCount", m_items.size());
    if (!m_screen)
        return;
    const QRect area = m_screen->availableGeometry();
    const qreal available = qMax(1., (m_position == 0 ? area.width() : area.height())
                                     - ShellAppearance::number("dock.screenInset"));
    const int count = qMax(1, int(m_items.size()));
    int separators = 0;
    for (int i = 1; i < m_items.size(); ++i)
        if (m_items[i].group != m_items[i - 1].group) ++separators;
    const qreal referenceIcon = ShellAppearance::number("dock.referenceIcon");
    const qreal spacing = (count - 1) * ShellAppearance::number("dock.itemGap")
                         + separators * ShellAppearance::number("dock.separatorGap")
                         + 2 * ShellAppearance::number("dock.contentInset")
                         + ShellAppearance::number("dock.extentPadding");
    const qreal restIcons = count + spacing / referenceIcon;
    const auto *preferences = ShellPreferences::instance();
    const qreal requestedMagnification = preferences->value("shell/dock/magnificationEnabled").toBool()
        ? preferences->value("shell/dock/magnification").toInt() / 100. : 1.;
    m_base = qMin<qreal>(ShellPreferences::instance()->value("shell/dock/size").toInt(),
                         available / restIcons);
    const qreal restExtent = m_base * restIcons;
    const qreal zoomSpace = qMax(0., available - restExtent);
    // The sine transform can add at most one amplitude at each end.
    m_magnification = qMin(requestedMagnification, 1 + zoomSpace * kFishPeakWidth / (2 * m_base));
    // Reserve the display's long axis once. Tile changes and magnification
    // only move the rendered shelf inside this transparent hit-tested band.
    const int extent = m_position == 0 ? area.width() : area.height();
    const bool launchBounce = preferences->value("shell/dock/bounce", true).toBool();
    const qreal tileDepth = m_base * m_magnification * (launchBounce ? 2. : 1.);
    const int depth = qMin(m_position == 0 ? area.height() : area.width(),
                           qCeil(qMax(tileDepth, m_base * ShellAppearance::number("dock.depthRatio"))
                                 + scaledMetric("dock.depthPadding")));
    QRect window;
    if (m_position == 0)
        window = QRect(area.left() + (area.width() - extent) / 2, area.bottom() - depth + 1, extent, depth);
    else
        window = QRect(m_position == 1 ? area.left() : area.right() - depth + 1,
                       area.top() + (area.height() - extent) / 2, depth, extent);
    if (window != geometry()) {
        const QPoint offset = geometry().topLeft() - window.topLeft();
        if (rect().contains(m_pointer.toPoint()))
            m_pointer += offset;
        m_layoutPointer += m_position == 0 ? offset.x() : offset.y();
        if (m_itemTransition.isValid()) {
            m_shelfOrigin.translate(offset);
            for (auto &separator : m_separatorOrigins)
                separator.translate(offset);
            for (auto &item : m_items)
                if (!item.transitionOrigin.isNull())
                    item.transitionOrigin.translate(offset);
            for (auto &item : m_retiringItems)
                item.rect.translate(offset);
        }
        setFixedSize(window.size());
        move(window.topLeft());
    }
    layoutItems();
    m_hovered = indexAt(m_pointer);
    updateTooltip();
    animate();
    update();
}
QRectF DockWindow::itemRect(int i) const {
    return i >= 0 && i < m_items.size() ? m_items[i].rect : QRectF{};
}
qreal DockWindow::scaledMetric(const char *key) const {
    return ShellAppearance::number(key) * m_base / ShellAppearance::number("dock.referenceIcon");
}
int DockWindow::indexAt(QPointF point) const {
    const qreal hitX = scaledMetric("dock.hitX");
    const qreal hitY = scaledMetric("dock.hitY");
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].opacity > 0 && !m_items[i].rect.isEmpty()
            && m_items[i].rect.adjusted(-hitX, -hitY, hitX, hitY).contains(point))
            return i;
    return -1;
}
qreal DockWindow::launchBounceFraction(qint64 elapsedMs) {
    // The macOS launch bounce follows three parabolic arcs (Dock Tile.updateBouncing).
    qreal peak = 1.;
    for (const int duration : kLaunchBounceArcsMs) {
        if (elapsedMs < duration) {
            const qreal distanceFromPeak = (2. * elapsedMs - duration) / duration;
            return peak * (1. - distanceFromPeak * distanceFromPeak);
        }
        elapsedMs -= duration;
        peak *= .5;
    }
    return 0.;
}

void DockWindow::layoutItems() {
    const bool horizontal = m_position == 0;
    const qreal hidden = (1 - m_visible) * autoHideTravel();
    const qreal itemGap = scaledMetric("dock.itemGap");
    const qreal contentInset = scaledMetric("dock.contentInset");
    const qreal separatorGap = scaledMetric("dock.separatorGap");
    qreal restLength = 2 * contentInset - itemGap;
    for (int i = 0; i < m_items.size(); ++i) {
        restLength += m_base + itemGap;
        if (i > 0 && m_items[i].group != m_items[i - 1].group)
            restLength += separatorGap;
    }
    m_separators.clear();
    const qreal axisExtent = horizontal ? width() : height();
    const qreal restStart = (axisExtent - restLength) / 2 + contentInset;
    const qreal restEnd = restStart + restLength - 2 * contentInset;
    qreal slot = restStart;
    // Drag insertion continues to use the untransformed slot positions.
    for (int i = 0; i < m_items.size(); ++i) {
        if (i > 0 && m_items[i].group != m_items[i - 1].group)
            slot += separatorGap;
        m_items[i].restCenter = slot + m_base / 2;
        slot += m_base + itemGap;
    }
    QList<int> visualOrder;
    if (!m_reorderId.isEmpty()) {
        const auto from = std::find_if(m_items.cbegin(), m_items.cend(),
            [this](const Item &item) { return item.app.id == m_reorderId; });
        if (from != m_items.cend()) {
            const auto before = std::find_if(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
                return item.group > from->group || (item.group == from->group && (item.special || item.app.id == m_reorderBefore));
            });
            const int fromIndex = int(from - m_items.cbegin());
            int beforeIndex = int(before - m_items.cbegin());
            visualOrder.reserve(m_items.size());
            for (int i = 0; i < m_items.size(); ++i)
                if (i != fromIndex)
                    visualOrder.append(i);
            if (beforeIndex > fromIndex)
                --beforeIndex;
            visualOrder.insert(beforeIndex, fromIndex);
        }
    }
    const auto visualIndex = [&](int i) { return visualOrder.isEmpty() ? i : visualOrder[i]; };
    const qreal center = qBound(restStart - contentInset, m_layoutPointer, restEnd + contentInset);
    const qreal magnificationRadius = kFishRadiusInTiles * m_base;
    const qreal amplitude = m_zoomLevel * m_base * (m_magnification - 1) / kFishPeakWidth;
    const auto displacement = [=](qreal edge) {
        const qreal unit = qBound(-1., (edge - center) / magnificationRadius, 1.);
        return amplitude * qSin(unit * M_PI / 2);
    };
    const qreal startDisplacement = displacement(restStart);
    const qreal expandedStart = restStart - contentInset + startDisplacement;
    const qreal length = restLength + displacement(restEnd) - startDisplacement;
    const qreal shelfStart = qBound(0., expandedStart, qMax(0., axisExtent - length));
    const qreal screenOffset = shelfStart - expandedStart;
    const qreal natural = qMin(axisExtent, length);
    slot = restStart;
    const bool leftEdge = m_position == 1;
    const qreal crossExtent = horizontal ? height() : width();
    const qreal baselineInset = scaledMetric("dock.baselineInset") - hidden;
    const qreal baseline = leftEdge ? baselineInset : crossExtent - baselineInset;
    const qreal thickness = qMax(1. / devicePixelRatioF(), scaledMetric("dock.separatorWidth"));
    const qreal separatorHeight = m_base * ShellAppearance::number("dock.separatorHeightRatio");
    for (int i = 0; i < m_items.size(); ++i) {
        const int index = visualIndex(i);
        auto &item = m_items[index];
        if (i > 0 && item.group != m_items[visualIndex(i - 1)].group) {
            const qreal restSeparator = slot + (separatorGap - itemGap) / 2;
            const qreal separatorCenter = restSeparator + displacement(restSeparator) + screenOffset;
            const qreal crossStart = leftEdge ? baseline + (m_base - separatorHeight) / 2
                                              : baseline - (m_base + separatorHeight) / 2;
            m_separators.append(horizontal
                ? QRectF(separatorCenter - thickness / 2, crossStart, thickness, separatorHeight)
                : QRectF(crossStart, separatorCenter - thickness / 2, separatorHeight, thickness));
            slot += separatorGap;
        }
        const qreal offset = displacement(slot);
        item.size = m_base + displacement(slot + m_base) - offset;
        const qreal cursor = slot + offset + screenOffset;
        const qreal bounce = item.launchBounce.isValid()
            ? item.size * launchBounceFraction(item.launchBounce.elapsed()) : 0.;
        const QRectF target = horizontal
            ? QRectF(cursor, baseline - item.size - bounce, item.size, item.size)
            : QRectF(m_position == 1 ? baseline + bounce : baseline - item.size - bounce,
                     cursor, item.size, item.size);
        const QRectF origin = item.transitionOrigin.isNull() ? collapsedTile(target, m_position, item.app.folder) : item.transitionOrigin;
        item.rect = m_itemProgress < 1 ? interpolateRect(origin, target, m_itemProgress) : target;
        item.opacity = item.transitionOpacity + (1 - item.transitionOpacity) * m_itemProgress;
        slot += m_base + itemGap;
    }
    const qreal depth = m_base + scaledMetric("dock.shelfDepth");
    const qreal edgeInset = scaledMetric("dock.shelfEdgeInset") - hidden;
    const qreal crossStart = leftEdge ? edgeInset : crossExtent - edgeInset - depth;
    const auto shelfRect = [=](qreal start, qreal extent) {
        return horizontal ? QRectF(start, crossStart, extent, depth)
                          : QRectF(crossStart, start, depth, extent);
    };
    m_restShelf = shelfRect((axisExtent - restLength) / 2, restLength);
    QRectF shelf = shelfRect(shelfStart, natural);
    if (m_itemProgress < 1) {
        shelf = interpolateRect(m_shelfOrigin, shelf, m_itemProgress);
        for (int i = 0; i < qMin(m_separatorOrigins.size(), m_separators.size()); ++i)
            m_separators[i] = interpolateRect(m_separatorOrigins[i], m_separators[i], m_itemProgress);
    }
    // ModernFloorLayer chooses its SDF corner radius from the base tile size.
    qreal radius = 12;
    if (m_base > 127)
        radius = 48;
    else if (m_base > 63)
        radius = 28;
    else if (m_base > 47)
        radius = 22;
    else if (m_base > 31)
        radius = 15;
    m_shelf = shelf;
    static const qreal radiusScale = ShellAppearance::number("dock.radius") / 15;
    m_shelfRadius = radius * radiusScale;
    setSurfaceRect(m_shelf, m_shelfRadius);
    updateWindowMask();
}

void DockWindow::updateWindowMask() {
#ifdef Q_OS_WIN
    // The HWND spans the display for animation. Clip its native input region
    // to the current layout so uncovered pixels reach windows in other threads.
    QRegion footprint;
    if (m_visible > 0 && !m_shelf.isEmpty()) {
        QPainterPath shelf;
        // Allow for shader edge coverage and fractional display scaling.
        shelf.addRoundedRect(m_shelf.adjusted(-1, -1, 1, 1), m_shelfRadius, m_shelfRadius);
        footprint = QRegion(shelf.toFillPolygon().toPolygon());
        const qreal hitX = scaledMetric("dock.hitX");
        const qreal hitY = scaledMetric("dock.hitY");
        for (const auto &item : m_items) {
            if (item.opacity > 0 && !item.rect.isEmpty())
                footprint += item.rect.adjusted(-hitX, -hitY, hitX, hitY).toAlignedRect();
        }
        for (const auto &item : m_retiringItems) {
            if (item.opacity > 0 && !item.rect.isEmpty()) {
                footprint += interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder),
                                             m_itemProgress).toAlignedRect();
            }
        }
        footprint &= rect();
    }
    // Keep a fully hidden Dock outside the native input region.
    if (footprint.isEmpty())
        footprint = QRegion(-1, -1, 1, 1);
    m_inputRegion = footprint;
#else
    ShellSurface::updateWindowMask();
#endif
}

void DockWindow::coverComposedFrame() {
#ifdef Q_OS_WIN
    const WId window = internalWinId();
    if (!window)
        return;
    const QRegion next = QTransform::fromScale(devicePixelRatioF(), devicePixelRatioF())
        .map(m_renderedInputRegion);
    if (m_inputRegionWindow != window) {
        m_composedInputRegion = next;
        commitInputRegion(next);
    } else if (next != m_composedInputRegion) {
        m_composedInputRegion = next;
        // DWM can still be showing the previous frame. Keep its pixels inside
        // the HWND region while allowing the upcoming frame to extend it.
        commitInputRegion(m_nativeInputRegion | next);
        m_inputRegionSettle.start();
    }
#endif
}

void DockWindow::commitInputRegion(const QRegion &nativeRegion) {
#ifdef Q_OS_WIN
    const WId window = internalWinId();
    if (!window || nativeRegion.isEmpty() ||
        (m_inputRegionWindow == window && m_nativeInputRegion == nativeRegion))
        return;
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region)
        return;
    for (const QRect &rect : nativeRegion) {
        HRGN part = CreateRectRgn(rect.left(), rect.top(), rect.x() + rect.width(), rect.y() + rect.height());
        if (!part || CombineRgn(region, region, part, RGN_OR) == ERROR) {
            if (part) DeleteObject(part);
            DeleteObject(region);
            return;
        }
        DeleteObject(part);
    }
    // Keep the Qt backing store unrestricted. The HWND region determines
    // cross-process hit testing once the composed layout settles.
    if (!SetWindowRgn(reinterpret_cast<HWND>(window), region, FALSE)) {
        DeleteObject(region);
        return;
    }
    m_nativeInputRegion = nativeRegion;
    m_inputRegionWindow = window;
#endif
}

void DockWindow::animate() {
    if (!isVisible())
        return;
    if (!m_tick.isActive()) {
        m_tick.start(qMax(qRound(ShellAppearance::number("dock.minimumTickMs")), qRound(1000. / qMax(ShellAppearance::number("dock.minimumRefreshHz"), m_screen ? m_screen->refreshRate() : ShellAppearance::number("dock.fallbackRefreshHz")))));
    }
}
bool DockWindow::updateMagnification(bool inside) {
    if (inside) {
        m_layoutPointer = m_position == 0 ? m_pointer.x() : m_pointer.y();
        m_layoutAnchorValid = true;
    }
    const qreal target = inside && m_magnification > 1 ? 1. : 0.;
    if (target != m_zoomTarget) {
        m_zoomStart = m_zoomLevel;
        m_zoomTarget = target;
        const qreal travel = qAbs(target - m_zoomStart) * m_base * (m_magnification - 1);
        m_zoomDurationMs = m_dragging ? kFishDragDurationMs
            : std::floor(1. + kFishSpeedMs * std::log1p(travel * .5));
        m_zoomClock.start();
    }
    if (!m_zoomClock.isValid())
        return false;
    const qreal progress = ShellMotion::enabled() ? m_zoomClock.elapsed() / m_zoomDurationMs : 1.;
    if (progress >= 1.) {
        m_zoomLevel = m_zoomTarget;
        m_zoomClock.invalidate();
        return false;
    }
    const qreal eased = .5 - .5 * qCos(M_PI * progress);
    m_zoomLevel = m_zoomStart + (m_zoomTarget - m_zoomStart) * eased;
    return true;
}

void DockWindow::resetMagnification() {
    m_zoomLevel = 0;
    m_zoomTarget = 0;
    m_zoomClock.invalidate();
}

void DockWindow::tick() {
    const bool motion = ShellMotion::enabled();
    const bool held = popupHoldsMagnification();
    const bool inside = QRectF(rect()).contains(m_pointer);
    bool unsettled = !held && updateMagnification(inside);
    if (m_itemTransition.isValid()) {
        const qreal progress = motion
            ? qMin(1., m_itemTransition.elapsed() / ShellAppearance::number("dock.itemTransitionMs")) : 1.;
        // The reference Dock moves neighboring tiles at a nearly constant speed.
        m_itemProgress = progress;
        if (progress < 1) {
            unsettled = true;
        } else {
            m_itemTransition.invalidate();
            m_retiringItems.clear();
        }
    }
    if (m_visibilityClock.isValid()) {
        const qreal progress = ShellMotion::enabled() && m_visibilityDurationMs > 0
            ? m_visibilityClock.elapsed() / m_visibilityDurationMs : 1.;
        if (progress < 1.) {
            const qreal eased = .5 - .5 * qCos(M_PI * progress);
            m_visible = m_visibilityStart + (m_visibilityTarget - m_visibilityStart) * eased;
            unsettled = true;
        } else {
            m_visibilityClock.invalidate();
            m_visible = m_visibilityTarget;
        }
    }
    const bool bounceEnabled = ShellMotion::enabled()
        && ShellPreferences::instance()->value("shell/dock/bounce", true).toBool();
    for (auto &item : m_items) {
        if (!item.launchBounce.isValid())
            continue;
        if (!bounceEnabled || item.launchBounce.elapsed() >= kLaunchBounceDurationMs)
            item.launchBounce.invalidate();
        else
            unsettled = true;
    }
    layoutItems();
    m_hovered = inside ? indexAt(m_pointer) : -1;
    updateTooltip();
    update();
    setProperty("dockAnimationTicks", property("dockAnimationTicks").toULongLong() + 1);
    setDesktopCaptureEnabled(m_visible > ShellAppearance::number("dock.captureVisibleThreshold"));
    if (!unsettled) {
        if (!inside && !held)
            m_layoutAnchorValid = false;
        m_tick.stop();
    }
}
void DockWindow::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const qreal fade = m_visible;
    p.save();
    p.setOpacity(fade);
    p.setPen(Qt::NoPen);
    p.setBrush(ShellAppearance::color("dock.separator", darkModeEnabled()));
    for (const auto& separator : m_separators) p.drawRect(separator);
    p.restore();
    for (const auto &item : std::as_const(m_retiringItems)) {
        const QRectF retiring = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
        p.setOpacity(fade * item.opacity * (1 - m_itemProgress));
        const auto icon = item.app.folder
            ? m_stack->previewIcon(item.app.target, item.dockIcon) : item.dockIcon;
        p.drawImage(retiring, ShellIcons::styled(icon, item.app.folder));
    }
    p.setOpacity(1);
    for (int i = 0; i < m_items.size(); ++i) {
        const auto &item = m_items[i];
        if (item.app.id == m_reorderId || item.app.id == m_draggedId)
            continue;
        p.save();
        p.setOpacity(fade * item.opacity);
        const bool stackOpen=item.app.folder&&m_stack->isOpen()&&m_stack->rootPath()==item.app.target;
        if (stackOpen) {
            label(p,item.rect,QStringLiteral("⌄"),qRound(item.rect.height()*ShellAppearance::number("dock.stack.openChevronRatio")),true,{},Qt::AlignCenter);
        } else {
            const auto icon=item.app.folder?m_stack->previewIcon(item.app.target,item.dockIcon):item.dockIcon;
            p.drawImage(item.rect,ShellIcons::styled(icon,item.app.folder));
        }
        if (item.window) {
            const qreal badge = qMax(ShellAppearance::number("dock.badgeMinimumSize"), item.rect.width() * ShellAppearance::number("dock.badgeSizeRatio"));
            QRectF r(item.rect.right() - badge, item.rect.bottom() - badge, badge, badge);
            p.setBrush(ShellAppearance::color("dock.badge", darkModeEnabled()));
            p.setPen(ShellAppearance::color("dock.badgeRim", darkModeEnabled()));
            p.drawRoundedRect(r, ShellAppearance::number("dock.badgeRadius"), ShellAppearance::number("dock.badgeRadius"));
            const qreal inset = ShellAppearance::number("dock.badgeGlyphInset");
            glyph(p, r.adjusted(inset, inset, -inset, -inset), "overview");
        }
        if (item.running && !item.window &&
            ShellPreferences::instance()->value("shell/dock/indicators", true).toBool()) {
            p.setPen(Qt::NoPen);
            p.setBrush(ShellAppearance::color("dock.indicator", darkModeEnabled()));
            const qreal indicatorInset = scaledMetric("dock.indicatorInset");
            const QPointF dot = m_position == 0
                ? QPointF(item.rect.center().x(), m_shelf.bottom() - indicatorInset)
                : QPointF(m_position == 1 ? m_shelf.left() + indicatorInset
                                          : m_shelf.right() - indicatorInset, item.rect.center().y());
            const qreal radius = qMax(.5 / devicePixelRatioF(), scaledMetric("dock.indicatorRadius"));
            p.drawEllipse(dot, radius, radius);
        }
        p.restore();
    }

}
QRect DockWindow::minimizeTarget(const QString &executable) const {
    if (!isVisible() || m_visible < ShellAppearance::number("dock.minimizeVisibleThreshold"))
        return {};
    if (!ShellPreferences::instance()->value("shell/dock/minimizeIntoApp", true).toBool()) {
        // New minimized windows enter the section immediately before Downloads.
        for (const auto &item : m_items)
            if (item.special && !item.window)
                return QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize());
    }
    for (const auto &item : m_items)
        if (!item.window && sameExe(item.app.target, executable))
            return QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize());
    return {};
}
void DockWindow::activateWindow(quintptr id, const QString &dockItemId) {
    const auto item = std::find_if(m_items.cbegin(), m_items.cend(),
                                   [&](const Item &candidate) { return candidate.app.id == dockItemId; });
    const QRect anchor = isVisible() && item != m_items.cend()
        ? QRect(mapToGlobal(item->rect.topLeft().toPoint()), item->rect.size().toSize()) : QRect();
    m_windows->activateFromDock(id, anchor, m_position);
}

void DockWindow::open(int index, bool fresh) {
    if (index < 0 || index >= m_items.size())
        return;
    const auto item = m_items[index];
    if (item.app.folder && !item.app.id.startsWith("builtin:")) {
        const bool anchorDismissed = m_stack->consumeAnchorDismissal();
        if (!fresh && anchorDismissed && m_stack->rootPath() == item.app.target) return;
        if (fresh) {
            m_stack->dismiss();
            m_apps->launch("builtin:finder", {item.app.target});
        } else if (m_stack->isOpen() && m_stack->rootPath() == item.app.target) {
            m_stack->dismiss();
        } else {
            m_stack->openFolder(item.app.target,folderStackAnchor(index),m_position);
        }
        updateTooltip(); updateAutoHide(); update();
        return;
    }
    if (item.window) {
        activateWindow(item.window, item.app.id);
        return;
    }
    if (item.app.id == "builtin:finder" && fresh) {
        m_action("finder:new");
        return;
    }
    if (item.app.id == "builtin:launchpad") {
        m_action(item.app.id.mid(8));
        return;
    }
    const auto windows = m_windows->forApplication(item.app.target);
    if (!fresh && !windows.isEmpty()) {
        const auto current = windows.first();
        if (current.active && ShellPreferences::instance()->value("shell/dock/click").toInt() == 1)
            m_windows->minimize(current.id);
        else
            activateWindow(current.id, item.app.id);
    } else if (item.app.id == "builtin:settings") {
        m_action("settings");
    } else if (m_apps->launch(item.app.id) && ShellMotion::enabled()
               && ShellPreferences::instance()->value("shell/dock/bounce", true).toBool()) {
        // Opening Finder can synchronously update the item list.
        const auto launched = std::find_if(m_items.begin(), m_items.end(),
            [&item](const Item &candidate) { return candidate.app.id == item.app.id; });
        if (launched != m_items.end()) {
            launched->launchBounce.start();
            animate();
        }
    }
}
void DockWindow::trackHover(QPointF local, QPointF global) {
    const QPointF movement = global - m_leavePoint;
    if (!m_hoverInputValid && m_layoutAnchorValid
        && qMax(qAbs(movement.x()), qAbs(movement.y())) <= 1 / devicePixelRatioF())
        return;
    m_pointer = local;
    m_hoverInputValid = true;
    m_hovered = indexAt(m_pointer);
    m_left.invalidate();
    animate();
    updateTooltip();
}
void DockWindow::mouseMoveEvent(QMouseEvent *event) {
    if (popupHoldsMagnification()) { event->accept(); return; }
    trackHover(event->position(), event->globalPosition());
    if (m_pressed >= 0 && (event->buttons() & Qt::LeftButton) && !m_dragging &&
        (event->position().toPoint() - m_press).manhattanLength() >
            QApplication::startDragDistance()) {
        if (m_pressed < m_items.size() && !m_items[m_pressed].special) {
            const auto &item = m_items[m_pressed];
            const QString draggedId = item.app.id;
            const bool canRemove = item.pinned;
            const qreal dpr = devicePixelRatioF();
            const int pixels = qMax(1, qRound(item.rect.width() * dpr));
            const auto icon = item.app.folder
                ? m_stack->previewIcon(item.app.target, item.dockIcon) : item.dockIcon;
            auto pixmap = QPixmap::fromImage(ShellIcons::styled(icon, item.app.folder)).scaled(
                pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            pixmap.setDevicePixelRatio(dpr);
            m_dragging = true;
            m_draggedId = draggedId;
            update();
            auto *drag = new QDrag(this);
            auto *mime = new QMimeData;
            mime->setData("application/x-macdows-dock", draggedId.toUtf8());
            if (!canRemove && !draggedId.startsWith("builtin:"))
                mime->setUrls({QUrl::fromLocalFile(draggedId)});
            drag->setMimeData(mime);
            drag->setPixmap(pixmap);
            const QPoint offset = (QPointF(m_press) - item.rect.topLeft()).toPoint();
            drag->setHotSpot(QPoint(qBound(0, offset.x(), qRound(pixmap.deviceIndependentSize().width())),
                                    qBound(0, offset.y(), qRound(pixmap.deviceIndependentSize().height()))));
            const QPointer<DockWindow> alive(this);
#ifdef Q_OS_WIN
            DockDragRelease release;
#endif
            const auto action = drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
            if (!alive)
                return;
            bool remove = false;
#ifdef Q_OS_WIN
            if (canRemove && action == Qt::IgnoreAction) {
                if (auto pixel = release.releasedAt();
                    pixel && ScreenToClient(reinterpret_cast<HWND>(winId()), &*pixel)) {
                    const qreal ratio = devicePixelRatioF();
                    remove = isDragRemovalPoint(QPointF(pixel->x / ratio, pixel->y / ratio));
                }
            }
#endif
            m_dragging = false;
            m_pressed = -1;
            finishDrag();
            if (remove)
                unpin(draggedId);
            m_draggedId.clear();
        }
    }
    event->accept();
}
void DockWindow::mousePressEvent(QMouseEvent *e) {
    m_pressed = indexAt(e->position());
    m_press = e->position().toPoint();
    if (m_tooltip) m_tooltip->hide();
    e->accept();
}
void DockWindow::mouseReleaseEvent(QMouseEvent *e) {
    if (m_dragging) {
        e->accept();
        return;
    }
    if ((e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) &&
        m_pressed == indexAt(e->position()))
        open(m_pressed,
             e->button() == Qt::MiddleButton || e->modifiers().testFlag(Qt::ControlModifier));
    m_pressed = -1;
    e->accept();
}
void DockWindow::leaveEvent(QEvent *) {
    // Windows can issue a leave when an animated tile moves out from under
    // an unmoved pointer. Wait for physical movement before releasing hover.
    const QPointF cursor = QCursor::pos();
    if (popupHoldsMagnification() || retainsHoverAt(mapFromGlobal(cursor)))
        return;
    m_leavePoint = cursor;
    m_hoverInputValid = false;
    if (m_tooltip) m_tooltip->hide();
    m_pointer = QPointF(-1000, -1000);
    m_hovered = -1;
    m_left.restart();
    animate();
}
void DockWindow::contextMenuEvent(QContextMenuEvent *event) {
    menu(indexAt(event->pos()), event->globalPos());
}
void DockWindow::menu(int index, const QPoint &position) {
    if (m_tooltip) m_tooltip->hide();
    if (m_stack) m_stack->dismiss();
    if (!m_menu) {
        m_menu = new LiquidGlassMenu(font(), this, LiquidGlassMenu::Presentation::Dock);
        connect(m_menu, &QMenu::aboutToHide, this, [this] { QTimer::singleShot(0, this, &DockWindow::updateAutoHide); });
    }
    m_menu->clear();
    auto action = [&](const QString &title, std::function<void()> call) {
        auto *a = m_menu->addAction(title);
        connect(a, &QAction::triggered, m_menu, std::move(call));
        return a;
    };
    if (index < 0 || index >= m_items.size()) {
        auto *prefs = ShellPreferences::instance();
        const bool hidden = prefs->value("shell/dock/autoHide").toBool();
        const bool zoom = prefs->value("shell/dock/magnificationEnabled").toBool()
            && prefs->value("shell/dock/magnification").toInt() > 100;
        action(hidden ? QStringLiteral("关闭隐藏") : QStringLiteral("启用隐藏"),
               [prefs, hidden] { prefs->setValue("shell/dock/autoHide", !hidden); });
        action(zoom ? QStringLiteral("关闭放大") : QStringLiteral("启用放大"), [prefs, zoom] {
            if (!zoom && prefs->value("shell/dock/magnification").toInt() <= 100)
                prefs->setValue("shell/dock/magnification", qRound(ShellAppearance::number("dock.defaultMagnificationPercent")));
            prefs->setValue("shell/dock/magnificationEnabled", !zoom);
        });
        auto addChoices = [this, prefs](const QString &title, const QString &key,
                                        const QStringList &labels, const QList<int> &values) {
            auto *submenu = new LiquidGlassMenu(font(), m_menu);
            submenu->setTitle(title);
            m_menu->addMenu(submenu);
            auto *group = new QActionGroup(submenu);
            const int selected = prefs->value(key).toInt();
            for (int i = 0; i < labels.size(); ++i) {
                auto *choice = submenu->addAction(labels[i]);
                group->addAction(choice);
                choice->setCheckable(true);
                const int value = values[i];
                choice->setChecked(value == selected);
                connect(choice, &QAction::triggered, submenu, [prefs, key, value] { prefs->setValue(key, value); });
            }
        };
        addChoices(QStringLiteral("置于屏幕上的位置"), "shell/dock/position",
                   {QStringLiteral("左侧"), QStringLiteral("底部"), QStringLiteral("右侧")}, {1, 0, 2});
        addChoices(QStringLiteral("最小化时使用"), "shell/dock/minimizeAnimation",
                   {QStringLiteral("神奇效果"), QStringLiteral("缩放效果")}, {DesktopWindowMotion::Genie, 0});
        m_menu->addSeparator();
        action(QStringLiteral("程序坞设置…"), [this] { m_action("settings:Desktop"); });
        const QPoint point = mapFromGlobal(position);
        const QPointF edge = m_position == 0 ? QPointF(point.x(), m_shelf.top())
            : QPointF(m_position == 1 ? m_shelf.right() : m_shelf.left(), point.y());
        popupMenu(QRect(mapToGlobal(edge.toPoint()), QSize(1, 1)));
        return;
    }
    const auto item = m_items[index];
    if (item.app.folder && !item.app.id.startsWith("builtin:")) {
        DockFolderStack::populatePreferences(m_menu, item.app.target, [this] { update(); });
        m_menu->addSeparator();
        auto* options = new LiquidGlassMenu(font(), m_menu);
        options->setTitle(QStringLiteral("选项")); m_menu->addMenu(options);
        auto* remove = options->addAction(QStringLiteral("从程序坞中移除"));
        remove->setEnabled(item.pinned);
        connect(remove, &QAction::triggered, options, [this, id = item.app.id] { unpin(id); });
        connect(options->addAction(QStringLiteral("在访达中显示")), &QAction::triggered,
                options, [this, id = item.app.id] { m_apps->reveal(id); });
        m_menu->addSeparator();
        action(QStringLiteral("打开“%1”").arg(item.app.name), [this, path=item.app.target] { m_apps->launch("builtin:finder", {path}); });
        popupMenu(QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize()));
        return;
    }
    if (item.app.id == "builtin:finder") {
        action(QStringLiteral("新建“访达”窗口"), [this] { m_action("finder:new"); });
        action(QStringLiteral("查找…"), [this] { m_action("search"); });
        m_menu->addSeparator();
        action(QStringLiteral("文稿"), [this] { m_action("location:documents"); });
        action(QStringLiteral("应用程序"), [this] { m_action("location:applications"); });
        action(QStringLiteral("个人"), [this] { m_action("location:home"); });
        m_menu->addSeparator();
        action(QStringLiteral("显示所有窗口"), [this, target = item.app.target] { m_action("overview:" + target); });
        popupMenu(QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize()));
        return;
    }
    if (item.app.id == "builtin:trash") {
        action(QStringLiteral("打开"), [this] { m_apps->launch("builtin:trash"); });
        m_menu->addSeparator();
        action(QStringLiteral("清倒废纸篓"), [this] { m_action("emptyTrash"); });
        popupMenu(QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize()));
        return;
    }
    if (item.window) {
        action(QStringLiteral("显示窗口"),
               [this, id = item.window, itemId = item.app.id] { activateWindow(id, itemId); });
        action(QStringLiteral("关闭窗口"),
               [this, id = item.window] { m_windows->closeWindow(id); });
        popupMenu(QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize()));
        return;
    }
    action(QStringLiteral("打开"), [this, id = item.app.id] {
        for (int i = 0; i < m_items.size(); ++i)
            if (m_items[i].app.id == id) {
                open(i);
                break;
            }
    });
    if (!item.app.id.startsWith("builtin:")) {
        action(QStringLiteral("打开新窗口"), [this, id = item.app.id] {
            for (int i = 0; i < m_items.size(); ++i)
                if (m_items[i].app.id == id) {
                    open(i, true);
                    break;
                }
        });
        auto *options = new LiquidGlassMenu(font(), m_menu);
        options->setTitle(QStringLiteral("选项"));
        m_menu->addMenu(options);
        auto *keep = options->addAction(QStringLiteral("在程序坞中保留"));
        keep->setCheckable(true);
        keep->setChecked(item.pinned);
        connect(keep, &QAction::triggered, options,
                [this, id = item.app.id](bool enabled) { enabled ? pin(id) : unpin(id); });
        auto *startup = options->addAction(QStringLiteral("登录时打开"));
        startup->setCheckable(true);
        startup->setChecked(m_apps->loginStartup(item.app.id));
        startup->setEnabled(!item.app.folder);
        connect(startup, &QAction::triggered, options,
                [this, id = item.app.id](bool enabled) { m_apps->setLoginStartup(id, enabled); });
        connect(options->addAction(QStringLiteral("在资源管理器中显示")), &QAction::triggered,
                options, [this, id = item.app.id] { m_apps->reveal(id); });
    }
    const auto windows = m_windows->forApplication(item.app.target);
    if (!windows.isEmpty()) {
        m_menu->addSeparator();
        for (const auto &w : windows)
            action(w.title, [this, id = w.id, itemId = item.app.id] { activateWindow(id, itemId); });
        m_menu->addSeparator();
        action(QStringLiteral("显示所有窗口"),
               [this, target = item.app.target] { m_action("overview:" + target); });
        action(QStringLiteral("隐藏"),
               [this, target = item.app.target] { m_windows->hideApplication(target); });
        action(QStringLiteral("隐藏其他"),
               [this, target = item.app.target] { m_windows->hideApplication(target, true); });
        action(QStringLiteral("显示全部"), [this] { m_windows->restoreHidden(); });
        const bool ownApplication = std::any_of(windows.cbegin(), windows.cend(), [](const auto &window) {
            return window.process == QCoreApplication::applicationPid();
        });
        action(ownApplication ? QStringLiteral("关闭应用窗口") : QStringLiteral("退出"), [this, windows] {
            for (const auto &w : windows)
                m_windows->closeWindow(w.id);
        });
        if (!ownApplication) {
            action(QStringLiteral("强制退出…"), [this, windows, name = item.app.name] {
                if (MacMessageDialog::confirm(
                        this, QStringLiteral("强制退出"),
                        QStringLiteral("强制退出 %1？未保存的更改可能丢失。").arg(name),
                        QStringLiteral("强制退出"), true))
                    m_windows->forceQuit(windows.first().id);
            });
        }
    }
    popupMenu(QRect(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize()));
}
void DockWindow::popupMenu(const QRect &anchor) {
    const int gap = qRound(ShellAppearance::number("dock.menuAnchorGap"));
    const auto facingEdge = m_position == 0 ? Qt::BottomEdge : m_position == 1 ? Qt::LeftEdge : Qt::RightEdge;
    m_menu->popupAdjacent(anchor, facingEdge, gap);
}
QString DockWindow::reorderBefore(QPointF position, const QString &draggedId) const {
    const auto from = std::find_if(m_items.cbegin(), m_items.cend(),
        [&](const Item &item) { return item.app.id == draggedId; });
    if (from == m_items.cend())
        return {};
    const qreal axis = m_position == 0 ? position.x() : position.y();
    for (const auto &item : m_items)
        if (item.group == from->group && item.pinned && !item.special
            && item.app.id != draggedId && axis < item.restCenter)
            return item.app.id;
    return {};
}
void DockWindow::updateReorderPreview(const QString &draggedId, const QString &beforeId) {
    if (m_reorderId == draggedId && m_reorderBefore == beforeId)
        return;
    m_reorderId = draggedId;
    m_reorderBefore = beforeId;
    if (!isVisible())
        return;
    if (ShellPreferences::instance()->motion()) {
        for (auto &item : m_items) {
            item.transitionOrigin = item.rect;
            item.transitionOpacity = item.opacity;
        }
        for (auto &item : m_retiringItems) {
            item.rect = interpolateRect(item.rect, collapsedTile(item.rect, m_position, item.app.folder), m_itemProgress);
            item.opacity *= 1 - m_itemProgress;
        }
        m_shelfOrigin = m_shelf;
        m_separatorOrigins = m_separators;
        m_itemProgress = 0;
        m_itemTransition.start();
    } else {
        layoutItems();
        update();
    }
}
void DockWindow::trackDrag(QPointF position, const QString &draggedId) {
    const auto moving = std::find_if(m_items.cbegin(), m_items.cend(), [&](const Item &item) {
        return item.app.id == draggedId && item.pinned && !item.special;
    });
    if (moving != m_items.cend())
        updateReorderPreview(draggedId, reorderBefore(position, draggedId));
    m_dropActive = true;
    m_pointer = position;
    m_hovered = indexAt(position);
    m_left.invalidate();
    setVisibilityTarget(1);
    animate();
}
void DockWindow::finishDrag() {
    updateReorderPreview({}, {});
    m_folderSpring.stop(); m_dropFolder.clear();
    m_dropActive = false;
    m_hoverInputValid = false;
    m_pointer = QPointF(-1000, -1000);
    m_hovered = -1;
    m_left.restart();
    animate();
}
QString DockWindow::documentTargetAt(QPointF position) const {
    const int index = indexAt(position);
    if (index < 0)
        return {};
    const auto &item = m_items[index];
    if (item.window || item.app.folder ||
        (item.app.id.startsWith("builtin:") && item.app.id != "builtin:finder"))
        return {};
    return item.app.id;
}
int DockWindow::pinInsertionIndex(QPointF position, const QStringList &excluded) const {
    auto order = pinned();
    order.removeIf([&](const QString &id) {
        return std::any_of(excluded.begin(), excluded.end(),
                           [&](const QString &other) { return sameExe(id, other); });
    });
    const qreal axis = m_position == 0 ? position.x() : position.y();
    for (const auto &item : m_items) {
        if (!item.pinned || item.special)
            continue;
        const auto found = std::find_if(order.begin(), order.end(), [&](const QString &id) {
            return sameExe(id, item.app.id);
        });
        const qreal center = m_position == 0 ? item.rect.center().x() : item.rect.center().y();
        if (found != order.end() && axis < center)
            return int(std::distance(order.begin(), found));
    }
    return order.size();
}
QString DockWindow::folderTargetAt(QPointF position) const {
    const int index=indexAt(position);
    return index>=0&&m_items[index].app.folder&&!m_items[index].app.id.startsWith("builtin:")
        ?m_items[index].app.target:QString{};
}
bool DockWindow::isDockDragOutside(const QDropEvent *event) const {
    return m_dragging && event->mimeData()->hasFormat("application/x-macdows-dock")
        && isDragRemovalPoint(event->position());
}
void DockWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (isDockDragOutside(e)) {
        e->ignore();
        return;
    }
    const auto urls = e->mimeData()->urls();
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action != Qt::IgnoreAction && (e->mimeData()->hasFormat("application/x-macdows-dock") ||
                                       std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) {
                                           return url.isLocalFile();
                                       }))) {
        trackDrag(e->position(), QString::fromUtf8(e->mimeData()->data("application/x-macdows-dock")));
        scheduleFolderSpring(e->position(),!e->mimeData()->hasFormat("application/x-macdows-dock"));
        e->setDropAction(action);
        e->accept();
    } else {
        e->ignore();
    }
}
void DockWindow::dragMoveEvent(QDragMoveEvent *e) {
    if (isDockDragOutside(e)) {
        finishDrag();
        e->ignore();
        return;
    }
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action == Qt::IgnoreAction) {
        finishDrag();
        e->ignore();
        return;
    }
    trackDrag(e->position(), QString::fromUtf8(e->mimeData()->data("application/x-macdows-dock")));
    scheduleFolderSpring(e->position(),!e->mimeData()->hasFormat("application/x-macdows-dock"));
    e->setDropAction(action);
    e->accept();
}
void DockWindow::dragLeaveEvent(QDragLeaveEvent *e) {
    finishDrag();
    e->accept();
}
void DockWindow::dropEvent(QDropEvent *e) {
    if (m_dropOperationPending || isDockDragOutside(e)) { e->ignore(); return; }
    const auto action = dockDropAction(e,folderTargetAt(e->position()));
    if (action == Qt::IgnoreAction) {
        finishDrag();
        e->ignore();
        return;
    }
    const QString folder=folderTargetAt(e->position());
    if (!folder.isEmpty()&&!e->mimeData()->hasFormat("application/x-macdows-dock")) {
        QStringList paths; for (const auto& url:e->mimeData()->urls()) paths.append(url.toLocalFile());
        const QPointer<DockWindow> guard(this); m_dropOperationPending=true; m_dropActive=true;
        const auto result=ShellFileOperations::transfer(paths,folder,action,winId());
        if (result.completed) { e->setDropAction(action); e->accept(); } else e->ignore();
        if (!guard) return;
        m_dropOperationPending=false; finishDrag();
        if (!result.error.isEmpty()) QToolTip::showText(QCursor::pos(),result.error,this);
        return;
    }
    // Freeze the actual drop target before a pin or launch changes the catalog,
    // recent list or Dock geometry. Drag-and-drop does not send mouse moves.
    const QString target = documentTargetAt(e->position());
    QStringList incoming, documents;
    if (e->mimeData()->hasFormat("application/x-macdows-dock")) {
        incoming.append(QString::fromUtf8(e->mimeData()->data("application/x-macdows-dock")));
    } else {
        for (const auto &url : e->mimeData()->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString source = QDir::cleanPath(url.toLocalFile());
            const QFileInfo file(source);
            if (!file.exists())
                continue;
            if (file.isDir() || QStringList{"exe", "lnk", "url", "appref-ms"}.contains(
                                    file.suffix(), Qt::CaseInsensitive))
                incoming.append(source);
            else if (!target.isEmpty())
                documents.append(source);
        }
    }
    QStringList pins;
    for (const auto &id : incoming) {
        const auto app = m_apps->application(id);
        if (!app.id.isEmpty() && std::none_of(pins.begin(), pins.end(), [&](const QString &other) {
                return sameExe(other, app.id);
            }))
            pins.append(app.id);
    }
    auto order = pinned();
    order.removeIf([&](const QString &id) {
        return std::any_of(pins.begin(), pins.end(),
                           [&](const QString &other) { return sameExe(id, other); });
    });
    int before = pinInsertionIndex(e->position(), pins);
    if (!m_reorderId.isEmpty() && pins.contains(m_reorderId)) {
        const QString beforeId = reorderBefore(e->position(), m_reorderId);
        const int index = order.indexOf(beforeId);
        before = index < 0 ? order.size() : index;
    }
    for (const auto &id : pins)
        order.insert(before++, id);
    finishDrag();
    if (!pins.isEmpty())
        ShellPreferences::instance()->setValue("shell/dock/pins", order);
    const bool launched = !documents.isEmpty() && m_apps->launch(target, documents);
    if (!pins.isEmpty() || launched) {
        e->setDropAction(action);
        e->accept();
    } else {
        e->ignore();
    }
}
void DockWindow::resizeEvent(QResizeEvent *e) {
    m_inputRegionSettle.stop();
    m_inputRegionWindow = 0;
    ShellSurface::resizeEvent(e);
    layoutItems();
}
bool DockWindow::dockContains(QPointF point, qreal slop) const {
    // Keep the resting strip interactive while the animated shelf moves at the edges.
    // Otherwise the window under a stationary pointer can alternate every few frames.
    return m_shelf.adjusted(-slop, -slop, slop, slop).contains(point)
        || m_restShelf.adjusted(-slop, -slop, slop, slop).contains(point)
        || indexAt(point) >= 0;
}
bool DockWindow::retainsHoverAt(QPointF point) const {
    const qreal nativePixel = 1 / devicePixelRatioF();
    return m_hoverInputValid && QRectF(rect()).contains(point)
        && qAbs(point.x() - m_pointer.x()) <= nativePixel
        && qAbs(point.y() - m_pointer.y()) <= nativePixel;
}
bool DockWindow::isDragRemovalPoint(QPointF point) const {
    const qreal distance = scaledMetric("dock.dragRemovalDistance");
    if (m_position == 1)
        return point.x() >= m_restShelf.right() + distance;
    if (m_position == 2)
        return point.x() <= m_restShelf.left() - distance;
    return point.y() <= m_restShelf.top() - distance;
}
bool DockWindow::edgeAt(QPointF point) const {
    if (!QRectF(rect()).contains(point))
        return false;
    const qreal depth = ShellAppearance::number("dock.edgeHitWidth");
    if (m_position == 0)
        return point.y() >= height() - depth && point.x() >= m_restShelf.left() && point.x() <= m_restShelf.right();
    return point.y() >= m_restShelf.top() && point.y() <= m_restShelf.bottom()
        && (m_position == 1 ? point.x() <= depth : point.x() >= width() - depth);
}
qreal DockWindow::autoHideTravel() const {
    return m_base + scaledMetric("dock.hideTravel");
}

void DockWindow::setVisibilityTarget(qreal target) {
    if (m_visibilityTarget == target)
        return;
    m_visibilityTarget = target;
    m_visibilityStart = m_visible;
    const qreal distance = qAbs(target - m_visibilityStart) * autoHideTravel();
    // The native Dock uses 60 ms per step of the logarithmic travel curve.
    m_visibilityDurationMs = std::floor(1. + std::log1p(distance * .5))
        * ShellAppearance::number("dock.autoHideSpeedMs");
    m_visibilityClock.restart();
}

void DockWindow::updateAutoHide() {
    const QPoint pos = mapFromGlobal(QCursor::pos());
    if (!popupHoldsMagnification() && m_layoutAnchorValid && !m_tick.isActive()
        && !m_dragging && !m_dropActive && !dockContains(pos) && QRectF(rect()).contains(m_pointer))
        leaveEvent(nullptr);
#ifdef Q_OS_WIN
    // A stationary pointer can outlive a tile passing beneath it. Clear hover
    // when it moves off the native region, where we no longer get mouse events.
    if (m_hoverInputValid && !m_dragging && !m_dropActive && !m_inputRegion.contains(pos)
        && !retainsHoverAt(pos))
        leaveEvent(nullptr);
#endif
    const bool holdOpen = !ShellPreferences::instance()->value("shell/dock/autoHide").toBool()
        || m_dropOperationPending || m_dragging || m_dropActive
        || popupHoldsMagnification();
    if (holdOpen) {
        setVisibilityTarget(1);
        m_left.invalidate();
    } else {
        const qreal slop = ShellAppearance::number("dock.autoHideHitSlop");
        if (edgeAt(pos) || dockContains(pos, slop)) {
            setVisibilityTarget(1);
            m_left.invalidate();
        } else {
            if (!m_left.isValid())
                m_left.start();
            if (m_left.elapsed() > ShellAppearance::number("dock.autoHideDelayMs"))
                setVisibilityTarget(0);
        }
    }
    if (m_visibilityClock.isValid())
        animate();
}
bool DockWindow::nativeEvent(const QByteArray &kind, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    auto *msg = static_cast<MSG *>(message);
    if (msg->message == WM_MOUSEMOVE && !m_dragging && !m_dropActive
        && !popupHoldsMagnification()) {
        const qreal ratio = devicePixelRatioF();
        const QPointF local(GET_X_LPARAM(msg->lParam) / ratio, GET_Y_LPARAM(msg->lParam) / ratio);
        if (!m_hoverInputValid && dockContains(local))
            trackHover(local, mapToGlobal(local));
    }
    if (msg->message == WM_NCHITTEST) {
        POINT pixel{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &pixel);
        const qreal dpr = devicePixelRatioF();
        const bool hit = m_inputRegion.contains(QPoint(qFloor(pixel.x / dpr), qFloor(pixel.y / dpr)));
        *result = hit ? HTCLIENT : HTTRANSPARENT;
        return true;
    }
#endif
    return ShellSurface::nativeEvent(kind, message, result);
}




void DockWindow::hideEvent(QHideEvent* event) {
    m_inputRegionSettle.stop();
    m_inputRegionWindow = 0;
    m_hoverInputValid = false;
    m_layoutAnchorValid = false;
    resetMagnification();
    m_itemTransition.invalidate();
    m_itemProgress = 1;
    m_retiringItems.clear();
    if (m_tooltip) m_tooltip->hide();
    if (m_stack) m_stack->dismiss();
    m_tick.stop();
    m_visibilityClock.invalidate();
    m_visible = m_visibilityTarget;
    m_left.invalidate();
    for (auto &item : m_items)
        item.launchBounce.invalidate();
    ShellSurface::hideEvent(event);
}

void DockWindow::updateTooltip() {
    if (!m_tooltip) return;
    if (!isVisible() || m_hovered < 0 || m_hovered >= m_items.size()
        || m_visible < ShellAppearance::number("dock.tooltipVisibleThreshold")
        || m_pressed >= 0 || m_dragging || m_dropActive || (m_menu && m_menu->isVisible()) || (m_stack && m_stack->isOpen())) {
        m_tooltip->hide();
        return;
    }
    const auto& item = m_items[m_hovered];
    auto textFont = font();
    textFont.setPixelSize(qRound(ShellAppearance::number("dock.tooltipFont")));
    const int inset = qRound(ShellAppearance::number("dock.tooltipScreenInset"));
    const QRect area = m_screen ? m_screen->availableGeometry() : screen()->availableGeometry();
    const int width = qMax(1, qMin(area.width() - 2 * inset, qMin(
        qRound(ShellAppearance::number("dock.tooltipMaximumWidth")),
        QFontMetrics(textFont).horizontalAdvance(item.app.name)
            + qRound(ShellAppearance::number("dock.tooltipTextPadding")))));
    const int height = qMax(qRound(ShellAppearance::number("dock.tooltipHeight")),
                            QFontMetrics(textFont).height() + qCeil(scaledMetric("dock.contentInset")));
    const int gap = qRound(ShellAppearance::number("dock.tooltipGap"));
    const QRect icon(mapToGlobal(item.rect.topLeft().toPoint()), item.rect.size().toSize());
    QPoint position = m_position == 0 ? QPoint(icon.center().x() - width / 2, icon.top() - height - gap)
        : QPoint(m_position == 1 ? icon.right() + gap : icon.left() - width - gap,
                 icon.center().y() - height / 2);
    position.setX(qBound(area.left() + inset, position.x(), qMax(area.left() + inset, area.right() - inset - width + 1)));
    position.setY(qBound(area.top() + inset, position.y(), qMax(area.top() + inset, area.bottom() - inset - height + 1)));
    m_tooltip->display(item.app.name, QRect(position, QSize(width, height)));
}

void DockWindow::scheduleFolderSpring(QPointF position,bool external) {
    const auto path=external?folderTargetAt(position):QString{};
    if (path==m_dropFolder) return;
    m_dropFolder=path; m_folderSpring.stop();
    if (!path.isEmpty() && !(m_stack->isOpen()&&m_stack->rootPath()==path)) m_folderSpring.start();
}

bool DockWindow::popupHoldsMagnification() const {
    return (m_menu && m_menu->isVisible()) || (m_stack && m_stack->isOpen());
}

QRect DockWindow::folderStackAnchor(int index) {
    if (index < 0 || index >= m_items.size()) return {};
    if (m_magnification > 1 && dockContains(m_pointer)) {
        m_layoutPointer = m_items[index].restCenter;
        m_layoutAnchorValid = true;
        m_zoomLevel = m_zoomTarget = 1;
        m_zoomClock.invalidate();
        layoutItems();
        update();
    }
    const auto bounds = m_items[index].rect;
    return QRect(mapToGlobal(bounds.topLeft().toPoint()), bounds.size().toSize());
}
