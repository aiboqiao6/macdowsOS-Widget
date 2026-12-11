#include "dockfolderstack.h"
#include "shell/search/applicationcatalog.h"
#include "shell/desktop/desktopinput.h"
#include "shell/shellappearance.h"
#include "shell/desktop/shellfileoperations.h"
#include "shell/shellmotion.h"
#include "shell/settings/shellpreferences.h"
#include "ui/menus/liquidglassmenu.h"
#include <QApplication>
#include <QWindow>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDir>
#include <QDirIterator>
#include <QDrag>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPromise>
#include <QScreen>
#include <QToolTip>
#include <QTextBoundaryFinder>
#include <QUrl>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>
#include <QSignalBlocker>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <utility>
#include <qt_windows.h>
#include <windowsx.h>
namespace {
constexpr qreal kGridCollapsedScale = 0.00001;
constexpr qreal kGridClosingOpacity = 0.2;
constexpr qreal kInitialStackExpansion = .055;
constexpr int kGridParallelScreenInset = 30;
constexpr int kFolderNavigationTravel = 26;
constexpr int kFanPreviewFadeLeadMs = 50;
constexpr int kFanPreviewFadeDurationMs = 100;
constexpr int kGridHoldMs = 500;
constexpr int kGridVelocitySamples = 5;
constexpr qreal kGridPanDistance = 10;
constexpr qreal kGridHoldMovement = 8;
constexpr qreal kGridRecentSeconds = 0.1;
constexpr qreal kGridMinimumVelocity = 20;
constexpr qreal kGridMomentumRetention = 0.998;
constexpr qreal kGridStretchRatio = 20;
constexpr qreal kGridSpringDecay = 10;
constexpr qreal kGridSpringVelocity = 0.31;
constexpr float kGridPressedBrightness = 0.4f;

qreal stackMetric(const char* key) { return ShellAppearance::number(key); }
int pixels(const char* key) { return qRound(stackMetric(key)); }
QString pathKey(const QString& path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded(); }
QString snapshotKey(const QString& path, DockFolderStack::Sort sort) {
    return pathKey(path) + u'\n' + QString::number(int(sort));
}
QString escapedMenuText(QString name) { return name.replace('&', QStringLiteral("&&")); }
QRect withinScreen(QSize size, QPoint position, const QRect& screen) {
    size = size.boundedTo(screen.size());
    position.setX(qBound(screen.left(), position.x(), screen.right() - size.width() + 1));
    position.setY(qBound(screen.top(), position.y(), screen.bottom() - size.height() + 1));
    return QRect(position, size);
}
}
DockFolderStack::Preferences DockFolderStack::preferences(const QString& path) {
    const auto values = ShellPreferences::instance()->value("shell/dock/folders").toMap().value(pathKey(path)).toMap();
    Preferences result;
    result.view = View(qBound(0, values.value("view", int(result.view)).toInt(), 3));
    result.sort = Sort(qBound(0, values.value("sort", int(result.sort)).toInt(), 4));
    result.folderIcon = values.value("folderIcon", false).toBool();
    return result;
}
bool DockFolderStack::savePreferences(const QString& path, Preferences value) {
    auto folders = ShellPreferences::instance()->value("shell/dock/folders").toMap();
    folders.insert(pathKey(path), QVariantMap{{"view", int(value.view)}, {"sort", int(value.sort)}, {"folderIcon", value.folderIcon}});
    return ShellPreferences::instance()->setValue("shell/dock/folders", folders);
}
void DockFolderStack::populatePreferences(LiquidGlassMenu* menu, const QString& path,
                                          const std::function<void()>& changed) {
    const auto current = preferences(path);
    const auto heading = [menu](const QString& title) { menu->addAction(title)->setEnabled(false); };
    const auto choice = [menu, path, changed](const QString& title, bool checked,
                                             const std::function<void(Preferences&)>& modify) {
        auto* action = menu->addAction(title);
        action->setCheckable(true); action->setChecked(checked);
        QObject::connect(action, &QAction::triggered, menu, [menu = QPointer<LiquidGlassMenu>(menu), path, changed, modify] {
            // QMenu is still dispatching its action. Change Dock geometry only afterwards.
            if (!menu) return;
            QTimer::singleShot(0, menu, [path, changed, modify] {
                auto value = preferences(path); modify(value);
                if (savePreferences(path, value) && changed) changed();
            });
        });
        return action;
    };
    heading(QStringLiteral("排序方式"));
    const QStringList sorts{QStringLiteral("名称"), QStringLiteral("添加日期"), QStringLiteral("修改日期"), QStringLiteral("创建日期"), QStringLiteral("种类")};
    for (int i = 0; i < sorts.size(); ++i) {
        auto* action = choice(sorts[i], int(current.sort) == i, [i](Preferences& p) { p.sort = Sort(i); });
        if (i == int(Sort::Added)) action->setToolTip(QStringLiteral("此文件系统未提供目录添加时间时，按创建时间排列。"));
    }
    menu->addSeparator(); heading(QStringLiteral("显示为"));
    choice(QStringLiteral("文件夹"), current.folderIcon, [](Preferences& p) { p.folderIcon = true; });
    choice(QStringLiteral("叠放"), !current.folderIcon, [](Preferences& p) { p.folderIcon = false; });
    menu->addSeparator(); heading(QStringLiteral("显示内容为"));
    for (const auto& view : {View::Fan, View::Grid, View::List, View::Automatic}) {
        const QString title = view == View::Fan ? QStringLiteral("扇状") : view == View::Grid ? QStringLiteral("网格")
            : view == View::List ? QStringLiteral("列表") : QStringLiteral("自动");
        choice(title, current.view == view, [view](Preferences& p) { p.view = view; });
    }
}
DockFolderStack::DockFolderStack(ApplicationCatalog* applications, QWidget* owner)
    : ShellSurface("desktopDockFolderStack", true), m_apps(applications), m_owner(owner) {
    setParent(owner, windowFlags());
    setDismissOnOutside(true);
    setAcceptDrops(true);
    setProperty("windowTransitionsExcluded", true);
    enableShapeInput();
    m_presentation.setStartValue(0.);
    m_presentation.setEndValue(1.);
    connect(&m_presentation, &QVariantAnimation::valueChanged, this, [this] {
        const qreal motionTime = qMin(1., qreal(m_presentation.currentTime()) / m_presentationMotionMs);
        const qreal progress = m_presentationCurve.valueForProgress(motionTime);
        const qreal target = m_open ? 1 : 0;
        m_expansion = m_expansionStart + progress * (target - m_expansionStart);
        if (m_view == View::Grid) {
            const qreal opacity = m_open ? 1. : kGridClosingOpacity;
            setGlassPresentationOpacity(float(m_gridOpacityStart + progress * (opacity - m_gridOpacityStart)));
        }
        updatePresentation();
    });
    connect(&m_presentation, &QVariantAnimation::finished, this, [this] {
        setPresentationAntialiasingBypassed(false);
        m_gridAnimationInk = {};
        if (!m_open)
            hide();
        else if (!presentDeferredSnapshot())
            buildHits();
    });
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (!m_open || !hasCompleteFrame())
            return;
        if (std::exchange(m_openPendingFrame, false))
            animatePresentation(true);
        if (m_waitingForNavigation && !m_loading) {
            m_waitingForNavigation = false;
            buildHits();
            m_navigation.start();
        }
    });
    m_navigation.setStartValue(0.);
    m_navigation.setEndValue(1.);
    m_navigation.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_navigation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_navigationProgress = value.toReal();
        updatePresentation();
    });
    connect(&m_navigation, &QVariantAnimation::finished, this, [this] {
        clearNavigation();
        if (m_open && !presentDeferredSnapshot())
            arrange();
    });
    m_images.setMaxCost(pixels("dock.stack.imageCacheCount"));
    m_previews.setMaxCost(pixels("dock.stack.previewCacheCount"));
    m_previewCancel=std::make_shared<std::atomic_bool>(false);
    m_previewDelay.setSingleShot(true); m_previewDelay.setInterval(pixels("dock.stack.reloadDelayMs"));
    connect(&m_previewFiles, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        invalidateSnapshot(path);
        if (m_open && path == m_path)
            m_reloadDelay.start();
        m_changedPreviews.insert(path);
        m_previewDelay.start();
    });
    connect(&m_previewDelay,&QTimer::timeout,this,[this] {
        const auto paths = std::exchange(m_changedPreviews, {});
        for (const auto& path : paths)
            queuePreview(path);
    });
    connect(&m_previewWorker, &QFutureWatcherBase::resultReadyAt, this, [this](int index) {
        if (index != 0)
            return;
        const auto result = m_previewWorker.resultAt(index);
        if (result.snapshot.error.isEmpty() && m_previewBases.contains(result.path)
            && result.revision == m_previewRevisions.value(result.path))
            m_snapshots.insert(result.key, new Snapshot(result.snapshot));
    });
    connect(&m_previewWorker,&QFutureWatcherBase::finished,this,[this] {
        m_previewBusy=false;
        const auto result = m_previewWorker.resultAt(1);
        m_previewPending.remove(result.key);
        if (m_previewBases.contains(result.path)) {
            if (result.revision == m_previewRevisions.value(result.path)) {
                if (result.snapshot.error.isEmpty())
                    m_snapshots.insert(result.key, new Snapshot(result.snapshot));
                m_previews.insert(result.key, new Preview(result));
            } else {
                queuePreview(result.path);
            }
        }
        if (visualChanged) visualChanged();
        startNextPreview();
    });
    m_reloadDelay.setSingleShot(true);
    m_reloadDelay.setInterval(pixels("dock.stack.reloadDelayMs"));
    connect(&m_reloadDelay, &QTimer::timeout, this, [this] { if (isOpen()) reload(); });
    connect(&m_files, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        invalidateSnapshot(path);
        if (m_open)
            m_reloadDelay.start();
    });
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        m_scanBusy=false;
        const auto snapshot = m_scan.result();
        if (snapshot.generation != m_generation || !m_open) return;
        if (snapshot.error.isEmpty())
            m_snapshots.insert(snapshotKey(m_path, m_preferences.sort), new Snapshot(snapshot));
        // Keep the current geometry and ink until the active transition lands.
        if (!m_loading && (m_openPendingFrame || m_presentation.state() != QAbstractAnimation::Stopped
                           || m_navigation.state() != QAbstractAnimation::Stopped))
            m_deferredSnapshot = snapshot;
        else
            presentSnapshot(snapshot);
    });
    connect(&m_imageWorker, &QFutureWatcherBase::finished, this, [this] {
        m_imageBusy=false;
        const auto result = m_imageWorker.result();
        if (result.generation == m_generation) {
            for (const auto& image : result.images) m_images.insert(image.first, new QImage(image.second));
            if (m_presentation.state() != QAbstractAnimation::Running)
                m_gridAnimationInk = {};
            update();
        }
        if (isVisible()) requestImages();
    });
    m_gridHold.setSingleShot(true);
    m_gridHold.setTimerType(Qt::PreciseTimer);
    m_gridHold.setInterval(kGridHoldMs);
    connect(&m_gridHold, &QTimer::timeout, this, [this] {
        if (m_gridTouch != GridTouch::Pressed)
            return;
        m_gridTouch = GridTouch::Held;
        const int entry = std::exchange(m_gridTouchEntry, -1);
        update();
        if (entry >= 0)
            startEntryDrag(entry);
    });
    m_gridMotion.setTimerType(Qt::PreciseTimer);
    connect(&m_gridMotion, &QTimer::timeout, this, &DockFolderStack::advanceGridMotion);
    m_springOpen.setSingleShot(true);
    m_springOpen.setInterval(pixels("dock.stack.springOpenMs"));
    connect(&m_springOpen, &QTimer::timeout, this, [this] {
        if (m_dropEntry >= 0 && m_dropEntry < m_entries.size() && m_entries[m_dropEntry].directory)
            navigate(m_entries[m_dropEntry].path);
    });
}
DockFolderStack::~DockFolderStack() {
    if (m_cancel) m_cancel->store(true);
    if (m_previewCancel) m_previewCancel->store(true);
}
bool DockFolderStack::isOpen() const {
    return m_open || (m_list && m_list->isVisible());
}
bool DockFolderStack::showsExpandedTile(const QString& path) const {
    return m_open && isVisible() && pathKey(m_root) == pathKey(path);
}
void DockFolderStack::openFolder(const QString& path, const QRect& anchor, int position, bool forDrop) {
    const auto root = QDir::cleanPath(path);
    if (!forDrop && !m_dropBrowsing && !m_open && !m_loading && isVisible()
        && pathKey(root) == pathKey(m_root) && m_anchor.intersects(anchor) && m_dockPosition == position) {
        m_open = true;
        if (visualChanged)
            visualChanged();
        animatePresentation(true);
        if (!m_history.isEmpty()) {
            m_history.resize(1);
            beginNavigation(root, false);
        } else if (!m_snapshots.contains(snapshotKey(m_root, m_preferences.sort))) {
            reload();
        }
        return;
    }
    closeStack(false);
    m_open = true;
    m_dropBrowsing=forDrop;
    m_root = root; m_path = m_root; m_anchor = anchor; m_dockPosition = position;
    m_history.clear(); m_wheelRemainder=0; m_preferences = preferences(m_root);
    m_view = !forDrop&&m_preferences.view==View::List?View::List:View::Grid;
    setAccessibleName(QFileInfo(path).fileName());
    if (m_view == View::List) { showList(); return; }
    m_entries.clear(); m_error.clear(); m_loading = true;
    m_scrollOffset = 0;
    reload(true);
}
void DockFolderStack::closeStack(bool animate) {
    if (!isOpen() && animate)
        return;
    const bool wasExpanded = m_open && isVisible();
    stopGridGesture();
    m_open = false;
    m_openPendingFrame = false;
    if (wasExpanded && visualChanged)
        visualChanged();
    m_typeAhead.clear();
    m_typeAheadClock.invalidate();
    if (m_list) { m_list->hide(); m_list->deleteLater(); m_list=nullptr; }
    if (m_context) m_context->hide();
    ++m_generation;
    if (m_cancel) m_cancel->store(true);
    m_deferredSnapshot.reset();
    m_springOpen.stop(); m_reloadDelay.stop();
    if (animate && !m_dropBrowsing && isVisible()) {
        animatePresentation(false);
    } else {
        m_presentation.stop();
        hide();
    }
}

qreal DockFolderStack::fanIconOpacity() const {
    if (m_presentation.state() != QAbstractAnimation::Running)
        return 1.;
    const int time = m_presentation.currentTime();
    if (m_presentationOpening) {
        const qreal progress = m_presentationCurve.valueForProgress(qMin(1., qreal(time) / m_presentationMotionMs));
        return m_fanOpacityStart + (1 - m_fanOpacityStart) * progress;
    }
    return m_fanOpacityStart * (1 - qBound(0., (time - m_fanFadeStartMs) / m_fanFadeDurationMs, 1.));
}

void DockFolderStack::animatePresentation(bool opening) {
    m_fanOpacityStart = m_view == View::Fan ? fanIconOpacity() : 1.;
    m_presentationOpening = opening;
    m_presentation.stop();
    const char* duration = m_view == View::Fan
        ? (opening ? "dock.stack.fanOpenMs" : "dock.stack.fanCloseMs")
        : (opening ? "dock.stack.gridOpenMs" : "dock.stack.gridCloseMs");
    const qreal target = opening ? 1 : 0;
    const int time = ShellMotion::duration(duration, qAbs(target - m_expansion));
    setPresentationAntialiasingBypassed(time > 0);
    if (!time) {
        m_expansion = target;
        if (opening) {
            setGlassPresentationOpacity(1.f);
            updatePresentation();
        } else {
            hide();
        }
        return;
    }
    m_expansionStart = m_expansion;
    m_gridOpacityStart = glassPresentationOpacity();
    m_presentationMotionMs = time;
    m_presentationCurve = ShellMotion::curve(m_view == View::Fan ? "dockFan" : "dockGrid");
    int totalTime = time;
    if (m_view == View::Fan && !opening) {
        m_fanPreviewPaths.clear();
        if (!m_preferences.folderIcon) {
            const auto key = snapshotKey(m_root, m_preferences.sort);
            if (const auto* preview = m_previews.object(key))
                m_fanPreviewPaths = preview->entryPaths;
        }
        if (!m_fanPreviewPaths.isEmpty()) {
            m_fanFadeStartMs = qMax(0, time - kFanPreviewFadeLeadMs);
            m_fanFadeDurationMs = kFanPreviewFadeDurationMs;
            const auto visibleEnd = m_entries.cbegin() + qMin(m_rows, m_entries.size());
            const bool hasFadingIcons = std::any_of(m_entries.cbegin(), visibleEnd, [this](const Entry& entry) {
                return !m_fanPreviewPaths.contains(entry.path);
            });
            if (hasFadingIcons)
                totalTime = qMax(time, qCeil(m_fanFadeStartMs + m_fanFadeDurationMs));
        } else {
            m_fanFadeStartMs = time / 3.;
            m_fanFadeDurationMs = time - m_fanFadeStartMs;
        }
    }
    {
        // Changing the duration can recalculate the value at the previous playhead.
        const QSignalBlocker configuring(&m_presentation);
        m_presentation.setDuration(totalTime);
        m_presentation.setCurrentTime(0);
    }
    m_presentation.start();
}

QTransform DockFolderStack::gridPresentation() const {
    const QPointF origin = mapFromGlobal(QRectF(m_anchor).center());
    const qreal scale = kGridCollapsedScale + (1 - kGridCollapsedScale) * m_expansion;
    QTransform transform;
    transform.translate(origin.x(), origin.y());
    transform.scale(scale, scale);
    transform.translate(-origin.x(), -origin.y());
    if (m_navigationProgress < 1 && !m_outgoingPanel.isEmpty() && !m_panel.isEmpty()) {
        const QRectF source = m_outgoingPanel.translated(-geometry().topLeft());
        const qreal progress = m_navigationProgress;
        const QPointF topLeft = source.topLeft() + (m_panel.topLeft() - source.topLeft()) * progress;
        const QSizeF size = source.size() + (m_panel.size() - source.size()) * progress;
        QTransform morph;
        morph.translate(topLeft.x(), topLeft.y());
        morph.scale(size.width() / m_panel.width(), size.height() / m_panel.height());
        morph.translate(-m_panel.left(), -m_panel.top());
        transform = morph * transform;
    }
    return transform;
}

QTransform DockFolderStack::fanPresentation(int index) const {
    if (m_expansion >= 1)
        return fanTransform(index);
    const QRectF icon = imageRect(index);
    const auto center = icon.center();
    const qreal anchorExtent = qMin(m_anchor.width(), m_anchor.height());
    const qreal sourceScale = qBound(stackMetric("dock.stack.transitionMinimumScale"),
                                    anchorExtent / qMax(icon.width(), icon.height()), 1.);
    const qreal radius = stackMetric("dock.stack.fanArcRadius");
    const qreal angle = fanArcAngle(index) * m_expansion;
    const qreal baseline = imageRect(0).center().y() + stackMetric("dock.stack.fanStep") / 2;
    const QPointF spread(m_fanBaseX + m_fanBendScale * radius * (1 - qCos(angle)),
                         baseline - radius * qSin(angle));
    const qreal scale = sourceScale + (1 - sourceScale) * m_expansion;
    QTransform transform;
    transform.translate(spread.x(), spread.y());
    transform.rotate(fanAngle(index) * m_expansion);
    transform.scale(scale, scale);
    transform.translate(-center.x(), -center.y());
    return transform;
}
QTransform DockFolderStack::fanLabelPresentation(int index) const {
    auto transform = fanPresentation(index);
    const auto center = fanLabelRect(index).center();
    transform.translate(center.x(), center.y());
    transform.scale(m_expansion, m_expansion);
    transform.translate(-center.x(), -center.y());
    return transform;
}

void DockFolderStack::invalidateSnapshot(const QString& path) {
    ++m_previewRevisions[path];
    for (int i = int(Sort::Name); i <= int(Sort::Kind); ++i) {
        const QString key = snapshotKey(path, Sort(i));
        m_snapshots.remove(key);
        m_previews.remove(key);
    }
}

void DockFolderStack::presentSnapshot(const Snapshot& snapshot) {
    m_loading = false;
    m_entries = snapshot.entries;
    m_error = snapshot.error;
    m_limited = snapshot.limited;
    m_gridAnimationInk = {};
    m_selected = -1;
    if (m_waitingForNavigation)
        m_navigationProgress = 0;
    m_view = m_dropBrowsing || !m_history.isEmpty() ? View::Grid : m_preferences.view;
    if (m_view == View::Automatic)
        m_view = m_dockPosition == 0 && m_entries.size() <= pixels("dock.stack.fanCapacity")
            ? View::Fan : View::Grid;
    if (m_dockPosition != 0 && m_view == View::Fan)
        m_view = View::Grid;
    if (m_view == View::List) {
        clearNavigation();
        showList();
        return;
    }
    if (!isVisible()) {
        m_openPendingFrame = !m_dropBrowsing && ShellMotion::duration(
            m_view == View::Fan ? "dock.stack.fanOpenMs" : "dock.stack.gridOpenMs") > 0;
        // Compose a frame at the tile while the window and glass initialize.
        // Start the clock on its swap so the compositor never gets a blank lead frame.
        m_expansion = m_openPendingFrame ? kInitialStackExpansion : 1.;
        setPresentationAntialiasingBypassed(m_openPendingFrame);
        setGlassPresentationOpacity(m_view == View::Fan ? 1.f : float(m_expansion));
    }
    arrange();
    requestImages();
    if (m_openPendingFrame) {
        const auto generation = m_generation;
        QTimer::singleShot(65, this, [this, generation] {
            if (m_open && generation == m_generation && std::exchange(m_openPendingFrame, false))
                animatePresentation(true);
        });
    }
}

bool DockFolderStack::presentDeferredSnapshot() {
    if (!m_deferredSnapshot || m_presentation.state() != QAbstractAnimation::Stopped
        || m_navigation.state() != QAbstractAnimation::Stopped)
        return false;
    const auto snapshot = std::exchange(m_deferredSnapshot, std::nullopt);
    if (snapshot->generation != m_generation)
        return false;
    presentSnapshot(*snapshot);
    return true;
}

void DockFolderStack::reload(bool useCached) {
    stopGridGesture();
    ++m_generation;
    if (m_cancel) m_cancel->store(true);
    m_deferredSnapshot.reset();
    m_loading = m_loading || useCached;
    m_pressedEntry = -1;
    m_keyboard = -1;
    if (m_loading) {
        m_hits.clear();
        m_error.clear();
    }
    m_typeAhead.clear();
    m_typeAheadClock.invalidate();
    m_preferences = preferences(m_root);
    const bool previewWatched = m_previewFiles.directories().contains(m_path);
    const auto currentWatches = m_files.directories();
    const bool watched = previewWatched || currentWatches.contains(m_path);
    const QStringList wantedWatches = previewWatched ? QStringList{} : QStringList{m_path};
    if (currentWatches != wantedWatches) {
        if (!currentWatches.isEmpty())
            m_files.removePaths(currentWatches);
        if (!wantedWatches.isEmpty())
            m_files.addPath(m_path);
    }
    if (useCached && watched) {
        if (const auto* cached = m_snapshots.object(snapshotKey(m_path, m_preferences.sort))) {
            // Image loading belongs to this presentation even when enumeration was prefetched.
            m_cancel = std::make_shared<std::atomic_bool>(false);
            presentSnapshot(*cached);
            return;
        }
    }
    // Rebind the watcher to the current request. A slow, canceled directory
    // must not hold up another folder opened in the meantime.
    startScan();
}
void DockFolderStack::startScan() {
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const auto path = m_path; const auto sort = m_preferences.sort;
    const auto cancel = m_cancel; const auto generation = m_generation;
    m_scanBusy=true;
    m_scan.setFuture(QtConcurrent::run([path, sort, cancel, generation] {
        return readDirectory(path, sort, cancel, generation);
    }));
    update();
}
DockFolderStack::Snapshot DockFolderStack::readDirectory(const QString& path, Sort sort,
    const std::shared_ptr<std::atomic_bool>& cancel, quint64 generation) {
    Snapshot result; result.generation = generation;
    if (cancel->load())
        return result;
    const QFileInfo directory(path);
    if (!directory.exists() || !directory.isDir() || !directory.isReadable()) {
        result.error = QStringLiteral("无法读取此文件夹"); return result;
    }
    QDirIterator iterator(path, QDir::AllEntries | QDir::NoDotAndDotDot);
    QElapsedTimer elapsed; elapsed.start();
    const int maximum = pixels("dock.stack.maximumEntries"), deadline = pixels("dock.stack.scanBudgetMs");
    const bool sortsByCreation = sort == Sort::Added || sort == Sort::Created;
    while (!cancel->load() && iterator.hasNext()) {
        if (result.entries.size() >= maximum || elapsed.elapsed() >= deadline) { result.limited = true; break; }
        iterator.next(); const auto file = iterator.fileInfo();
        result.entries.append({file.absoluteFilePath(), file.fileName(),
                               sort == Sort::Kind ? file.suffix().toCaseFolded() : QString{},
                               file.lastModified(), sortsByCreation ? file.birthTime() : QDateTime{}, file.isDir()});
    }
    if (cancel->load())
        return result;
    QCollator collator; collator.setNumericMode(true); collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(result.entries.begin(), result.entries.end(), [&](const Entry& a, const Entry& b) {
        if (sort == Sort::Modified && a.modified != b.modified) return a.modified > b.modified;
        // Windows does not have Finder's directory-local date-added metadata.
        if ((sort == Sort::Added || sort == Sort::Created) && a.created != b.created) return a.created > b.created;
        if (sort == Sort::Kind) {
            if (a.directory != b.directory) return a.directory;
            if (a.kind != b.kind) return collator.compare(a.kind, b.kind) < 0;
        }
        const int order = collator.compare(a.name, b.name);
        return order ? order < 0 : a.path < b.path;
    });
    return result;
}
void DockFolderStack::arrange() {
    auto* target = QGuiApplication::screenAt(m_anchor.center());
    if (!target) target = screen();
    const QRect workArea = target->availableGeometry();
    const bool horizontal = m_dockPosition == 0;
    const int screenInset = pixels("dock.stack.screenInset");
    // The native grid clamps its centered frame along the Dock axis.
    const int parallelInset = m_view == View::Grid ? kGridParallelScreenInset : screenInset;
    const int insetX = qMin(horizontal ? parallelInset : screenInset,
                            qMax(0, (workArea.width() - 1) / 2));
    const int insetY = qMin(horizontal ? screenInset : parallelInset,
                            qMax(0, (workArea.height() - 1) / 2));
    const QRect area = workArea.adjusted(insetX, insetY, -insetX, -insetY);
    const auto *preferences = ShellPreferences::instance();
    const int gap = m_view == View::Grid
        ? (preferences->value("shell/dock/magnificationEnabled").toBool() ? 5 : 11)
        : pixels("dock.stack.anchorGap");
    const qreal border = stackMetric("dock.stack.borderInset");
    const qreal margin = stackMetric("dock.stack.margin");
    QFont nameFont = font();
    nameFont.setPixelSize(pixels("dock.stack.font"));
    m_nameHeight = qMax(stackMetric("dock.stack.nameHeight"), qreal(QFontMetrics(nameFont).height()));
    const qreal belowIcon = stackMetric("dock.stack.nameGap") + m_nameHeight;
    const qreal iconTop = stackMetric("dock.stack.iconTop");
    QFont titleFont = font();
    titleFont.setPixelSize(pixels("dock.stack.titleFont"));

    const qreal header = qMax(stackMetric("dock.stack.headerHeight"),
                              QFontMetrics(titleFont).height() + margin);
    const qreal footer = m_limited ? qMax(stackMetric("dock.stack.footerHeight"),
                                         QFontMetrics(nameFont).height() + margin) : margin;
    const int heightBeforeAnchor = m_anchor.top() - area.top() - gap;
    const int widthBesideAnchor = m_dockPosition == 1
        ? area.right() - m_anchor.right() - gap : m_anchor.left() - area.left() - gap;
    const int availableHeight = horizontal && heightBeforeAnchor >= header + footer + belowIcon
        ? qMin(area.height(), heightBeforeAnchor) : area.height();
    const int availableWidth = !horizontal && widthBesideAnchor >= 2 * margin + belowIcon
        ? qMin(area.width(), widthBesideAnchor) : area.width();
    const int fanCount = qMin(m_entries.size(), pixels("dock.stack.fanCapacity"));
    const qreal fanStep = stackMetric("dock.stack.fanStep");
    const qreal fanSize = stackMetric("dock.stack.fanIconSize");
    const qreal fanRadius = stackMetric("dock.stack.fanArcRadius");
    const qreal angle = fanArcAngle(fanCount);
    const qreal fanGuard = margin + fanSize * (qCos(angle) + qSin(angle)) / 2;
    if (m_view == View::Fan && (availableWidth < 2 * fanGuard
        || heightBeforeAnchor < 2 * margin + stackMetric("dock.stack.fanIconSize") + stackMetric("dock.stack.fanStep"))) {
        m_view = View::Grid;
        arrange();
        return;
    }
    const qreal pointerDepth = m_view == View::Fan ? 0 : stackMetric("dock.stack.pointerDepth");
    QSize size;
    if (m_view == View::Fan) {
        const qreal maximumWidth = qMin(qreal(availableWidth), stackMetric("dock.stack.fanWidth"));
        const qreal rotationPadding = maximumWidth * qSin(angle);
        const qreal fixedHeight = 2 * margin + fanSize + rotationPadding;
        const int fitting = qMax(1, qFloor((availableHeight - fixedHeight) / fanStep));
        m_rows = qMax(0, qMin(fanCount, fitting));
        m_columns = 1;
        const QFontMetricsF labelMetrics(nameFont);
        qreal labelWidth = labelMetrics.horizontalAdvance(fanFooterText());
        for (int index = 0; index < m_rows; ++index)
            labelWidth = qMax(labelWidth, labelMetrics.horizontalAdvance(m_entries[index].name));
        const qreal bend = fanRadius * (1 - qCos(fanArcAngle(m_rows)));
        const qreal labelSpace = labelWidth + 2 * stackMetric("dock.stack.fanLabelPadding") + stackMetric("dock.stack.fanLabelGap");
        const qreal width = 2 * fanGuard + labelSpace + bend;
        size = QSize(qCeil(qMin(width, maximumWidth)), qCeil(fixedHeight + m_rows * fanStep));
    } else {
        const int count = qMax(1, int(m_entries.size()));
        const qreal extraWidth = 2 * (margin + border) + (horizontal ? 0 : pointerDepth);
        const qreal extraHeight = header + footer + 2 * border + (horizontal ? pointerDepth : 0);
        const qreal contentWidth = qMax(1., availableWidth - extraWidth);
        const qreal contentHeight = qMax(1., availableHeight - extraHeight);
        const qreal cellWidth = qMin(contentWidth, stackMetric("dock.stack.cellWidth"));
        const qreal cellHeight = qMin(contentHeight, qMax(stackMetric("dock.stack.cellHeight"),
                                     iconTop + stackMetric("dock.stack.iconSize") + belowIcon));
        const int maximumColumns = qMax(1, qMin(pixels("dock.stack.maximumColumns"),
                                               qFloor(contentWidth / cellWidth)));
        m_columns = qBound(1, qCeil(qSqrt(qreal(count))), maximumColumns);
        const int fitting = qMax(1, qFloor(contentHeight / cellHeight));
        m_rows = qMax(1, qMin(qCeil(qreal(count) / m_columns), qMin(fitting, pixels("dock.stack.maximumRows"))));
        size = QSize(qCeil(extraWidth + m_columns * cellWidth), qCeil(extraHeight + m_rows * cellHeight));
    }
    size = size.boundedTo(QSize(availableWidth, availableHeight));
    QPoint position;
    if (horizontal)
        position = QPoint(m_anchor.center().x() - size.width() / 2, m_anchor.top() - size.height() - gap);
    else {
        // QRect's right edge is inclusive; the native layout uses the outer edge.
        const int x = m_dockPosition == 1 ? m_anchor.right() + 1 + gap
                                          : m_anchor.left() - size.width() - gap;
        position = QPoint(x, m_anchor.center().y() - size.height() / 2);
    }
    if (m_view==View::Fan) {
        const qreal bend = fanRadius * (1 - qCos(fanArcAngle(m_rows)));
        const qreal base = qMax(fanGuard, size.width() - fanGuard - bend);
        position.setX(qRound(m_anchor.center().x() - base));
    }
    const auto bounds = withinScreen(size, position, area);
    if (m_view==View::Fan) {
        m_fanBaseX = m_anchor.center().x() - bounds.left();
        if (m_fanBaseX < qFloor(fanGuard) || m_fanBaseX > qCeil(bounds.width() - fanGuard)) {
            m_view = View::Grid;
            arrange();
            return;
        }
        const qreal bend = fanRadius * (1 - qCos(fanArcAngle(m_rows)));
        m_fanBendScale = qBound(0., (bounds.width() - fanGuard - m_fanBaseX) / bend, 1.);
    }
    m_popupBounds = bounds;
    // Keep the full path to the tile center inside the transparent render host.
    const QRect collapseBounds = QRectF(QRectF(m_anchor).center() - QPointF(1, 1), QSizeF(2, 2)).toAlignedRect();
    QRect hostBounds = m_view == View::Grid && !m_dropBrowsing
        ? bounds.united(collapseBounds) : bounds;
    if (m_navigationProgress < 1) {
        const QRect outgoing = m_outgoingBounds.united(
            m_outgoingBounds.translated(-m_navigationDirection * kFolderNavigationTravel, 0));
        hostBounds = hostBounds.united(outgoing.intersected(target->geometry()));
    }
    const QPoint popupOffset = bounds.topLeft() - hostBounds.topLeft();
    m_panel = QRectF(popupOffset, bounds.size()).adjusted(border, border, -border, -border);
    if (m_dockPosition==0) m_panel.adjust(0,0,0,-pointerDepth);
    else if (m_dockPosition==1) m_panel.adjust(pointerDepth,0,0,0);
    else m_panel.adjust(0,0,-pointerDepth,0);
    m_content = m_view==View::Fan ? QRectF(QPointF{},bounds.size())
        : QRectF(m_panel.left()+margin,m_panel.top()+header,qMax(qreal(1),m_panel.width()-2*margin),qMax(qreal(1),m_panel.height()-header-footer));
    m_scrollOffset = qBound(0., m_scrollOffset, maximumScroll());
    m_back = QRectF(m_panel.left()+margin,m_panel.top(),stackMetric("dock.stack.backWidth"),header);
    m_footer = QRectF(m_panel.left()+margin,m_panel.bottom()-footer,m_panel.width()-2*margin,footer);
    setFixedSize(hostBounds.size());
    move(hostBounds.topLeft());
    m_fanLabelRects.clear();
    m_fanLabels.clear();
    if (m_view == View::Fan) {
        setGlassPresentationOpacity(1.f);
        const QFontMetricsF metrics(nameFont);
        const qreal padding = stackMetric("dock.stack.fanLabelPadding");
        const qreal gap = stackMetric("dock.stack.fanLabelGap");
        const qreal labelHeight = stackMetric("dock.stack.fanLabelHeight");
        for (int i = 0; i <= m_rows; ++i) {
            const QRectF icon = imageRect(i);
            const QString name = i == m_rows ? fanFooterText() : m_entries[i].name;
            const qreal maximum = qMax(1., icon.left() - gap - margin);
            const qreal width = qMin(maximum, metrics.horizontalAdvance(name) + 2 * padding);
            m_fanLabelRects.append(QRectF(icon.left() - gap - width, icon.center().y() - labelHeight / 2,
                                         width, labelHeight));
            m_fanLabels.append(metrics.elidedText(name, Qt::ElideMiddle, qMax(1., width - 2 * padding)));
        }
        m_footer = fanLabelRect(m_rows);
        while (m_labelObjects.size() < m_rows + 1)
            m_labelObjects.append(addGlassObject({}, {}));
        if (m_overflowObject < 0)
            m_overflowObject = addGlassObject({}, {});
    }
    m_images.setMaxCost(qMax(pixels("dock.stack.imageCacheCount"), m_columns * m_rows + pixels("dock.stack.imageBatchCount")));
    updatePresentation();
    present(hostBounds, !isVisible());
}

void DockFolderStack::updatePresentation() {
    const bool grid = m_view != View::Fan;
    const bool fanVisible = !grid && m_expansion > 0;
    const bool changingFolder = !m_outgoingPage.isNull() && m_navigationProgress < 1;
    const bool outgoingGrid = changingFolder && !m_outgoingPanel.isEmpty();
    const qreal scale = gridPresentation().m11();
    const QRectF outgoingPanel = m_outgoingPanel.translated(-geometry().topLeft());
    setGlassObjectVisible(0, (grid && m_expansion > 0) || outgoingGrid);
    setGlassObjectOpacity(0, !changingFolder ? 1.f : !grid ? float(1 - m_navigationProgress)
                            : outgoingGrid ? 1.f : float(m_navigationProgress));
    const QRectF target = gridPresentation().mapRect(m_panel);
    QRectF panel = target;
    if (outgoingGrid) {
        const qreal progress = m_navigationProgress;
        panel = grid ? QRectF(outgoingPanel.topLeft() + (target.topLeft() - outgoingPanel.topLeft()) * progress,
                             outgoingPanel.size() + (target.size() - outgoingPanel.size()) * progress)
                     : outgoingPanel;
    }
    setSurfaceRect(panel, stackMetric("dock.stack.radius") * scale);
    if (m_view!=View::Fan) {
        const auto side=m_dockPosition==0 ? PointerSide::Bottom : m_dockPosition==1 ? PointerSide::Left : PointerSide::Right;
        const qreal edgeLength = m_dockPosition == 0 ? panel.width() : panel.height();
        const qreal radius = stackMetric("dock.stack.radius") * scale;
        const qreal pointerWidth = qMin(stackMetric("dock.stack.pointerWidth") * scale, qMax(0., edgeLength - 2 * radius));
        const qreal limit = qMax(0., edgeLength / 2 - radius - pointerWidth / 2);
        const auto localAnchor = mapFromGlobal(m_anchor.center());
        const qreal offset = m_dockPosition == 0 ? localAnchor.x() - panel.center().x()
                                                 : localAnchor.y() - panel.center().y();
        setGlassObjectPointer(0, side, qBound(-limit, offset, limit), pointerWidth,
                              stackMetric("dock.stack.pointerDepth") * scale,
                              stackMetric("dock.stack.pointerOverlap") * scale);
    } else {
        setGlassObjectPointer(0,PointerSide::None);
    }
    for (int i=0; i<m_labelObjects.size(); ++i) {
        const bool visible = fanVisible && (i == m_rows || i < qMin(m_rows, int(m_entries.size())));
        setGlassObjectVisible(m_labelObjects[i], visible);
        if (visible) {
            const QRectF labelRect = fanLabelRect(i);
            const auto transform = fanLabelPresentation(i);
            const auto center = transform.map(labelRect.center());
            const qreal sizeScale = qHypot(transform.m11(), transform.m12());
            const QSizeF size = labelRect.size() * sizeScale;
            setGlassObjectGeometry(m_labelObjects[i], center - QPointF(size.width() / 2, size.height() / 2), size);
            setGlassObjectRotation(m_labelObjects[i], fanAngle(i) * m_expansion);
            setGlassObjectCornerRadius(m_labelObjects[i], stackMetric("dock.stack.fanLabelRadius") * sizeScale);
        }
    }
    if (m_overflowObject >= 0)
        setGlassObjectVisible(m_overflowObject, fanVisible);
    if (fanVisible) {
        const auto base = imageRect(m_rows);
        const auto transform = fanPresentation(m_rows);
        const auto icon = QRectF(QPointF(), base.size() * qHypot(transform.m11(), transform.m12()));
        const auto center = transform.map(base.center());
        setGlassObjectGeometry(m_overflowObject, center - icon.center(), icon.size());
        setGlassObjectCornerRadius(m_overflowObject, icon.width() / 2);
    }
    if (m_presentation.state() != QAbstractAnimation::Running && !changingFolder)
        buildHits();
    update();
}
QRectF DockFolderStack::cellRect(int index) const {
    if (index < 0 || index >= m_entries.size()) return {};
    if (m_view == View::Fan) return index<m_rows ? fanTransform(index).mapRect(imageRect(index).united(fanLabelRect(index))) : QRectF{};
    const qreal width = m_content.width() / m_columns;
    const qreal height = gridRowHeight();
    const QRectF bounds(m_content.left() + (index % m_columns) * width,
                        m_content.top() + (index / m_columns) * height - m_scrollOffset, width, height);
    return m_content.intersects(bounds) ? bounds : QRectF{};
}
QRectF DockFolderStack::imageRect(int index) const {
    if (m_view == View::Fan) {
        const qreal size = stackMetric("dock.stack.fanIconSize");
        if (index < 0 || index > m_rows) return {};
        const qreal radius = stackMetric("dock.stack.fanArcRadius");
        const qreal x = m_fanBaseX + m_fanBendScale * radius * (1 - qCos(fanArcAngle(index)));
        return QRectF(x-size/2, height()-stackMetric("dock.stack.margin")-size-index*stackMetric("dock.stack.fanStep"), size, size);
    }
    const auto cell = cellRect(index);
    if (cell.isEmpty()) return {};
    const qreal top = stackMetric("dock.stack.iconTop");
    const qreal nameSpace = m_nameHeight + stackMetric("dock.stack.nameGap");
    const qreal size = qMax(0., qMin(stackMetric("dock.stack.iconSize"),
                                    qMin(cell.width(), cell.height() - top - nameSpace)));
    return QRectF(cell.center().x() - size / 2, cell.top() + top, size, size);
}
QRectF DockFolderStack::fanLabelRect(int index) const {
    return m_fanLabelRects.value(index);
}
QPair<int, int> DockFolderStack::visibleEntryRange() const {
    if (m_view == View::Fan)
        return {0, qMin<int>(m_rows, m_entries.size())};
    if (m_content.isEmpty() || m_rows <= 0)
        return {0, 0};
    const int first = qMax(0, qFloor(m_scrollOffset / gridRowHeight())) * m_columns;
    return {first, qMin<int>(first + (m_rows + 1) * m_columns, m_entries.size())};
}

void DockFolderStack::buildHits() {
    m_hits.clear();
    if (m_expansion <= 0 || m_loading)
        return;
    const bool grid = m_view == View::Grid;
    const auto motion = grid ? gridPresentation() : QTransform{};
    if (!m_history.isEmpty())
        addHit(motion.mapRect(m_back), "back", QStringLiteral("返回"), [this] { goBack(); });
    const auto [first, end] = visibleEntryRange();
    for (int i = first; i < end; ++i) {
        const auto bounds = grid ? motion.mapRect(cellRect(i).intersected(m_content))
            : fanPresentation(i).mapRect(imageRect(i)).united(fanLabelPresentation(i).mapRect(fanLabelRect(i)));
        if (!bounds.isEmpty())
            addHit(bounds, QString::number(i), m_entries[i].name, [this, i] { activate(i); });
    }
    if (m_view == View::Fan || m_limited) {
        const auto footer = grid ? motion.mapRect(m_footer) : fanLabelPresentation(m_rows).mapRect(m_footer);
        addHit(footer, "finder", QStringLiteral("在文件资源管理器中打开"), [this] { openInFinder(m_path); });
    }
}
int DockFolderStack::imagePixels() const {
    return qRound(qMax(stackMetric("dock.stack.fanIconSize"), stackMetric("dock.stack.iconSize")) * devicePixelRatioF());
}

QString DockFolderStack::imageKey(const Entry& entry, int pixels) {
    return entry.path + u'\n' + QString::number(entry.modified.toMSecsSinceEpoch()) + u'\n' + QString::number(pixels);
}

void DockFolderStack::requestImages() {
    if (!isVisible() || m_loading || m_imageBusy) return;
    QList<QPair<QString, QString>> pending;
    const int size = imagePixels();
    const auto [first, end] = visibleEntryRange();
    for (int i = first; i < end; ++i) {
        const auto& entry = m_entries[i];
        const QString key = imageKey(entry, size);
        if (entry.image.isNull() && !cellRect(i).isEmpty() && !m_images.contains(key))
            pending.append({entry.path, key});
        if (pending.size() >= pixels("dock.stack.imageBatchCount")) break;
    }
    if (pending.isEmpty()) return;
    const auto generation=m_generation; const auto cancel=m_cancel;
    m_imageBusy=true;
    m_imageWorker.setFuture(QtConcurrent::run([pending,size,generation,cancel] {
        Images result; result.generation=generation;
        for (const auto& [path, key] : pending) {
            if (cancel && cancel->load()) break;
            result.images.append({key, ShellFileOperations::fileImage(path, size)});
        }
        return result;
    }));
}
void DockFolderStack::paintGridInk(QPainter &painter) {
    if (m_view != View::Grid || m_gridTouch != GridTouch::Idle || m_dropEntry >= 0) {
        paintPage(painter);
        return;
    }
    const QRect bounds = m_panel.toAlignedRect().intersected(rect());
    const qreal dpr = devicePixelRatioF();
    if (m_gridAnimationInk.isNull() || bounds != m_gridAnimationBounds
        || m_gridAnimationInk.devicePixelRatio() != dpr) {
        m_gridAnimationBounds = bounds;
        m_gridAnimationInk = QImage((QSizeF(bounds.size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
        if (m_gridAnimationInk.isNull()) {
            paintPage(painter);
            return;
        }
        m_gridAnimationInk.setDevicePixelRatio(dpr);
        m_gridAnimationInk.fill(Qt::transparent);
        QPainter ink(&m_gridAnimationInk);
        ink.setRenderHints(painter.renderHints());
        ink.translate(-bounds.topLeft());
        paintPage(ink, false);
    }
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setWorldTransform(gridPresentation(), true);
    painter.setOpacity(painter.opacity() * glassPresentationOpacity());
    painter.drawImage(bounds.topLeft(), m_gridAnimationInk);
    painter.restore();
}

void DockFolderStack::paintOverlay(QPainter& painter) {
    if (m_outgoingPage.isNull()) {
        if ((m_openPendingFrame || m_presentation.state() == QAbstractAnimation::Running) && m_expansion > 0)
            paintGridInk(painter);
        else
            paintPage(painter);
        return;
    }
    const qreal progress = m_waitingForNavigation ? 0 : m_navigationProgress;
    if (progress < 1) {
        painter.save();
        painter.setOpacity((1 - progress) * (m_open ? 1. : m_expansion));
        painter.drawImage(QPointF(mapFromGlobal(m_outgoingBounds.topLeft()))
                              - QPointF(m_navigationDirection * kFolderNavigationTravel * progress, 0), m_outgoingPage);
        painter.restore();
    }
    if (!m_waitingForNavigation && progress > 0) {
        painter.save();
        painter.setOpacity(painter.opacity() * progress);
        paintGridInk(painter);
        painter.restore();
    }
}

void DockFolderStack::paintPage(QPainter& painter, bool applyPresentation) {
    const qreal opacity = painter.opacity();
    const QTransform origin = painter.worldTransform();
    const bool fan = m_view == View::Fan;
    const bool fanClosing = fan && !m_open && m_presentation.state() == QAbstractAnimation::Running;
    const qreal iconOpacity = fan ? fanIconOpacity() : 1.;
    const bool fanTail = fan && (fanClosing || m_fanOpacityStart < 1);
    if (applyPresentation && m_expansion <= 0 && (!fanTail || iconOpacity <= 0))
        return;
    painter.setRenderHint(QPainter::Antialiasing);
    if (!fan && applyPresentation) {
        painter.setOpacity(opacity * glassPresentationOpacity());
        painter.setWorldTransform(gridPresentation(), true);
    }
    const int fontSize = pixels("dock.stack.font");
    if (m_view != View::Fan) {
        QString title = QFileInfo(m_path).fileName();
        if (title.isEmpty())
            title = QDir::toNativeSeparators(m_path);
        label(painter, QRectF(m_back.right(),m_panel.top(),qMax(qreal(1),m_panel.width()-2*(stackMetric("dock.stack.margin")+m_back.width())),m_back.height()),
              title, pixels("dock.stack.titleFont"), false, {}, Qt::AlignCenter);
        if (!m_history.isEmpty()) label(painter,m_back,QStringLiteral("‹"),pixels("dock.stack.backFont"),false,{},Qt::AlignCenter);
    }
    if (m_loading || !m_error.isEmpty() || m_entries.isEmpty()) {
        const auto text = m_loading ? QStringLiteral("正在读取…") : !m_error.isEmpty() ? m_error : QStringLiteral("文件夹为空");
        label(painter,m_content,text,fontSize,false,mutedInk(),Qt::AlignCenter);
    }
    painter.save();
    if (!fan)
        painter.setClipRect(m_content);
    QFont textFont=font(); textFont.setPixelSize(fontSize);
    const QFontMetrics metrics(textFont);
    const int requestedPixels = imagePixels();
    const auto [first, end] = visibleEntryRange();
    for (int offset = 0; !m_loading && offset < end - first; ++offset) {
        const int i = fan ? end - offset - 1 : first + offset;
        const auto cell = fan ? QRectF{} : cellRect(i);
        if (!fan && cell.isEmpty())
            continue;
        const auto image = imageRect(i);
        painter.save();
        if (m_view==View::Fan) painter.setWorldTransform(fanPresentation(i),true);
        if (m_selected == i || m_dropEntry == i) {
            painter.save();
            if (fan) painter.setWorldTransform(fanLabelPresentation(i) * origin);
            QColor selected=ShellPreferences::instance()->accent();
            selected.setAlphaF(stackMetric("dock.stack.selectionOpacity") * (fan ? m_expansion : 1));
            painter.setPen(Qt::NoPen); painter.setBrush(selected);
            const auto highlight=m_view==View::Fan ? fanLabelRect(i) : cell.adjusted(stackMetric("dock.stack.selectionInset"),stackMetric("dock.stack.selectionInset"),-stackMetric("dock.stack.selectionInset"),-stackMetric("dock.stack.selectionInset"));
            painter.drawRoundedRect(highlight,stackMetric("dock.stack.selectionRadius"),stackMetric("dock.stack.selectionRadius"));
            painter.restore();
        }
        if (fan && (fanClosing || iconOpacity < 1)) {
            const bool inPreview = m_fanPreviewPaths.contains(m_entries[i].path);
            painter.setOpacity(opacity * (inPreview ? (m_expansion > 0 ? 1 : 0) : iconOpacity));
        }
        const auto& entry = m_entries[i];
        const auto* cached = entry.image.isNull() ? m_images.object(imageKey(entry, requestedPixels)) : &entry.image;
        const QImage fallback = cached && !cached->isNull() ? QImage{} : ShellFileOperations::fallbackImage(entry.directory);
        if (!fallback.isNull())
            cached = &fallback;
        if (cached && !cached->isNull()) {
            const auto fitted=cached->size().scaled(image.size().toSize(),Qt::KeepAspectRatio);
            const QRectF target(image.center()-QPointF(fitted.width()/2.,fitted.height()/2.),fitted);
            if (i == m_gridTouchEntry) {
                QImage pressed = cached->convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QPainter darken(&pressed);
                darken.setCompositionMode(QPainter::CompositionMode_SourceAtop);
                darken.fillRect(pressed.rect(), QColor::fromRgbF(0, 0, 0, 1 - kGridPressedBrightness));
                darken.end();
                painter.drawImage(target, pressed);
            } else {
                painter.drawImage(target, *cached);
            }
        } else {
            QColor ink = mutedInk();
            if (i == m_gridTouchEntry)
                ink = QColor::fromRgbF(ink.redF() * kGridPressedBrightness, ink.greenF() * kGridPressedBrightness,
                                       ink.blueF() * kGridPressedBrightness, ink.alphaF());
            glyph(painter,image,m_entries[i].directory ? "folder" : "document",ink);
        }
        const qreal nameTop = image.bottom() + stackMetric("dock.stack.nameGap");
        const qreal nameInset = stackMetric("dock.stack.nameInset");
        const auto nameRect = m_view == View::Fan
            ? fanLabelRect(i).adjusted(stackMetric("dock.stack.fanLabelPadding"), 0, -stackMetric("dock.stack.fanLabelPadding"), 0)
            : QRectF(cell.left() + nameInset, nameTop, cell.width() - 2 * nameInset,
                     qMin(m_nameHeight, cell.bottom() - nameTop));
        const QString name = fan ? m_fanLabels.value(i)
            : metrics.elidedText(m_entries[i].name, Qt::ElideMiddle, qMax(1, qRound(nameRect.width())));
        if (fan) {
            painter.setWorldTransform(fanLabelPresentation(i) * origin);
            painter.setOpacity(opacity * m_expansion);
        }
        label(painter,nameRect,name,fontSize,false,{},Qt::AlignCenter);
        painter.restore();
    }
    painter.restore();
    if (fan && m_expansion > 0) {
        painter.save(); painter.setWorldTransform(fanPresentation(m_rows),true);
        label(painter,imageRect(m_rows),QStringLiteral("↗"),pixels("dock.stack.fanArrowFont"),true,{},Qt::AlignCenter);
        painter.setWorldTransform(fanLabelPresentation(m_rows) * origin);
        painter.setOpacity(opacity * m_expansion);
        label(painter,m_footer,m_fanLabels.value(m_rows),fontSize,false,{},Qt::AlignCenter);
        painter.restore();
    } else if (!fan && m_limited) {
        label(painter, m_footer, QStringLiteral("更多项目，请在文件资源管理器中打开  ↗"),
              fontSize, false, {}, Qt::AlignCenter);
    }
    if (m_view==View::Grid && qCeil(qreal(m_entries.size())/m_columns)>m_rows) {
        painter.setPen(Qt::NoPen); painter.setBrush(mutedInk());
        const auto thumb=scrollThumbRect();
        painter.drawRoundedRect(thumb,thumb.width()/2,thumb.width()/2);
    }
}
void DockFolderStack::showEvent(QShowEvent* event) {
    ShellSurface::showEvent(event);
    if (m_open && visualChanged)
        visualChanged();
}
void DockFolderStack::resizeEvent(QResizeEvent* event) {
    m_gridAnimationInk = {};
    ShellSurface::resizeEvent(event);
    updatePresentation();
}
void DockFolderStack::hideEvent(QHideEvent* event) {
    const bool wasExpanded = m_open;
    stopGridGesture();
    m_open = false;
    m_openPendingFrame = false;
    m_presentation.stop();
    setPresentationAntialiasingBypassed(false);
    m_gridAnimationInk = {};
    clearNavigation();
    m_expansion = 1;
    setGlassPresentationOpacity(1.f);
    ++m_generation;
    if (m_cancel) m_cancel->store(true);
    m_deferredSnapshot.reset();
    m_reloadDelay.stop(); m_springOpen.stop();
    m_dropEntry=-1; m_pressedEntry=-1; m_scrollPressed=false; m_scrollDragging=false;
    ShellSurface::hideEvent(event);
    if (wasExpanded && visualChanged)
        visualChanged();
}
int DockFolderStack::entryAt(QPointF point) const {
    if (m_loading || m_expansion <= 0)
        return -1;
    if (m_view == View::Grid) {
        const QPointF local = gridPresentation().inverted().map(point);
        if (!m_content.contains(local))
            return -1;
        const int column = qMin(m_columns - 1, qFloor((local.x() - m_content.left()) * m_columns / m_content.width()));
        const int row = qFloor((local.y() - m_content.top() + m_scrollOffset) / gridRowHeight());
        const int index = row * m_columns + column;
        return index >= 0 && index < m_entries.size() ? index : -1;
    }
    for (int i = 0; i < qMin<int>(m_rows, m_entries.size()); ++i) {
        if (imageRect(i).contains(fanPresentation(i).inverted().map(point))
            || fanLabelRect(i).contains(fanLabelPresentation(i).inverted().map(point)))
            return i;
    }
    return -1;
}
qreal DockFolderStack::gridRowHeight() const {
    return m_content.height() / m_rows;
}

qreal DockFolderStack::maximumScroll() const {
    const int totalRows = qCeil(qreal(m_entries.size()) / m_columns);
    return qMax(0, totalRows - m_rows) * gridRowHeight();
}

void DockFolderStack::setScrollOffset(qreal offset) {
    if (qFuzzyCompare(m_scrollOffset, offset))
        return;
    m_gridAnimationInk = {};
    m_scrollOffset = offset;
    buildHits();
    requestImages();
    update();
}

void DockFolderStack::stopGridGesture() {
    m_gridHold.stop();
    m_gridMotion.stop();
    m_gridTouch = GridTouch::Idle;
    const int highlighted = std::exchange(m_gridTouchEntry, -1);
    m_gridSamples.clear();
    if (m_view == View::Grid)
        setScrollOffset(qBound(0., m_scrollOffset, maximumScroll()));
    if (highlighted >= 0)
        update();
}

void DockFolderStack::startGridMotion(qreal velocity) {
    m_gridMotion.stop();
    m_gridSpringBoundary = qBound(0., m_scrollOffset, maximumScroll());
    m_gridSpringStart = m_scrollOffset - m_gridSpringBoundary;
    if (m_gridSpringStart == 0 && qAbs(velocity) < kGridMinimumVelocity) {
        setScrollOffset(m_gridSpringBoundary);
        return;
    }
    m_gridVelocity = velocity;
    m_gridLastFrame = 0;
    m_gridMotionClock.start();
    const QScreen *display = screen();
    const qreal hz = display && display->refreshRate() > 1 ? display->refreshRate() : 60.0;
    m_gridMotion.start(qMax(1, qRound(1000.0 / hz)));
}

void DockFolderStack::advanceGridMotion() {
    const qreal elapsed = m_gridMotionClock.nsecsElapsed() / 1e9;
    if (m_gridSpringStart != 0) {
        const qreal stretch = (m_gridSpringStart + elapsed * m_gridVelocity * kGridSpringVelocity)
            * std::exp(-kGridSpringDecay * elapsed);
        if (qAbs(stretch) < 1) {
            m_gridMotion.stop();
            setScrollOffset(m_gridSpringBoundary);
        } else {
            setScrollOffset(m_gridSpringBoundary + std::round(stretch));
        }
        return;
    }
    const qreal dt = elapsed - std::exchange(m_gridLastFrame, elapsed);
    if (dt <= 0 || dt > kGridRecentSeconds)
        return;
    const qreal offset = m_scrollOffset + m_gridVelocity * dt;
    m_gridVelocity *= std::pow(kGridMomentumRetention, 1000 * dt);
    const qreal boundary = qBound(0., offset, maximumScroll());
    if (offset != boundary) {
        setScrollOffset(boundary + std::floor((offset - boundary) / kGridStretchRatio));
        if (m_scrollOffset == boundary)
            m_gridMotion.stop();
        else
            startGridMotion(m_gridVelocity);
    } else {
        setScrollOffset(offset);
        if (qAbs(m_gridVelocity) < kGridMinimumVelocity)
            m_gridMotion.stop();
    }
}

bool DockFolderStack::event(QEvent* event) {
    if (event->type() == QEvent::TouchCancel && m_gridTouch != GridTouch::Idle) {
        stopGridGesture();
        event->accept();
        return true;
    }
    return ShellSurface::event(event);
}

void DockFolderStack::mousePressEvent(QMouseEvent* event) {
    if (!m_open || m_loading) {
        event->accept();
        return;
    }
    stopGridGesture();
    const QPointF gridPoint = gridPresentation().inverted().map(event->position());
    if (m_open && m_view == View::Grid && !m_loading && m_content.contains(gridPoint)
        && event->button() == Qt::LeftButton && DesktopInput::isDirectTouch(event)) {
        m_gridTouch = GridTouch::Pressed;
        m_pressedEntry = -1;
        m_pressGeneration = 0;
        m_gridTouchStart = m_gridTouchLast = m_gridHoldOrigin = event->position();
        m_gridTouchEntry = entryAt(m_gridTouchStart);
        m_touchScroll = m_scrollOffset;
        m_gridTouchClock.start();
        m_gridHold.start();
        event->accept();
        update();
        return;
    }
    const auto thumb=scrollThumbRect();
    const QRectF track(thumb.center().x()-stackMetric("dock.stack.scrollHitWidth")/2,m_content.top(),stackMetric("dock.stack.scrollHitWidth"),m_content.height());
    if (event->button()==Qt::LeftButton&&!thumb.isEmpty()&&track.contains(gridPoint)) {
        m_scrollPressed=true;
        if (!thumb.contains(gridPoint)&&ShellPreferences::instance()->value("shell/scrollClick").toInt()==0) {
            const qreal page = gridPoint.y() < thumb.top() ? -m_content.height() : m_content.height();
            setScrollOffset(qBound(0., m_scrollOffset + page, maximumScroll()));
        } else {
            m_scrollDragging=true; m_scrollGrab=thumb.contains(gridPoint)?gridPoint.y()-thumb.top():thumb.height()/2;
            mouseMoveEvent(event);
        }
        event->accept(); return;
    }
    m_pressedFooter=m_view==View::Fan&&fanFooterContains(event->position());
    m_pressGeneration=m_generation;
    m_press=event->position().toPoint(); m_pressedEntry=entryAt(event->position());
    if (event->button()==Qt::LeftButton && m_pressedEntry>=0) {
        m_selected=m_pressedEntry;
        m_gridAnimationInk = {};
        update();
    }
    if (m_presentation.state() == QAbstractAnimation::Running)
        buildHits();
    ShellSurface::mousePressEvent(event);
}
void DockFolderStack::mouseMoveEvent(QMouseEvent* event) {
    if (m_gridTouch != GridTouch::Idle) {
        const QPointF position = event->position();
        if (m_gridTouch == GridTouch::Pressed) {
            const QPointF travel = position - m_gridTouchStart;
            if (qHypot(travel.x(), travel.y()) > kGridPanDistance) {
                m_gridTouch = GridTouch::Scrolling;
                m_gridTouchLast = m_gridTouchStart;
                m_gridHold.stop();
                m_gridTouchEntry = -1;
                update();
            } else {
                const QPointF movement = position - m_gridHoldOrigin;
                if (qHypot(movement.x(), movement.y()) > kGridHoldMovement) {
                    m_gridHoldOrigin = position;
                    m_gridHold.start();
                }
            }
        }
        if (m_gridTouch == GridTouch::Scrolling) {
            const qreal delta = m_gridTouchLast.y() - position.y();
            m_touchScroll += delta;
            const qreal limit = qBound(0., m_touchScroll, maximumScroll());
            setScrollOffset(limit + std::floor((m_touchScroll - limit) / kGridStretchRatio));
            if (m_gridSamples.size() == kGridVelocitySamples)
                m_gridSamples.removeFirst();
            m_gridSamples.append({m_gridTouchClock.nsecsElapsed() / 1e9, delta});
        }
        m_gridTouchLast = position;
        event->accept();
        return;
    }
    if (m_scrollDragging) {
        const auto thumb=scrollThumbRect();
        const qreal extent=qMax(qreal(1),m_content.height()-thumb.height());
        const qreal y = gridPresentation().inverted().map(event->position()).y();
        const qreal progress = qBound(0., (y - m_scrollGrab - m_content.top()) / extent, 1.);
        const int lastRow = qMax(0, qCeil(qreal(m_entries.size()) / m_columns) - m_rows);
        setScrollOffset(qRound(progress * lastRow) * gridRowHeight());
        event->accept();
        return;
    }
    m_lastPointer=event->position();
    if (m_pressedEntry>=0 && event->buttons().testFlag(Qt::LeftButton) && !m_dragging
        && (event->position().toPoint()-m_press).manhattanLength()>=QApplication::startDragDistance()) {
        startEntryDrag(std::exchange(m_pressedEntry, -1));
        return;
    }
    if (m_presentation.state() != QAbstractAnimation::Running)
        ShellSurface::mouseMoveEvent(event);
    else
        event->accept();
}

void DockFolderStack::startEntryDrag(int index) {
    const auto entry = m_entries.value(index);
    if (!QFileInfo::exists(entry.path)) { reload(); return; }
    const QPointer<DockFolderStack> guard(this);
    m_dragging = true;
    setDismissOnOutside(false);
    auto *drag = new QDrag(this);
    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(entry.path)});
    mime->setData(entryMimeType, entry.path.toUtf8());
    drag->setMimeData(mime);
    if (const auto *image = m_images.object(entry.path)) {
        const QSize size(pixels("dock.stack.dragIconSize"), pixels("dock.stack.dragIconSize"));
        const auto pixmap = QPixmap::fromImage(*image).scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        drag->setPixmap(pixmap);
        drag->setHotSpot(QPoint(pixmap.width() / 2, pixmap.height() / 2));
    }
    drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    if (!guard)
        return;
    drag->deleteLater();
    m_dragging = false;
    setDismissOnOutside(true);
    closeStack();
}

void DockFolderStack::mouseReleaseEvent(QMouseEvent* event) {
    if (!m_open) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_gridTouch != GridTouch::Idle) {
        m_gridHold.stop();
        const auto phase = std::exchange(m_gridTouch, GridTouch::Idle);
        const auto pressed = std::exchange(m_gridTouchEntry, -1);
        event->accept();
        update();
        if (phase == GridTouch::Pressed) {
            if (pressed >= 0 && pressed == entryAt(event->position()))
                activate(pressed);
        } else if (phase == GridTouch::Scrolling) {
            const qreal end = m_gridTouchClock.nsecsElapsed() / 1e9;
            while (!m_gridSamples.isEmpty() && end - m_gridSamples.constFirst().time >= kGridRecentSeconds)
                m_gridSamples.removeFirst();
            qreal velocity = 0;
            if (m_gridSamples.size() >= 2) {
                const qreal time = m_gridSamples.constLast().time - m_gridSamples.constFirst().time;
                if (time > 0) {
                    for (const auto &sample : std::as_const(m_gridSamples))
                        velocity += sample.delta;
                    velocity /= time;
                }
            }
            m_gridSamples.clear();
            startGridMotion(velocity);
        }
        return;
    }
    if (m_scrollPressed) { m_scrollPressed=false; m_scrollDragging=false; event->accept(); return; }
    if (!m_dragging && m_pressGeneration==m_generation) {
        if (m_view==View::Fan) {
            const int index=entryAt(event->position());
            if (event->button()==Qt::LeftButton && index>=0 && index==m_pressedEntry) activate(index);
            else if (event->button()==Qt::LeftButton&&m_pressedFooter&&fanFooterContains(event->position())) openInFinder(m_path);
        } else {
            if (m_presentation.state() == QAbstractAnimation::Running)
                buildHits();
            ShellSurface::mouseReleaseEvent(event);
        }
    }
    m_pressedEntry=-1;
}
void DockFolderStack::activate(int index) {
    if (m_transferring || index<0 || index>=m_entries.size()) return;
    const auto entry=m_entries[index];
    openInFinder(entry.path);
}
void DockFolderStack::openInFinder(const QString& path) {
    closeStack();
    if (m_apps) m_apps->launch("builtin:finder",{path});
}
void DockFolderStack::navigate(const QString& path) {
    beginNavigation(path, true);
}

void DockFolderStack::goBack() {
    if (!m_history.isEmpty())
        beginNavigation(m_history.constLast().path, false);
}

void DockFolderStack::beginNavigation(const QString& path, bool forward) {
    if (m_loading || !m_open)
        return;
    const QString target = path;
    stopGridGesture();
    const int duration = m_dropBrowsing ? 0 : ShellMotion::duration("dock.stack.gridOpenMs", .8);
    if (duration && isVisible() && m_expansion > 0) {
        const QRegion footprint = (glassFootprint() | popupInkFootprint()).intersected(rect());
        const QRect inkBounds = footprint.boundingRect();
        const QRectF panel = m_view == View::Grid
            ? m_surfaceRect.translated(geometry().topLeft()) : QRectF{};
        const qreal dpr = devicePixelRatioF();
        QImage ink((QSizeF(inkBounds.size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
        ink.setDevicePixelRatio(dpr);
        ink.fill(Qt::transparent);
        if (!ink.isNull()) {
            QPainter snapshot(&ink);
            snapshot.translate(-inkBounds.topLeft());
            paintOverlay(snapshot);
        }
        clearNavigation();
        if (!ink.isNull()) {
            m_outgoingPage = std::move(ink);
            m_outgoingBounds = inkBounds.translated(geometry().topLeft());
            m_outgoingPanel = panel;
            m_outgoingFootprint = footprint.translated(-inkBounds.topLeft());
            m_navigationDirection = forward ? 1 : -1;
            m_waitingForNavigation = true;
            const QSignalBlocker configuring(&m_navigation);
            m_navigation.setDuration(duration);
            m_navigation.setCurrentTime(0);
        }
    } else {
        clearNavigation();
    }
    qreal scroll = 0;
    if (forward)
        m_history.append({m_path, m_scrollOffset});
    else
        scroll = m_history.takeLast().scroll;
    m_path = target;
    m_wheelRemainder = 0;
    m_dropEntry = -1;
    m_springOpen.stop();
    setAccessibleName(QFileInfo(m_path).fileName());
    m_scrollOffset = scroll;
    reload(true);
    update();
}

void DockFolderStack::clearNavigation() {
    m_navigation.stop();
    m_navigationProgress = 1;
    m_navigationDirection = 0;
    m_waitingForNavigation = false;
    m_gridAnimationInk = {};
    m_outgoingPage = {};
    m_outgoingBounds = {};
    m_outgoingPanel = {};
    m_outgoingFootprint = {};
}
bool DockFolderStack::handleTypeAhead(const QKeyEvent& event, int capacity) {
    // DOCKStack keyDown: restarts a one-shot dispatch timer on each edit.
    constexpr int timeoutMs = 1000;
    if (!m_typeAheadClock.isValid() || m_typeAheadClock.elapsed() >= timeoutMs)
        m_typeAhead.clear();

    const bool editing = !m_typeAhead.isEmpty();
    if (event.key() == Qt::Key_Backspace && editing && event.modifiers() == Qt::NoModifier) {
        QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme, m_typeAhead);
        boundary.toEnd();
        m_typeAhead.truncate(qMax(qsizetype(0), boundary.toPreviousBoundary()));
    } else {
        const QString text = event.text();
        const auto shortcutModifiers = Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
        if ((event.modifiers() & shortcutModifiers) || text.isEmpty()
            || (!editing && event.key() == Qt::Key_Space)
            || std::any_of(text.cbegin(), text.cend(), [](QChar ch) {
                   return ch.category() == QChar::Other_Control || ch.category() == QChar::Other_NotAssigned;
               }))
            return false;
        m_typeAhead += text;
    }
    m_typeAheadClock.start();
    if (m_typeAhead.isEmpty())
        return true;

    // DOCKFolder indexForStackTypeAhead: compares a prefix of each display
    // name using the locale, ignoring case and comparing digit runs numerically.
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    const auto length = m_typeAhead.size();
    int match = -1;
    for (int index = 0; index < capacity; ++index) {
        const QString& name = m_entries[index].name;
        if (name.size() >= length && collator.compare(QStringView(name).first(length), m_typeAhead) == 0
            && (match < 0 || collator.compare(name, m_entries[match].name) < 0))
            match = index;
    }
    if (match >= 0)
        m_selected = match;
    return true;
}

void DockFolderStack::keyPressEvent(QKeyEvent* event) {
    stopGridGesture();
    if (event->key()==Qt::Key_Escape) { closeStack(); return; }
    if (!m_open || m_loading || m_openPendingFrame) {
        event->accept();
        return;
    }
    const int capacity = m_view == View::Fan ? qMin(m_rows, int(m_entries.size())) : int(m_entries.size());
    if (!capacity || !handleTypeAhead(*event, capacity)) {
        if (event->key() == Qt::Key_Backspace
            || (event->key() == Qt::Key_Left && event->modifiers().testFlag(Qt::AltModifier))) {
            goBack();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) {
            if (m_selected >= 0)
                activate(m_selected);
            else
                openInFinder(m_path);
            event->accept();
            return;
        }
        if (!capacity) {
            event->accept();
            return;
        }
        int step = 0;
        if (event->key() == Qt::Key_Left) step = -1;
        if (event->key() == Qt::Key_Right) step = 1;
        if (event->key() == Qt::Key_Up) step = m_view == View::Fan ? 1 : -m_columns;
        if (event->key() == Qt::Key_Down) step = m_view == View::Fan ? -1 : m_columns;
        if (event->key() == Qt::Key_Home) m_selected = 0;
        else if (event->key() == Qt::Key_End) m_selected = capacity - 1;
        else if (step) m_selected = m_selected < 0 ? 0 : qBound(0, m_selected + step, capacity - 1);
        else {
            ShellSurface::keyPressEvent(event);
            return;
        }
        m_typeAhead.clear();
    }
    if (m_selected >= 0) {
        if (m_view==View::Grid) {
            const qreal top = (m_selected / m_columns) * gridRowHeight();
            const qreal bottom = top + gridRowHeight();
            if (top < m_scrollOffset)
                m_scrollOffset = top;
            else if (bottom > m_scrollOffset + m_content.height())
                m_scrollOffset = bottom - m_content.height();
            m_scrollOffset = qBound(0., m_scrollOffset, maximumScroll());
        }
        m_gridAnimationInk = {};
        buildHits(); requestImages(); update();
    }
    event->accept();
}
void DockFolderStack::wheelEvent(QWheelEvent* event) {
    if (!m_open) {
        event->accept();
        return;
    }
    if (m_loading || m_view!=View::Grid) { event->ignore(); return; }
    stopGridGesture();
    const qreal delta=event->pixelDelta().isNull() ? event->angleDelta().y()*stackMetric("dock.stack.wheelRows")/120 : event->pixelDelta().y()/stackMetric("dock.stack.cellHeight");
    if (qFuzzyIsNull(delta)) { event->ignore(); return; }
    m_wheelRemainder+=delta;
    const int rows=int(m_wheelRemainder);
    if (!rows) { event->accept(); return; }
    m_wheelRemainder-=rows;
    const qreal maximum = maximumScroll();
    setScrollOffset(qBound(0., m_scrollOffset - rows * gridRowHeight(), maximum));
    if (m_scrollOffset == 0 || m_scrollOffset == maximum)
        m_wheelRemainder = 0;
    event->accept();
}
void DockFolderStack::contextMenuEvent(QContextMenuEvent* event) {
    if (!m_open || m_transferring || m_loading || (m_context && m_context->isVisible())) {
        event->accept();
        return;
    }
    if (!m_context) m_context=new LiquidGlassMenu(font(),this,LiquidGlassMenu::Presentation::Dock);
    m_context->clear();
    const int index=entryAt(event->pos());
    if (index>=0) {
        const auto entry=m_entries[index];
        connect(m_context->addAction(QStringLiteral("打开")),&QAction::triggered,this,[this,entry] {
            QTimer::singleShot(0,this,[this,entry] {
                openInFinder(entry.path);
            });
        });
        connect(m_context->addAction(QStringLiteral("在文件资源管理器中显示")),&QAction::triggered,this,[this,entry] {
            QTimer::singleShot(0, this, [this, entry] {
                closeStack();
                if (!ShellFileOperations::openInExplorer(entry.path, true))
                    QToolTip::showText(QCursor::pos(), QStringLiteral("无法打开文件资源管理器。"), this);
            });
        });
    } else {
        populatePreferences(m_context,m_root,[guard=QPointer<DockFolderStack>(this)] { if (guard&&guard->isVisible()) guard->reload(); });
        m_context->addSeparator();
        connect(m_context->addAction(QStringLiteral("在文件资源管理器中打开")),&QAction::triggered,this,[this] {
            QTimer::singleShot(0,this,[this] { openInFinder(m_path); });
        });
    }
    m_context->popupContext(event);
}
void DockFolderStack::populateList(LiquidGlassMenu* menu,const QString& path,int depth) {
    const auto placeholders = menu->actions();
    auto* watcher=new QFutureWatcher<Snapshot>(menu);
    const auto cancel=std::make_shared<std::atomic_bool>(false);
    connect(menu,&QObject::destroyed,[cancel] { cancel->store(true); });
    connect(menu,&QMenu::aboutToHide,watcher,[cancel] { cancel->store(true); });
    const auto sort=m_preferences.sort;
    connect(watcher,&QFutureWatcherBase::finished,menu,[this,menu,watcher,path,depth,cancel,placeholders] {
        const auto result=watcher->result(); watcher->deleteLater();
        if (cancel->load()) return;
        const bool showing = menu->isVisible();
        if (showing)
            menu->setUpdatesEnabled(false);
        const int maximum=pixels("dock.stack.listMaximumEntries");
        int count=0;
        for (const auto& entry:result.entries) {
            if (++count>maximum) break;
            if (entry.directory && depth<pixels("dock.stack.listMaximumDepth")) {
                auto* child=new LiquidGlassMenu(font(),menu); child->setTitle(escapedMenuText(entry.name));
                if (!entry.image.isNull()) child->setIcon(QIcon(QPixmap::fromImage(entry.image)));
                menu->addMenu(child);
                connect(child,&QMenu::aboutToHide,child,[child] { child->setProperty("stackRequested",false); });
                child->addAction(QStringLiteral("正在读取…"))->setEnabled(false);
                connect(child,&QMenu::aboutToShow,child,[this,child,path=entry.path,depth] {
                    if (child->property("stackRequested").toBool() || child->property("stackLoaded").toBool()) return;
                    child->setProperty("stackRequested",true); populateList(child,path,depth+1);
                });
            } else {
                auto* action=menu->addAction(escapedMenuText(entry.name));
                if (!entry.image.isNull()) action->setIcon(QIcon(QPixmap::fromImage(entry.image)));
                action->setToolTip(QDir::toNativeSeparators(entry.path));
                connect(action,&QAction::triggered,this,[this,entry] {
                    QTimer::singleShot(0,this,[this,entry] {
                        openInFinder(entry.path);
                    });
                });
            }
        }
        if (result.entries.isEmpty()) menu->addAction(result.error.isEmpty()?QStringLiteral("文件夹为空"):result.error)->setEnabled(false);
        if (result.limited || result.entries.size()>maximum) menu->addAction(QStringLiteral("更多项目…"))->setEnabled(false);
        menu->addSeparator();
        auto* options=new LiquidGlassMenu(font(),menu); options->setTitle(QStringLiteral("选项")); menu->addMenu(options);
        populatePreferences(options,m_root,{});
        auto* open=menu->addAction(QStringLiteral("在文件资源管理器中打开"));
        connect(open,&QAction::triggered,this,[this,path] { QTimer::singleShot(0,this,[this,path] { openInFinder(path); }); });
        for (auto* placeholder : placeholders) {
            menu->removeAction(placeholder);
            placeholder->deleteLater();
        }
        menu->setProperty("stackLoaded", true);
        if (showing)
            menu->setUpdatesEnabled(true);
        if (menu == m_list && m_open) {
            const Qt::Edge edge = m_dockPosition == 0 ? Qt::BottomEdge
                : m_dockPosition == 1 ? Qt::LeftEdge : Qt::RightEdge;
            menu->popupAdjacent(m_anchor, edge, pixels("dock.stack.anchorGap"),
                                LiquidGlassMenu::AnchorAlignment::Center);
        }
    });
    watcher->setFuture(QtConcurrent::run([path,sort,cancel] {
        auto snapshot=readDirectory(path,sort,cancel,0);
        for (int i=0;i<qMin(int(snapshot.entries.size()),pixels("dock.stack.listMaximumEntries"));++i) {
            if (cancel->load()) break;
            snapshot.entries[i].image=ShellFileOperations::fileImage(snapshot.entries[i].path,pixels("dock.stack.listIconPixels"),false);
        }
        return snapshot;
    }));
}
void DockFolderStack::showList() {
    hide();
    if (m_list) { m_list->hide(); m_list->deleteLater(); }
    m_open = true;
    m_list=new LiquidGlassMenu(font(),this,LiquidGlassMenu::Presentation::Dock);
    m_list->setHostWidget(m_owner);
    connect(m_list,&QMenu::aboutToHide,this,[this] {
        m_open = false;
        if (m_anchor.contains(QCursor::pos()) && QApplication::mouseButtons().testFlag(Qt::LeftButton)) m_anchorDismissClock.restart();
    });
    populateList(m_list,m_path);
}
bool DockFolderStack::validDrop(const QMimeData* mime) const {
    return m_open && !m_transferring
        && (mime->hasFormat(dockIconMimeType) || ShellFileOperations::validDropSources(mime));
}
QString DockFolderStack::dropDestination(QPointF point) const {
    const int index=entryAt(point);
    return index>=0&&m_entries[index].directory ? m_entries[index].path : m_path;
}
Qt::DropAction DockFolderStack::folderDropAction(const QDropEvent* event, const QString& target) {
    if (!event->mimeData()->hasFormat(dockIconMimeType))
        return ShellFileOperations::dropAction(event, target);
    const auto source = QString::fromUtf8(event->mimeData()->data(dockIconMimeType));
    return QDir::isAbsolutePath(source) && pathKey(source) != pathKey(target)
            && event->possibleActions().testFlag(Qt::LinkAction)
        ? Qt::LinkAction : Qt::IgnoreAction;
}
void DockFolderStack::dragEnterEvent(QDragEnterEvent* event) {
    if (!validDrop(event->mimeData())) { event->ignore(); return; }
    const auto action=folderDropAction(event,dropDestination(event->position()));
    if (action==Qt::IgnoreAction) event->ignore(); else { event->setDropAction(action); event->accept(); }
}
void DockFolderStack::dragMoveEvent(QDragMoveEvent* event) {
    if (!validDrop(event->mimeData())) { event->ignore(); return; }
    const int index=entryAt(event->position());
    if (index!=m_dropEntry) {
        m_dropEntry=index; m_springOpen.stop();
        if (index>=0&&m_entries[index].directory) m_springOpen.start();
        update();
    }
    const auto action=folderDropAction(event,dropDestination(event->position()));
    if (action==Qt::IgnoreAction) event->ignore(); else { event->setDropAction(action); event->accept(); }
}
void DockFolderStack::dragLeaveEvent(QDragLeaveEvent* event) {
    m_dropEntry=-1; m_springOpen.stop(); update(); event->accept();
}
void DockFolderStack::dropEvent(QDropEvent* event) {
    m_springOpen.stop(); m_dropEntry=-1;
    if (!validDrop(event->mimeData())) { event->ignore(); return; }
    const QString target=dropDestination(event->position());
    const auto action=folderDropAction(event,target);
    if (action==Qt::IgnoreAction) { event->ignore(); return; }
    if (action == Qt::LinkAction) {
        const auto source = QString::fromUtf8(event->mimeData()->data(dockIconMimeType));
        if (ApplicationCatalog::createDockShortcut(source, target)) {
            event->setDropAction(action);
            event->accept();
            reload();
        } else {
            event->ignore();
            QToolTip::showText(QCursor::pos(), QStringLiteral("无法创建快捷方式"), this);
        }
        return;
    }
    QStringList paths; for (const auto& url:event->mimeData()->urls()) paths.append(url.toLocalFile());
    const QPointer<DockFolderStack> guard(this);
    m_transferring=true; setDismissOnOutside(false);
    const auto result=ShellFileOperations::transfer(paths,target,action,winId());
    if (result.completed && (action != Qt::MoveAction || !result.skipped)) {
        event->setDropAction(action);
        event->accept();
    } else {
        event->ignore();
    }
    if (!guard) return;
    m_transferring=false; setDismissOnOutside(true);
    if (!result.error.isEmpty()) QToolTip::showText(QCursor::pos(),result.error,this);
    if (isVisible()) reload();
}
bool DockFolderStack::nativeEvent(const QByteArray& type,void* message,qintptr* result) {
    const auto* event=static_cast<MSG*>(message);
    if (event->message == WM_CANCELMODE && !m_dragging)
        stopGridGesture();
    if (event->message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(event->lParam), GET_Y_LPARAM(event->lParam)};
        ScreenToClient(event->hwnd, &point);
        const QPointF logical(point.x / devicePixelRatioF(), point.y / devicePixelRatioF());
        const bool blocksInput = m_expansion > 0 && !m_openPendingFrame &&
                                 !m_anchor.contains(mapToGlobal(logical.toPoint()));
        const bool hit = blocksInput && (m_view == View::Grid
            ? presentedFootprintContains(logical.toPoint())
            : entryAt(logical) >= 0 || fanFooterContains(logical));
        *result = hit ? HTCLIENT : HTTRANSPARENT;
        return true;
    }
    return ShellSurface::nativeEvent(type,message,result);
}

bool DockFolderStack::consumeAnchorDismissal() {
    const bool dismissed=m_anchorDismissClock.isValid()&&m_anchorDismissClock.elapsed()<pixels("dock.stack.anchorReplayMs");
    m_anchorDismissClock.invalidate(); return dismissed;
}
QRegion DockFolderStack::popupInkFootprint() const {
    QRegion footprint;
    if (!m_outgoingPage.isNull() && (m_waitingForNavigation || m_navigationProgress < 1)) {
        const qreal progress = m_waitingForNavigation ? 0 : m_navigationProgress;
        const QPoint offset(qRound(-m_navigationDirection * kFolderNavigationTravel * progress), 0);
        footprint = m_outgoingFootprint.translated(mapFromGlobal(m_outgoingBounds.topLeft()) + offset);
    }
    if (m_view != View::Fan)
        return footprint;
    for (int i = 0; i < qMin(m_rows, int(m_entries.size())); ++i)
        footprint += fanPresentation(i).mapRect(imageRect(i)).adjusted(-2, -2, 2, 2).toAlignedRect();
    if (m_expansion > 0 && m_rows > 0)
        footprint += fanPresentation(m_rows).mapRect(imageRect(m_rows)).adjusted(-2, -2, 2, 2).toAlignedRect();
    if (m_loading || !m_error.isEmpty() || m_entries.isEmpty()) {
        const QRectF status(m_content.center() - QPointF(72, 11), QSizeF(144, 22));
        footprint += status.toAlignedRect();
    }
    return footprint;
}

bool DockFolderStack::containsPopupPress(const QPoint& point) const {
    return !m_anchor.contains(point) && ShellSurface::containsPopupPress(point);
}

bool DockFolderStack::eventFilter(QObject* target,QEvent* event) {
    if (m_open && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && m_anchor.contains(mouse->globalPosition().toPoint())) {
            // The Dock toggles this stack on release, including during opening.
            return false;
        }
    }
    return ShellSurface::eventFilter(target,event);
}

qreal DockFolderStack::fanArcAngle(int index) const {
    // The reference fan places each item a half step into a circular arc.
    const qreal rise = (index + 0.5) * stackMetric("dock.stack.fanStep");
    return qAsin(rise / stackMetric("dock.stack.fanArcRadius"));
}
qreal DockFolderStack::fanAngle(int index) const {
    return qRadiansToDegrees(qAtan(m_fanBendScale * qTan(fanArcAngle(index))));
}
QTransform DockFolderStack::fanTransform(int index) const {
    const auto center=imageRect(index).center();
    QTransform result; result.translate(center.x(),center.y()); result.rotate(fanAngle(index));
    result.translate(-center.x(),-center.y()); return result;
}
QString DockFolderStack::fanFooterText() const {
    if (m_limited) return QStringLiteral("在文件资源管理器中查看更多");
    return m_entries.size()>m_rows ? QStringLiteral("文件资源管理器中还有 %1 个").arg(m_entries.size()-m_rows) : QStringLiteral("在文件资源管理器中打开");
}
bool DockFolderStack::fanFooterContains(QPointF point) const {
    return m_expansion > 0 && (m_footer.contains(fanLabelPresentation(m_rows).inverted().map(point))
        || imageRect(m_rows).contains(fanPresentation(m_rows).inverted().map(point)));
}

void DockFolderStack::updateFolderPreviews(const QVector<QPair<QString,QImage>>& folders) {
    QHash<QString,QImage> next;
    for (const auto& folder:folders) {
        if (next.size()>=pixels("dock.stack.previewCacheCount")) break;
        next.insert(folder.first,folder.second);
    }
    m_previewBases=next;
    const auto watched=m_previewFiles.directories();
    for (const auto& path : watched) {
        if (next.contains(path))
            continue;
        if (m_open && path == m_path && !m_files.directories().contains(path))
            m_files.addPath(path);
        m_previewFiles.removePath(path);
    }
    for (auto it=next.cbegin();it!=next.cend();++it) {
        if (!watched.contains(it.key())) m_previewFiles.addPath(it.key());
        queuePreview(it.key());
    }
}
void DockFolderStack::queuePreview(const QString& path) {
    if (!m_previewBases.contains(path)) return;
    const auto preference=preferences(path);
    const QString key = snapshotKey(path, preference.sort);
    if (m_previews.contains(key)||m_previewPending.contains(key)) return;
    m_previewPending.insert(key); m_previewQueue.enqueue({path,key,preference.sort,m_previewRevisions.value(path)}); startNextPreview();
}
void DockFolderStack::startNextPreview() {
    if (m_previewBusy||m_previewQueue.isEmpty()) return;
    const auto request=m_previewQueue.dequeue();
    const auto path=request.path; const auto sort=request.sort; const auto key=request.key;
    if (!m_previewBases.contains(path)) { m_previewPending.remove(key); startNextPreview(); return; }
    const auto cancel = m_previewCancel;
    const int size=pixels("dock.stack.previewPixels"), count=pixels("dock.stack.previewLayers");
    m_previewBusy=true;
    m_previewWorker.setFuture(QtConcurrent::run([path,key,sort,cancel,size,count,revision=request.revision]
                                                (QPromise<Preview>& promise) {
        Preview result{path, key, {}, {}, readDirectory(path, sort, cancel, 0), revision};
        // A cached listing can open the stack while shell thumbnail providers are still working.
        promise.addResult(result);
        QVector<QImage> images;
        for (auto& entry : result.snapshot.entries) {
            if (cancel->load()||images.size()>=count) break;
            entry.image = ShellFileOperations::fileImage(entry.path, size);
            auto image = entry.image.isNull() ? ShellFileOperations::fallbackImage(entry.directory) : entry.image;
            if (!image.isNull()) {
                images.append(image);
                result.entryPaths.insert(entry.path);
            }
        }
        if (images.isEmpty()) {
            promise.addResult(std::move(result));
            return;
        }
        result.image=QImage(size,size,QImage::Format_ARGB32_Premultiplied); result.image.fill(Qt::transparent);
        QPainter painter(&result.image); painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const qreal extent=size*stackMetric("dock.stack.previewImageRatio");
        const qreal step=size*stackMetric("dock.stack.previewLayerStep");
        for (int i=images.size()-1;i>=0;--i) {
            painter.save(); painter.translate(size/2.,size/2.-step*i); painter.rotate(stackMetric("dock.stack.previewRotation")*i);
            const auto fitted=images[i].size().scaled(QSize(qRound(extent),qRound(extent)),Qt::KeepAspectRatio);
            painter.drawImage(QRectF(-fitted.width()/2.,-fitted.height()/2.,fitted.width(),fitted.height()),images[i]);
            painter.restore();
        }
        painter.end();
        promise.addResult(std::move(result));
    }));
}
QImage DockFolderStack::previewIcon(const QString& path,const QImage& folder) const {
    const auto value=preferences(path);
    if (value.folderIcon) return folder;
    const auto* preview = m_previews.object(snapshotKey(path, value.sort));
    return preview && !preview->image.isNull() ? preview->image : folder;
}

QRectF DockFolderStack::scrollThumbRect() const {
    if (m_view!=View::Grid||m_loading) return {};
    const int totalRows=qCeil(qreal(m_entries.size())/m_columns);
    if (totalRows<=m_rows) return {};
    const qreal track=m_content.height();
    const qreal height=qMin(track,qMax(stackMetric("dock.stack.scrollMinimum"),track*m_rows/totalRows));
    const qreal maximum = maximumScroll();
    const qreal top = m_content.top() + (track - height) * qBound(0., m_scrollOffset / maximum, 1.);
    const qreal width=stackMetric("dock.stack.scrollWidth");
    return QRectF(m_panel.right()-stackMetric("dock.stack.scrollInset")-width,top,width,height);
}
