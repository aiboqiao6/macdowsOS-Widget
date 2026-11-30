#include "dockfolderstack.h"
#include "applicationcatalog.h"
#include "shellappearance.h"
#include "shellfileoperations.h"
#include "shellmotion.h"
#include "shellpreferences.h"
#include "ui/liquidglassmenu.h"
#include <QApplication>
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
#include <QScreen>
#include <QToolTip>
#include <QTextBoundaryFinder>
#include <QUrl>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>
#include <QSignalBlocker>
#include <QtMath>
#include <algorithm>
#include <qt_windows.h>
#include <windowsx.h>
namespace {
constexpr qreal kGridCollapsedScale = 0.00001;
constexpr qreal kGridClosingOpacity = 0.2;
constexpr int kGridParallelScreenInset = 30;
constexpr int kFanPreviewFadeLeadMs = 50;
constexpr int kFanPreviewFadeDurationMs = 100;

qreal stackMetric(const char* key) { return ShellAppearance::number(key); }
int pixels(const char* key) { return qRound(stackMetric(key)); }
QString pathKey(const QString& path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded(); }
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
    m_presentation.setStartValue(0.);
    m_presentation.setEndValue(1.);
    connect(&m_presentation, &QVariantAnimation::valueChanged, this, [this] {
        const qreal motionTime = qMin(1., qreal(m_presentation.currentTime()) / m_presentationMotionMs);
        const qreal progress = m_presentationCurve.valueForProgress(motionTime);
        const qreal target = m_open ? 1 : 0;
        m_expansion = m_expansionStart + progress * (target - m_expansionStart);
        if (m_view == View::Grid) {
            const qreal opacity = m_open ? 1. : kGridClosingOpacity;
            setWindowOpacity(m_gridOpacityStart + progress * (opacity - m_gridOpacityStart));
        }
        updatePresentation();
    });
    connect(&m_presentation, &QVariantAnimation::finished, this, [this] {
        if (!m_open)
            hide();
    });
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (!m_openPendingFrame)
            return;
        m_openPendingFrame = false;
        if (m_open)
            animatePresentation(true);
    });
    m_images.setMaxCost(pixels("dock.stack.imageCacheCount"));
    m_previews.setMaxCost(pixels("dock.stack.previewCacheCount"));
    m_previewCancel=std::make_shared<std::atomic_bool>(false);
    m_previewDelay.setSingleShot(true); m_previewDelay.setInterval(pixels("dock.stack.reloadDelayMs"));
    connect(&m_previewFiles,&QFileSystemWatcher::directoryChanged,this,[this](const QString& path) { m_changedPreviews.insert(path); m_previewDelay.start(); });
    connect(&m_previewDelay,&QTimer::timeout,this,[this] {
        const auto paths=m_changedPreviews; m_changedPreviews.clear();
        for (const auto& path:paths) {
            ++m_previewRevisions[path];
            for (int i=0;i<5;++i) m_previews.remove(pathKey(path)+QString::number(i));
            queuePreview(path);
        }
    });
    connect(&m_previewWorker,&QFutureWatcherBase::finished,this,[this] {
        m_previewBusy=false;
        const auto result=m_previewWorker.result(); m_previewPending.remove(result.key);
        if (m_previewBases.contains(result.path)) {
            if (result.revision==m_previewRevisions.value(result.path)) m_previews.insert(result.key,new Preview(result));
            else queuePreview(result.path);
        }
        if (visualChanged) visualChanged();
        startNextPreview();
    });
    m_reloadDelay.setSingleShot(true);
    m_reloadDelay.setInterval(pixels("dock.stack.reloadDelayMs"));
    connect(&m_reloadDelay, &QTimer::timeout, this, [this] { if (isOpen()) reload(); });
    connect(&m_files, &QFileSystemWatcher::directoryChanged, &m_reloadDelay, qOverload<>(&QTimer::start));
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        m_scanBusy=false;
        const auto snapshot = m_scan.result();
        if (m_pendingScan) { startScan(); return; }
        if (snapshot.generation != m_generation || !m_open) return;
        m_loading = false; m_entries = snapshot.entries; m_error = snapshot.error; m_limited = snapshot.limited;
        m_selected = -1; m_firstRow = 0;
        m_view = m_dropBrowsing?View::Grid:m_preferences.view;
        if (!m_history.isEmpty()) m_view=View::Grid;
        if (m_view == View::Automatic) m_view = m_dockPosition == 0
            && m_entries.size() <= pixels("dock.stack.fanCapacity") ? View::Fan : View::Grid;
        if (m_dockPosition != 0 && m_view == View::Fan) m_view = View::Grid;
        if (m_view == View::List) { showList(); return; }
        const bool opening = !isVisible();
        if (opening) {
            m_expansion = m_dropBrowsing || !ShellMotion::duration(
                m_view == View::Fan ? "dock.stack.fanOpenMs" : "dock.stack.gridOpenMs") ? 1 : 0;
            m_openPendingFrame = m_expansion == 0;
            // Draw the fan into a fully opaque window so its first animated
            // frame does not switch the native window's blending mode.
            setWindowOpacity(m_view == View::Fan ? 1 : m_expansion);
        }
        arrange();
        requestImages();
    });
    connect(&m_imageWorker, &QFutureWatcherBase::finished, this, [this] {
        m_imageBusy=false;
        const auto result = m_imageWorker.result();
        if (result.generation == m_generation) {
            for (const auto& image : result.images) m_images.insert(image.first, new QImage(image.second));
            update();
        }
        if (isVisible()) requestImages();
    });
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
void DockFolderStack::openFolder(const QString& path, const QRect& anchor, int position, bool forDrop) {
    closeStack(false);
    m_open = true;
    m_dropBrowsing=forDrop;
    m_root = QDir::cleanPath(path); m_path = m_root; m_anchor = anchor; m_dockPosition = position;
    m_history.clear(); m_wheelRemainder=0; m_preferences = preferences(m_root);
    m_view = !forDrop&&m_preferences.view==View::List?View::List:View::Grid;
    setAccessibleName(QFileInfo(path).fileName());
    if (m_view == View::List) { showList(); return; }
    m_entries.clear(); m_images.clear(); m_error.clear(); m_loading = true;
    reload();
}
void DockFolderStack::closeStack(bool animate) {
    if (!isOpen() && animate)
        return;
    m_open = false;
    m_openPendingFrame = false;
    m_typeAhead.clear();
    m_typeAheadClock.invalidate();
    if (m_list) { m_list->hide(); m_list->deleteLater(); m_list=nullptr; }
    if (m_context) m_context->hide();
    ++m_generation;
    if (m_cancel) m_cancel->store(true);
    m_pendingScan = false;
    m_springOpen.stop(); m_reloadDelay.stop();
    if (animate && !m_dropBrowsing && isVisible()) {
        animatePresentation(false);
    } else {
        m_presentation.stop();
        hide();
    }
}

void DockFolderStack::animatePresentation(bool opening) {
    m_presentation.stop();
    const char* duration = m_view == View::Fan
        ? (opening ? "dock.stack.fanOpenMs" : "dock.stack.fanCloseMs")
        : (opening ? "dock.stack.gridOpenMs" : "dock.stack.gridCloseMs");
    const qreal target = opening ? 1 : 0;
    const int time = ShellMotion::duration(duration, qAbs(target - m_expansion));
    if (!time) {
        m_expansion = target;
        if (opening) {
            setWindowOpacity(1);
            updatePresentation();
        } else {
            hide();
        }
        return;
    }
    m_expansionStart = m_expansion;
    m_gridOpacityStart = windowOpacity();
    m_presentationMotionMs = time;
    m_presentationCurve = ShellMotion::curve(m_view == View::Fan ? "dockFan" : "dockGrid");
    int totalTime = time;
    if (m_view == View::Fan && !opening) {
        m_fanPreviewPaths.clear();
        if (!m_preferences.folderIcon) {
            const auto key = pathKey(m_root) + QString::number(int(m_preferences.sort));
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

void DockFolderStack::reload() {
    ++m_generation;
    if (m_cancel) m_cancel->store(true);
    m_loading = true; m_error.clear(); m_images.clear();
    m_pressedEntry=-1; m_keyboard=-1; m_hits.clear();
    m_typeAhead.clear();
    m_typeAheadClock.invalidate();
    m_preferences = preferences(m_root);
    if (m_scanBusy) { m_pendingScan = true; update(); return; }
    startScan();
}
void DockFolderStack::startScan() {
    m_pendingScan = false;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const auto path = m_path; const auto sort = m_preferences.sort;
    const auto cancel = m_cancel; const auto generation = m_generation;
    if (!m_files.directories().isEmpty()) m_files.removePaths(m_files.directories());
    m_files.addPath(path);
    m_scanBusy=true;
    m_scan.setFuture(QtConcurrent::run([path, sort, cancel, generation] {
        return readDirectory(path, sort, cancel, generation);
    }));
    update();
}
DockFolderStack::Snapshot DockFolderStack::readDirectory(const QString& path, Sort sort,
    const std::shared_ptr<std::atomic_bool>& cancel, quint64 generation) {
    Snapshot result; result.generation = generation;
    const QFileInfo directory(path);
    if (!directory.exists() || !directory.isDir() || !directory.isReadable()) {
        result.error = QStringLiteral("无法读取此文件夹"); return result;
    }
    QDirIterator iterator(path, QDir::AllEntries | QDir::NoDotAndDotDot);
    QElapsedTimer elapsed; elapsed.start();
    const int maximum = pixels("dock.stack.maximumEntries"), deadline = pixels("dock.stack.scanBudgetMs");
    while (iterator.hasNext() && !cancel->load()) {
        if (result.entries.size() >= maximum || elapsed.elapsed() >= deadline) { result.limited = true; break; }
        iterator.next(); const auto file = iterator.fileInfo();
        result.entries.append({file.absoluteFilePath(), file.fileName(), file.suffix().toCaseFolded(),
                               file.lastModified(), file.birthTime(), file.isDir()});
    }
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
    const QRect hostBounds = m_view == View::Grid && !m_dropBrowsing
        ? bounds.united(collapseBounds) : bounds;
    const QPoint popupOffset = bounds.topLeft() - hostBounds.topLeft();
    m_panel = QRectF(popupOffset, bounds.size()).adjusted(border, border, -border, -border);
    if (m_dockPosition==0) m_panel.adjust(0,0,0,-pointerDepth);
    else if (m_dockPosition==1) m_panel.adjust(pointerDepth,0,0,0);
    else m_panel.adjust(0,0,-pointerDepth,0);
    m_content = m_view==View::Fan ? QRectF(QPointF{},bounds.size())
        : QRectF(m_panel.left()+margin,m_panel.top()+header,qMax(qreal(1),m_panel.width()-2*margin),qMax(qreal(1),m_panel.height()-header-footer));
    m_back = QRectF(m_panel.left()+margin,m_panel.top(),stackMetric("dock.stack.backWidth"),header);
    m_footer = QRectF(m_panel.left()+margin,m_panel.bottom()-footer,m_panel.width()-2*margin,footer);
    setFixedSize(hostBounds.size());
    move(hostBounds.topLeft());
    if (m_view == View::Fan) {
        setWindowOpacity(1);
        m_footer = fanLabelRect(m_rows);
    }
    while (m_labelObjects.size() < m_rows + 1)
        m_labelObjects.append(addGlassObject({}, {}));
    if (m_overflowObject < 0)
        m_overflowObject = addGlassObject({}, {});
    m_images.setMaxCost(qMax(pixels("dock.stack.imageCacheCount"), m_columns * m_rows + pixels("dock.stack.imageBatchCount")));
    updatePresentation();
    buildHits();
    present(hostBounds, !isVisible());
}

void DockFolderStack::updatePresentation() {
    const bool grid = m_view != View::Fan;
    const bool fanVisible = !grid && m_expansion > 0;
    setGlassObjectVisible(0, grid && m_expansion > 0);
    const qreal scale = gridPresentation().m11();
    setSurfaceRect(gridPresentation().mapRect(m_panel), stackMetric("dock.stack.radius") * scale);
    if (m_view!=View::Fan) {
        const auto side=m_dockPosition==0 ? PointerSide::Bottom : m_dockPosition==1 ? PointerSide::Left : PointerSide::Right;
        const qreal edgeLength=m_dockPosition==0?m_panel.width():m_panel.height();
        const qreal pointerWidth=qMin(stackMetric("dock.stack.pointerWidth"),qMax(qreal(0),edgeLength-2*stackMetric("dock.stack.radius")));
        const qreal limit=qMax(qreal(0),edgeLength/2-stackMetric("dock.stack.radius")-pointerWidth/2);
        const auto localAnchor=mapFromGlobal(m_anchor.center());
        const qreal offset=m_dockPosition==0?localAnchor.x()-m_panel.center().x():localAnchor.y()-m_panel.center().y();
        setGlassObjectPointer(0, side, qBound(-limit, offset, limit) * scale, pointerWidth * scale,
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
    setGlassObjectVisible(m_overflowObject, fanVisible);
    if (fanVisible) {
        const auto base = imageRect(m_rows);
        const auto transform = fanPresentation(m_rows);
        const auto icon = QRectF(QPointF(), base.size() * qHypot(transform.m11(), transform.m12()));
        const auto center = transform.map(base.center());
        setGlassObjectGeometry(m_overflowObject, center - icon.center(), icon.size());
        setGlassObjectCornerRadius(m_overflowObject, icon.width() / 2);
    }
    update();
}
QRectF DockFolderStack::cellRect(int index) const {
    if (index < 0 || index >= m_entries.size()) return {};
    if (m_view == View::Fan) return index<m_rows ? fanTransform(index).mapRect(imageRect(index).united(fanLabelRect(index))) : QRectF{};
    const int relative = index - m_firstRow * m_columns;
    if (relative < 0 || relative >= m_rows*m_columns) return {};
    const qreal width = m_content.width() / m_columns;
    const qreal height = m_content.height() / m_rows;
    return QRectF(m_content.left() + (relative % m_columns) * width,
                  m_content.top() + (relative / m_columns) * height, width, height);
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
    const auto image = imageRect(index);
    if (image.isEmpty()) return {};
    QFont textFont = font(); textFont.setPixelSize(pixels("dock.stack.font"));
    const qreal maximum = qMax(qreal(1), image.left() - stackMetric("dock.stack.fanLabelGap") - stackMetric("dock.stack.margin"));
    const qreal labelWidth = qMin(maximum, QFontMetricsF(textFont).horizontalAdvance(index==m_rows?fanFooterText():m_entries[index].name) + 2*stackMetric("dock.stack.fanLabelPadding"));
    return QRectF(image.left() - stackMetric("dock.stack.fanLabelGap") - labelWidth,
        image.center().y() - stackMetric("dock.stack.fanLabelHeight")/2, labelWidth, stackMetric("dock.stack.fanLabelHeight"));
}
void DockFolderStack::buildHits() {
    m_hits.clear();
    if (!m_history.isEmpty()) addHit(m_back, "back", QStringLiteral("返回"), [this] { const auto path=m_history.takeLast(); m_path=path; reload(); });
    for (int i=0; i<m_entries.size(); ++i) {
        const auto bounds = cellRect(i);
        if (!bounds.isEmpty()) addHit(m_view==View::Grid?bounds.intersected(m_content):bounds, QString::number(i), m_entries[i].name, [this,i] { activate(i); });
    }
    if (m_view == View::Fan || m_limited)
        addHit(m_footer, "finder", QStringLiteral("在访达中打开"), [this] { openInFinder(m_path); });
}
void DockFolderStack::requestImages() {
    if (!isVisible() || m_loading || m_imageBusy) return;
    QStringList pending;
    for (int i=0; i<m_entries.size(); ++i) {
        if (!m_entries[i].directory && !cellRect(i).isEmpty() && !m_images.contains(m_entries[i].path))
            pending.append(m_entries[i].path);
        if (pending.size() >= pixels("dock.stack.imageBatchCount")) break;
    }
    if (pending.isEmpty()) return;
    const int size = qRound(stackMetric(m_view==View::Fan?"dock.stack.fanIconSize":"dock.stack.iconSize") * devicePixelRatioF());
    const auto generation=m_generation; const auto cancel=m_cancel;
    m_imageBusy=true;
    m_imageWorker.setFuture(QtConcurrent::run([pending,size,generation,cancel] {
        Images result; result.generation=generation;
        for (const auto& path : pending) {
            if (cancel && cancel->load()) break;
            result.images.append({path, ShellFileOperations::fileImage(path,size)});
        }
        return result;
    }));
}
void DockFolderStack::paintOverlay(QPainter& painter) {
    const bool fan = m_view == View::Fan;
    const bool fanClosing = fan && !m_open && m_presentation.state() == QAbstractAnimation::Running;
    const qreal fanIconOpacity = fanClosing ? 1 - qBound(0.,
        (m_presentation.currentTime() - m_fanFadeStartMs) / m_fanFadeDurationMs, 1.) : 1;
    if (m_expansion <= 0 && (!fanClosing || fanIconOpacity <= 0))
        return;
    painter.setRenderHint(QPainter::Antialiasing);
    if (!fan)
        painter.setWorldTransform(gridPresentation(), true);
    const int fontSize = pixels("dock.stack.font");
    if (m_view != View::Fan) {
        const QString title = QFileInfo(m_path).fileName().isEmpty() ? QDir::toNativeSeparators(m_path) : QFileInfo(m_path).fileName();
        label(painter, QRectF(m_back.right(),m_panel.top(),qMax(qreal(1),m_panel.width()-2*(stackMetric("dock.stack.margin")+m_back.width())),m_back.height()),
              title, pixels("dock.stack.titleFont"), false, {}, Qt::AlignCenter);
        if (!m_history.isEmpty()) label(painter,m_back,QStringLiteral("‹"),pixels("dock.stack.backFont"),false,{},Qt::AlignCenter);
    }
    if (m_loading || !m_error.isEmpty() || m_entries.isEmpty()) {
        const auto text = m_loading ? QStringLiteral("正在读取…") : !m_error.isEmpty() ? m_error : QStringLiteral("文件夹为空");
        label(painter,m_content,text,fontSize,false,mutedInk(),Qt::AlignCenter);
    }
    painter.save(); painter.setClipRect(m_content);
    QFont textFont=font(); textFont.setPixelSize(fontSize);
    const QFontMetrics metrics(textFont);
    const int count = fan ? qMin(m_rows, int(m_entries.size())) : int(m_entries.size());
    for (int offset = 0; !m_loading && offset < count; ++offset) {
        const int i = fan ? count - offset - 1 : offset;
        const auto cell=cellRect(i);
        if (cell.isEmpty()) continue;
        const auto image=imageRect(i);
        painter.save();
        if (m_view==View::Fan) painter.setWorldTransform(fanPresentation(i),true);
        if (m_selected == i || m_dropEntry == i) {
            painter.save();
            if (fan) painter.setWorldTransform(fanLabelPresentation(i));
            QColor selected=ShellPreferences::instance()->accent();
            selected.setAlphaF(stackMetric("dock.stack.selectionOpacity") * (fan ? m_expansion : 1));
            painter.setPen(Qt::NoPen); painter.setBrush(selected);
            const auto highlight=m_view==View::Fan ? fanLabelRect(i) : cell.adjusted(stackMetric("dock.stack.selectionInset"),stackMetric("dock.stack.selectionInset"),-stackMetric("dock.stack.selectionInset"),-stackMetric("dock.stack.selectionInset"));
            painter.drawRoundedRect(highlight,stackMetric("dock.stack.selectionRadius"),stackMetric("dock.stack.selectionRadius"));
            painter.restore();
        }
        if (fanClosing) {
            const bool inPreview = m_fanPreviewPaths.contains(m_entries[i].path);
            painter.setOpacity(inPreview ? (m_expansion > 0 ? 1 : 0) : fanIconOpacity);
        }
        static const QImage folderIcon(QStringLiteral(":/icons/entity-folder.png"));
        const auto* cached = m_entries[i].directory ? &folderIcon : m_images.object(m_entries[i].path);
        if (cached && !cached->isNull()) {
            const auto fitted=cached->size().scaled(image.size().toSize(),Qt::KeepAspectRatio);
            const QRectF target(image.center()-QPointF(fitted.width()/2.,fitted.height()/2.),fitted);
            painter.drawImage(target,*cached);
        } else {
            glyph(painter,image,m_entries[i].directory ? "folder" : "document",mutedInk());
        }
        const qreal nameTop = image.bottom() + stackMetric("dock.stack.nameGap");
        const qreal nameInset = stackMetric("dock.stack.nameInset");
        const auto nameRect = m_view == View::Fan
            ? fanLabelRect(i).adjusted(stackMetric("dock.stack.fanLabelPadding"), 0, -stackMetric("dock.stack.fanLabelPadding"), 0)
            : QRectF(cell.left() + nameInset, nameTop, cell.width() - 2 * nameInset,
                     qMin(m_nameHeight, cell.bottom() - nameTop));
        const QString name=metrics.elidedText(m_entries[i].name,Qt::ElideMiddle,qMax(1,qRound(nameRect.width())));
        if (fan) {
            painter.setWorldTransform(fanLabelPresentation(i));
            painter.setOpacity(m_expansion);
        }
        label(painter,nameRect,name,fontSize,false,{},Qt::AlignCenter);
        painter.restore();
    }
    painter.restore();
    if (fan && m_expansion > 0) {
        painter.save(); painter.setWorldTransform(fanPresentation(m_rows),true);
        label(painter,imageRect(m_rows),QStringLiteral("↗"),pixels("dock.stack.fanArrowFont"),true,{},Qt::AlignCenter);
        painter.setWorldTransform(fanLabelPresentation(m_rows));
        painter.setOpacity(m_expansion);
        label(painter,m_footer,fanFooterText(),fontSize,false,{},Qt::AlignCenter);
        painter.restore();
    } else if (!fan && m_limited) {
        label(painter, m_footer, QStringLiteral("更多项目，请在访达中打开  ↗"),
              fontSize, false, {}, Qt::AlignCenter);
    }
    if (m_view==View::Grid && qCeil(qreal(m_entries.size())/m_columns)>m_rows) {
        painter.setPen(Qt::NoPen); painter.setBrush(mutedInk());
        const auto thumb=scrollThumbRect();
        painter.drawRoundedRect(thumb,thumb.width()/2,thumb.width()/2);
    }
}
void DockFolderStack::resizeEvent(QResizeEvent* event) {
    ShellSurface::resizeEvent(event);
    updatePresentation();
}
void DockFolderStack::hideEvent(QHideEvent* event) {
    m_open = false;
    m_openPendingFrame = false;
    m_presentation.stop();
    m_expansion = 1;
    setWindowOpacity(1);
    ++m_generation; if (m_cancel) m_cancel->store(true); m_pendingScan=false;
    m_reloadDelay.stop(); m_springOpen.stop();
    m_dropEntry=-1; m_pressedEntry=-1; m_scrollPressed=false; m_scrollDragging=false;
    if (!m_files.directories().isEmpty()) m_files.removePaths(m_files.directories());
    ShellSurface::hideEvent(event);
}
int DockFolderStack::entryAt(QPointF point) const {
    if (m_loading || (m_view==View::Grid&&!m_content.contains(point))) return -1;
    for (int i=0; i<m_entries.size(); ++i) {
        const auto bounds=cellRect(i);
        if (m_view==View::Fan) {
            if (i>=m_rows) continue;
            const auto local=fanTransform(i).inverted().map(point);
            if (imageRect(i).contains(local)||fanLabelRect(i).contains(local)) return i;
        } else if (bounds.contains(point)) return i;
    }
    return -1;
}
void DockFolderStack::mousePressEvent(QMouseEvent* event) {
    const auto thumb=scrollThumbRect();
    const QRectF track(thumb.center().x()-stackMetric("dock.stack.scrollHitWidth")/2,m_content.top(),stackMetric("dock.stack.scrollHitWidth"),m_content.height());
    if (event->button()==Qt::LeftButton&&!thumb.isEmpty()&&track.contains(event->position())) {
        m_scrollPressed=true;
        if (!thumb.contains(event->position())&&ShellPreferences::instance()->value("shell/scrollClick").toInt()==0) {
            const int maximum=qMax(0,qCeil(qreal(m_entries.size())/m_columns)-m_rows);
            m_firstRow=qBound(0,m_firstRow+(event->position().y()<thumb.top()?-m_rows:m_rows),maximum);
            buildHits(); requestImages(); update();
        } else {
            m_scrollDragging=true; m_scrollGrab=thumb.contains(event->position())?event->position().y()-thumb.top():thumb.height()/2;
            mouseMoveEvent(event);
        }
        event->accept(); return;
    }
    m_pressedFooter=m_view==View::Fan&&fanFooterContains(event->position());
    m_pressGeneration=m_generation;
    m_press=event->position().toPoint(); m_pressedEntry=entryAt(event->position());
    if (event->button()==Qt::LeftButton && m_pressedEntry>=0) { m_selected=m_pressedEntry; update(); }
    ShellSurface::mousePressEvent(event);
}
void DockFolderStack::mouseMoveEvent(QMouseEvent* event) {
    if (m_scrollDragging) {
        const auto thumb=scrollThumbRect();
        const int maximum=qMax(0,qCeil(qreal(m_entries.size())/m_columns)-m_rows);
        const qreal extent=qMax(qreal(1),m_content.height()-thumb.height());
        m_firstRow=qRound(qBound(qreal(0),(event->position().y()-m_scrollGrab-m_content.top())/extent,qreal(1))*maximum);
        buildHits(); requestImages(); update(); event->accept(); return;
    }
    m_lastPointer=event->position();
    if (m_pressedEntry>=0 && event->buttons().testFlag(Qt::LeftButton) && !m_dragging
        && (event->position().toPoint()-m_press).manhattanLength()>=QApplication::startDragDistance()) {
        const auto entry=m_entries.value(m_pressedEntry); m_pressedEntry=-1;
        if (!QFileInfo::exists(entry.path)) { reload(); return; }
        const QPointer<DockFolderStack> guard(this);
        m_dragging=true; setDismissOnOutside(false);
        auto* drag=new QDrag(this); auto* mime=new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(entry.path)}); drag->setMimeData(mime);
        if (const auto* image=m_images.object(entry.path)) {
            const auto pixmap=QPixmap::fromImage(*image).scaled(pixels("dock.stack.dragIconSize"),pixels("dock.stack.dragIconSize"),Qt::KeepAspectRatio,Qt::SmoothTransformation);
            drag->setPixmap(pixmap); drag->setHotSpot(QPoint(pixmap.width()/2,pixmap.height()/2));
        }
        drag->exec(Qt::CopyAction|Qt::MoveAction,Qt::CopyAction);
        if (!guard) return;
        drag->deleteLater(); m_dragging=false; setDismissOnOutside(true); closeStack();
        return;
    }
    ShellSurface::mouseMoveEvent(event);
}
void DockFolderStack::mouseReleaseEvent(QMouseEvent* event) {
    if (m_scrollPressed) { m_scrollPressed=false; m_scrollDragging=false; event->accept(); return; }
    if (!m_dragging && m_pressGeneration==m_generation) {
        if (m_view==View::Fan) {
            const int index=entryAt(event->position());
            if (event->button()==Qt::LeftButton && index>=0 && index==m_pressedEntry) activate(index);
            else if (event->button()==Qt::LeftButton&&m_pressedFooter&&fanFooterContains(event->position())) openInFinder(m_path);
        } else ShellSurface::mouseReleaseEvent(event);
    }
    m_pressedEntry=-1;
}
void DockFolderStack::activate(int index) {
    if (m_transferring || index<0 || index>=m_entries.size()) return;
    const auto entry=m_entries[index];
    if (entry.directory) { navigate(entry.path); return; }
    closeStack();
    if (m_apps) m_apps->launch(entry.path);
}
void DockFolderStack::openInFinder(const QString& path) {
    closeStack();
    if (m_apps) m_apps->launch("builtin:finder",{path});
}
void DockFolderStack::navigate(const QString& path) {
    m_history.append(m_path); m_path=path; m_firstRow=0; m_selected=-1;
    m_view=View::Grid; m_entries.clear(); m_loading=true;
    arrange(); reload();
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
    if (event->key()==Qt::Key_Escape) { closeStack(); return; }
    if (!m_open || m_openPendingFrame || m_presentation.state() == QAbstractAnimation::Running) {
        event->accept();
        return;
    }
    const int capacity = m_view == View::Fan ? qMin(m_rows, int(m_entries.size())) : int(m_entries.size());
    if (!capacity || !handleTypeAhead(*event, capacity)) {
        if (event->key() == Qt::Key_Backspace
            || (event->key() == Qt::Key_Left && event->modifiers().testFlag(Qt::AltModifier))) {
            if (!m_history.isEmpty()) {
                m_path = m_history.takeLast();
                m_entries.clear();
                reload();
            }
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
            const int row=m_selected/m_columns;
            if (row<m_firstRow) m_firstRow=row;
            else if (row>=m_firstRow+m_rows) m_firstRow=row-m_rows+1;
        }
        buildHits(); requestImages(); update();
    }
    event->accept();
}
void DockFolderStack::wheelEvent(QWheelEvent* event) {
    if (m_view!=View::Grid) { event->ignore(); return; }
    const qreal delta=event->pixelDelta().isNull() ? event->angleDelta().y()*stackMetric("dock.stack.wheelRows")/120 : event->pixelDelta().y()/stackMetric("dock.stack.cellHeight");
    if (qFuzzyIsNull(delta)) { event->ignore(); return; }
    m_wheelRemainder+=delta;
    const int rows=int(m_wheelRemainder);
    if (!rows) { event->accept(); return; }
    m_wheelRemainder-=rows;
    const int maximum=qMax(0,qCeil(qreal(m_entries.size())/m_columns)-m_rows);
    m_firstRow=qBound(0,m_firstRow-rows,maximum);
    if (m_firstRow==0||m_firstRow==maximum) m_wheelRemainder=0;
    buildHits(); requestImages(); update(); event->accept();
}
void DockFolderStack::contextMenuEvent(QContextMenuEvent* event) {
    if (m_transferring) return;
    if (!m_context) m_context=new LiquidGlassMenu(font(),this,LiquidGlassMenu::Presentation::Dock);
    m_context->clear();
    const int index=entryAt(event->pos());
    if (index>=0) {
        const auto entry=m_entries[index];
        connect(m_context->addAction(QStringLiteral("打开")),&QAction::triggered,this,[this,entry] {
            QTimer::singleShot(0,this,[this,entry] {
                if (entry.directory) navigate(entry.path);
                else { closeStack(); if (m_apps) m_apps->launch(entry.path); }
            });
        });
        connect(m_context->addAction(QStringLiteral("在访达中显示")),&QAction::triggered,this,[this,entry] {
            QTimer::singleShot(0,this,[this,entry] { openInFinder(entry.directory ? entry.path : QFileInfo(entry.path).absolutePath()); });
        });
    } else {
        populatePreferences(m_context,m_root,[guard=QPointer<DockFolderStack>(this)] { if (guard&&guard->isVisible()) guard->reload(); });
        m_context->addSeparator();
        connect(m_context->addAction(QStringLiteral("在访达中打开")),&QAction::triggered,this,[this] {
            QTimer::singleShot(0,this,[this] { openInFinder(m_path); });
        });
    }
    m_context->popup(event->globalPos());
}
void DockFolderStack::populateList(LiquidGlassMenu* menu,const QString& path,int depth) {
    for (auto* action:menu->actions()) if (action->menu()) action->menu()->deleteLater();
    menu->clear();
    if (menu != m_list)
        menu->addAction(QStringLiteral("正在读取…"))->setEnabled(false);
    auto* watcher=new QFutureWatcher<Snapshot>(menu);
    const auto cancel=std::make_shared<std::atomic_bool>(false);
    connect(menu,&QObject::destroyed,[cancel] { cancel->store(true); });
    connect(menu,&QMenu::aboutToHide,watcher,[cancel] { cancel->store(true); });
    const auto sort=m_preferences.sort;
    connect(watcher,&QFutureWatcherBase::finished,menu,[this,menu,watcher,path,depth,cancel] {
        const auto result=watcher->result(); watcher->deleteLater();
        if (cancel->load()) return;
        menu->clear();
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
                    if (child->property("stackRequested").toBool()) return;
                    child->setProperty("stackRequested",true); populateList(child,path,depth+1);
                });
            } else {
                auto* action=menu->addAction(escapedMenuText(entry.name));
                if (!entry.image.isNull()) action->setIcon(QIcon(QPixmap::fromImage(entry.image)));
                action->setToolTip(QDir::toNativeSeparators(entry.path));
                connect(action,&QAction::triggered,this,[this,entry] {
                    QTimer::singleShot(0,this,[this,entry] {
                        closeStack();
                        if (m_apps) entry.directory ? m_apps->launch("builtin:finder",{entry.path}) : m_apps->launch(entry.path);
                    });
                });
            }
        }
        if (result.entries.isEmpty()) menu->addAction(result.error.isEmpty()?QStringLiteral("文件夹为空"):result.error)->setEnabled(false);
        if (result.limited || result.entries.size()>maximum) menu->addAction(QStringLiteral("更多项目…"))->setEnabled(false);
        menu->addSeparator();
        auto* options=new LiquidGlassMenu(font(),menu); options->setTitle(QStringLiteral("选项")); menu->addMenu(options);
        populatePreferences(options,m_root,{});
        auto* open=menu->addAction(QStringLiteral("在访达中打开"));
        connect(open,&QAction::triggered,this,[this,path] { QTimer::singleShot(0,this,[this,path] { openInFinder(path); }); });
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
    return !m_transferring&&ShellFileOperations::validDropSources(mime);
}
QString DockFolderStack::dropDestination(QPointF point) const {
    const int index=entryAt(point);
    return index>=0&&m_entries[index].directory ? m_entries[index].path : m_path;
}
Qt::DropAction DockFolderStack::dropAction(const QDropEvent* event,const QString& target) const {
    return ShellFileOperations::dropAction(event,target);
}
void DockFolderStack::dragEnterEvent(QDragEnterEvent* event) {
    if (!validDrop(event->mimeData())) { event->ignore(); return; }
    const auto action=dropAction(event,dropDestination(event->position()));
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
    const auto action=dropAction(event,dropDestination(event->position()));
    if (action==Qt::IgnoreAction) event->ignore(); else { event->setDropAction(action); event->accept(); }
}
void DockFolderStack::dragLeaveEvent(QDragLeaveEvent* event) {
    m_dropEntry=-1; m_springOpen.stop(); update(); event->accept();
}
void DockFolderStack::dropEvent(QDropEvent* event) {
    m_springOpen.stop(); m_dropEntry=-1;
    if (!validDrop(event->mimeData())) { event->ignore(); return; }
    const QString target=dropDestination(event->position());
    const auto action=dropAction(event,target);
    if (action==Qt::IgnoreAction) { event->ignore(); return; }
    QStringList paths; for (const auto& url:event->mimeData()->urls()) paths.append(url.toLocalFile());
    const QPointer<DockFolderStack> guard(this);
    m_transferring=true; setDismissOnOutside(false);
    const auto result=ShellFileOperations::transfer(paths,target,action,winId());
    if (result.completed && (action != Qt::MoveAction || result.skippedPaths.isEmpty())) {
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
    if (event->message == WM_NCHITTEST &&
        (!m_open || m_openPendingFrame || m_presentation.state() == QAbstractAnimation::Running)) {
        *result = HTTRANSPARENT;
        return true;
    }
    if (event->message == WM_NCHITTEST && m_view == View::Grid) {
        // WM_NCHITTEST uses physical pixels. Check the popup in client coordinates.
        POINT point{GET_X_LPARAM(event->lParam), GET_Y_LPARAM(event->lParam)};
        ScreenToClient(event->hwnd, &point);
        const QPointF logical(point.x / devicePixelRatioF(), point.y / devicePixelRatioF());
        const QRectF popup(mapFromGlobal(m_popupBounds.topLeft()), m_popupBounds.size());
        if (!popup.contains(logical)) {
            *result = HTTRANSPARENT;
            return true;
        }
    }
    if (m_view==View::Fan&&event->message==WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(event->lParam),GET_Y_LPARAM(event->lParam)};
        ScreenToClient(event->hwnd,&point);
        const QPointF logical(point.x/devicePixelRatioF(),point.y/devicePixelRatioF());
        *result=entryAt(logical)>=0||fanFooterContains(logical)?HTCLIENT:HTTRANSPARENT;
        return true;
    }
    return ShellSurface::nativeEvent(type,message,result);
}

bool DockFolderStack::consumeAnchorDismissal() {
    const bool dismissed=m_anchorDismissClock.isValid()&&m_anchorDismissClock.elapsed()<pixels("dock.stack.anchorReplayMs");
    m_anchorDismissClock.invalidate(); return dismissed;
}
bool DockFolderStack::containsPopupPress(const QPoint& point) const {
    return m_view == View::Grid ? m_popupBounds.contains(point) : ShellSurface::containsPopupPress(point);
}

bool DockFolderStack::eventFilter(QObject* target,QEvent* event) {
    if (isOpen()&&event->type()==QEvent::MouseButtonPress) {
        const auto* mouse=static_cast<QMouseEvent*>(event);
        if (mouse->button()==Qt::LeftButton&&m_anchor.contains(mouse->globalPosition().toPoint())) m_anchorDismissClock.restart();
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
    if (m_limited) return QStringLiteral("在访达中查看更多");
    return m_entries.size()>m_rows ? QStringLiteral("“访达”中还有%1个").arg(m_entries.size()-m_rows) : QStringLiteral("在访达中打开");
}
bool DockFolderStack::fanFooterContains(QPointF point) const {
    const auto local=fanTransform(m_rows).inverted().map(point);
    return m_footer.contains(local)||imageRect(m_rows).contains(local);
}

void DockFolderStack::updateFolderPreviews(const QVector<QPair<QString,QImage>>& folders) {
    QHash<QString,QImage> next;
    for (const auto& folder:folders) {
        if (next.size()>=pixels("dock.stack.previewCacheCount")) break;
        next.insert(folder.first,folder.second);
    }
    m_previewBases=next;
    const auto watched=m_previewFiles.directories();
    for (const auto& path:watched) if (!next.contains(path)) m_previewFiles.removePath(path);
    for (auto it=next.cbegin();it!=next.cend();++it) {
        if (!watched.contains(it.key())) m_previewFiles.addPath(it.key());
        queuePreview(it.key());
    }
}
void DockFolderStack::queuePreview(const QString& path) {
    if (!m_previewBases.contains(path)) return;
    const auto preference=preferences(path);
    if (preference.folderIcon) { if (visualChanged) visualChanged(); return; }
    const QString key=pathKey(path)+QString::number(int(preference.sort));
    if (m_previews.contains(key)||m_previewPending.contains(key)) return;
    m_previewPending.insert(key); m_previewQueue.enqueue({path,key,preference.sort,m_previewRevisions.value(path)}); startNextPreview();
}
void DockFolderStack::startNextPreview() {
    if (m_previewBusy||m_previewQueue.isEmpty()) return;
    const auto request=m_previewQueue.dequeue();
    const auto path=request.path; const auto sort=request.sort; const auto key=request.key;
    if (!m_previewBases.contains(path)) { m_previewPending.remove(key); startNextPreview(); return; }
    const auto base=m_previewBases.value(path); const auto cancel=m_previewCancel;
    const int size=pixels("dock.stack.previewPixels"), count=pixels("dock.stack.previewLayers");
    m_previewBusy=true;
    m_previewWorker.setFuture(QtConcurrent::run([path,key,sort,base,cancel,size,count,revision=request.revision] {
        Preview result{path, key, {}, {}, revision};
        const auto snapshot=readDirectory(path,sort,cancel,0);
        QVector<QImage> images;
        for (const auto& entry:snapshot.entries) {
            if (cancel->load()||images.size()>=count) break;
            auto image=ShellFileOperations::fileImage(entry.path,size);
            if (!image.isNull()) {
                images.append(image);
                result.entryPaths.insert(entry.path);
            }
        }
        if (images.isEmpty()) { result.image=base; return result; }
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
        painter.end(); return result;
    }));
}
QImage DockFolderStack::previewIcon(const QString& path,const QImage& folder) const {
    const auto value=preferences(path);
    if (value.folderIcon) return folder;
    const auto* preview = m_previews.object(pathKey(path) + QString::number(int(value.sort)));
    return preview && !preview->image.isNull() ? preview->image : folder;
}

QRectF DockFolderStack::scrollThumbRect() const {
    if (m_view!=View::Grid||m_loading) return {};
    const int totalRows=qCeil(qreal(m_entries.size())/m_columns);
    if (totalRows<=m_rows) return {};
    const qreal track=m_content.height();
    const qreal height=qMin(track,qMax(stackMetric("dock.stack.scrollMinimum"),track*m_rows/totalRows));
    const qreal top=m_content.top()+(track-height)*m_firstRow/qMax(1,totalRows-m_rows);
    const qreal width=stackMetric("dock.stack.scrollWidth");
    return QRectF(m_panel.right()-stackMetric("dock.stack.scrollInset")-width,top,width,height);
}
