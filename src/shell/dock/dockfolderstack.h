#pragma once
#include "shell/shellsurface.h"
#include <QCache>
#include <QDateTime>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <QTransform>
#include <QVariantMap>
#include <QVariantAnimation>
#include <atomic>
#include <memory>
#include <optional>
class QMimeData;
class ApplicationCatalog;
class LiquidGlassMenu;
class DockFolderStack final : public ShellSurface {
public:
    enum class View { Automatic, Fan, Grid, List };
    enum class Sort { Name, Added, Modified, Created, Kind };
    struct Preferences { View view = View::Automatic; Sort sort = Sort::Added; bool folderIcon = false; };
    explicit DockFolderStack(ApplicationCatalog* applications, QWidget* owner);
    ~DockFolderStack() override;
    void openFolder(const QString& path, const QRect& anchor, int dockPosition, bool forDrop = false);
    bool isOpen() const;
    bool showsExpandedTile(const QString& path) const;
    void dismiss() override { closeStack(); }
    bool consumeAnchorDismissal();
    QString rootPath() const { return m_root; }
    void updateFolderPreviews(const QVector<QPair<QString,QImage>>& folders);
    QImage previewIcon(const QString& path,const QImage& folder) const;
    std::function<void()> visualChanged;
    static constexpr auto dockIconMimeType = "application/x-macdows-dock";
    static constexpr auto entryMimeType = "application/x-macdows-dock-stack-entry";
    static Qt::DropAction folderDropAction(const QDropEvent* event, const QString& target);
    static Preferences preferences(const QString& path);
    static bool savePreferences(const QString& path, Preferences preferences);
    static void populatePreferences(LiquidGlassMenu* menu, const QString& path,
                                    const std::function<void()>& changed);
protected:
    bool event(QEvent*) override;
    void paintOverlay(QPainter&) override;
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void hideEvent(QHideEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dragLeaveEvent(QDragLeaveEvent*) override;
    void dropEvent(QDropEvent*) override;
    bool nativeEvent(const QByteArray&, void*, qintptr*) override;
    bool eventFilter(QObject*, QEvent*) override;
    bool containsPopupPress(const QPoint& point) const override;
    QRegion popupInkFootprint() const override;
private:
    friend class WidgetRegression;
    struct Entry { QString path, name, kind; QDateTime modified, created; bool directory = false; QImage image; };
    struct Snapshot { QVector<Entry> entries; QString error; bool limited = false; quint64 generation = 0; };
    struct PreviewRequest { QString path,key; Sort sort; quint64 revision=0; };
    struct Preview {
        QString path, key;
        QImage image;
        QSet<QString> entryPaths;
        Snapshot snapshot;
        quint64 revision = 0;
    };
    struct Images { QVector<QPair<QString, QImage>> images; quint64 generation = 0; };
    void reload(bool useCached = false);
    void startScan();
    void presentSnapshot(const Snapshot& snapshot);
    bool presentDeferredSnapshot();
    void invalidateSnapshot(const QString& path);
    static QString imageKey(const Entry& entry, int pixels);
    int imagePixels() const;
    static Snapshot readDirectory(const QString&, Sort, const std::shared_ptr<std::atomic_bool>&, quint64);
    void arrange();
    void requestImages();
    void queuePreview(const QString& path);
    void startNextPreview();
    void buildHits();
    void activate(int index);
    void startEntryDrag(int index);
    qreal gridRowHeight() const;
    QPair<int, int> visibleEntryRange() const;
    qreal maximumScroll() const;
    void setScrollOffset(qreal offset);
    void stopGridGesture();
    void startGridMotion(qreal velocity);
    void advanceGridMotion();
    void openInFinder(const QString& path);
    void navigate(const QString& path);
    void goBack();
    void beginNavigation(const QString& path, bool forward);
    void paintPage(QPainter&, bool applyPresentation = true);
    void clearNavigation();
    bool handleTypeAhead(const QKeyEvent& event, int capacity);
    void populateList(LiquidGlassMenu* menu, const QString& path, int depth = 0);
    void showList();
    void closeStack(bool animate = true);
    void animatePresentation(bool opening);
    qreal fanIconOpacity() const;
    void updatePresentation();
    void paintGridInk(QPainter &);
    QTransform gridPresentation() const;
    QTransform fanPresentation(int index) const;
    int entryAt(QPointF point) const;
    QRectF cellRect(int index) const;
    QRectF imageRect(int index) const;
    QRectF scrollThumbRect() const;
    QRectF fanLabelRect(int index) const;
    QTransform fanLabelPresentation(int index) const;
    qreal fanArcAngle(int index) const;
    qreal fanAngle(int index) const;
    QTransform fanTransform(int index) const;
    QString fanFooterText() const;
    bool fanFooterContains(QPointF) const;
    bool validDrop(const QMimeData*) const;
    QString dropDestination(QPointF point) const;
    QPointer<ApplicationCatalog> m_apps;
    QPointer<QWidget> m_owner;
    QString m_root, m_path;
    struct Location { QString path; qreal scroll; };
    QList<Location> m_history;
    QVariantAnimation m_navigation;
    QImage m_outgoingPage;
    QRect m_outgoingBounds;
    QRectF m_outgoingPanel;
    QRegion m_outgoingFootprint;
    qreal m_navigationProgress = 1;
    int m_navigationDirection = 0;
    bool m_waitingForNavigation = false;
    QRect m_anchor, m_popupBounds;
    int m_dockPosition = 0, m_columns = 1, m_rows = 1;
    qreal m_scrollOffset = 0, m_wheelRemainder = 0, m_scrollGrab = 0;
    bool m_scrollDragging = false, m_scrollPressed = false;
    int m_selected = -1, m_pressedEntry = -1, m_dropEntry = -1;
    enum class GridTouch { Idle, Pressed, Scrolling, Held };
    GridTouch m_gridTouch = GridTouch::Idle;
    int m_gridTouchEntry = -1;
    QPointF m_gridTouchStart, m_gridTouchLast, m_gridHoldOrigin;
    struct ScrollSample { qreal time, delta; };
    QList<ScrollSample> m_gridSamples;
    QElapsedTimer m_gridTouchClock, m_gridMotionClock;
    QTimer m_gridHold, m_gridMotion;
    qreal m_touchScroll = 0, m_gridVelocity = 0, m_gridLastFrame = 0;
    qreal m_gridSpringStart = 0, m_gridSpringBoundary = 0;
    QPoint m_press;
    QPointF m_lastPointer;
    Preferences m_preferences;
    View m_view = View::Grid;
    QVector<Entry> m_entries;
    QRectF m_panel, m_content, m_back, m_footer;
    qreal m_nameHeight = 0;
    QVector<int> m_labelObjects;
    QVector<QRectF> m_fanLabelRects;
    QVector<QString> m_fanLabels;
    int m_overflowObject = -1;
    bool m_pressedFooter = false, m_dropBrowsing = false;
    bool m_open = false, m_openPendingFrame = false;
    qreal m_expansion = 1, m_expansionStart = 1;
    qreal m_gridOpacityStart = 1;
    int m_presentationMotionMs = 1;
    QSet<QString> m_fanPreviewPaths;
    qreal m_fanFadeStartMs = 0, m_fanFadeDurationMs = 1;
    qreal m_fanOpacityStart = 1;
    bool m_presentationOpening = true;
    QEasingCurve m_presentationCurve;
    QVariantAnimation m_presentation;
    QImage m_gridAnimationInk;
    QRect m_gridAnimationBounds;
    QCache<QString, QImage> m_images;
    QCache<QString, Snapshot> m_snapshots{20};
    QCache<QString, Preview> m_previews;
    QHash<QString,QImage> m_previewBases;
    QQueue<PreviewRequest> m_previewQueue;
    QHash<QString,quint64> m_previewRevisions;
    QSet<QString> m_previewPending;
    QFutureWatcher<Preview> m_previewWorker;
    QFileSystemWatcher m_previewFiles;
    QTimer m_previewDelay;
    QSet<QString> m_changedPreviews;
    std::shared_ptr<std::atomic_bool> m_previewCancel;
    QFutureWatcher<Snapshot> m_scan;
    std::optional<Snapshot> m_deferredSnapshot;
    QFutureWatcher<Images> m_imageWorker;
    std::shared_ptr<std::atomic_bool> m_cancel;
    quint64 m_generation = 0, m_pressGeneration = 0;
    QElapsedTimer m_anchorDismissClock, m_typeAheadClock;
    QString m_typeAhead;
    bool m_scanBusy = false, m_imageBusy = false, m_previewBusy = false;
    qreal m_fanBaseX = 0, m_fanBendScale = 1;
    bool m_loading = false, m_limited = false, m_dragging = false, m_transferring = false;
    QString m_error;
    QFileSystemWatcher m_files;
    QTimer m_reloadDelay, m_springOpen;
    QPointer<LiquidGlassMenu> m_list;
    QPointer<LiquidGlassMenu> m_context;
};
