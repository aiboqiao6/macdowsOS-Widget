#pragma once
#include "windowmotion.h"
#include <QPointer>
#include <QDeadlineTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QSet>
#include <QTimer>
#include <QUuid>
#include <functional>
#include <optional>
#include <QVector>

class QScreen;
class QVariantAnimation;

struct DesktopWindow {
    quintptr id = 0;
    quint32 process = 0;
    QString title, executable;
    QRect bounds, lastVisibleBounds;
    QRect visibleFrame; // Physical compositor bounds retained while minimized.
    QImage icon;
    bool minimized = false, active = false;
    qint64 activated = 0;
    QString display;
    QString userModelId;
    bool fullscreen = false;
};
class WindowModel final : public QObject {
    Q_OBJECT
  public:
    explicit WindowModel(QObject *parent = nullptr, bool autoTrack = true);
    ~WindowModel() override;
    const QVector<DesktopWindow> &windows() const { return m_windows; }
    DesktopWindow activeWindow() const;
    QVector<DesktopWindow> forApplication(const QString &executable) const;
    static QVector<DesktopWindow> enumerate(const QSet<quintptr> &ownedWindows = {});
    static bool exists(quintptr id);
    static QString stageDisplay(const QScreen *screen);
    void refresh();
    bool activate(quintptr id);
    bool activateFromDock(quintptr id, const QRect &dockItem, int dockPosition);
    bool activateFromStage(quintptr id, const QList<DesktopWindowMotion::StagePreviewSlice> &preview,
                           const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets = {},
                           const QRect &restoreBounds = {},
                           const QList<QPair<quintptr, DesktopWindowMotion::StagePreviewSlices>> &companions = {});
    bool minimize(quintptr id);
    bool closeWindow(quintptr id);
    bool forceQuit(quintptr id);
    enum TileLayout { Restore, Left, Right, Fill, TopLeft, TopRight, BottomLeft,
                      BottomRight, Top, Bottom, Center };
    bool tile(quintptr id, int layout);
    bool tile(quintptr id, const QString &operation);
    bool canRestoreTile(quintptr id) const;
    void hideApplication(const QString &executable, bool others = false);
    void restoreHidden();
    void setStageEnabled(bool enabled);
    bool stageEnabled() const { return m_stage; }
    struct StagePlan {
        QVector<quintptr> restore, minimize;
    };
    StagePlan stagePlan(quintptr selected) const;
    QSet<quintptr> stageGroup(quintptr selected) const;
    QVector<QVector<DesktopWindow>> recentStageGroupsForDisplay(const QString &display,
                                                               std::optional<quintptr> incoming = std::nullopt) const;
    QVector<quintptr> stageWindowCycle(quintptr id) const;
    quintptr stageSelection(const QString &display) const;
    bool stageWindowMinimized(const DesktopWindow &window) const;
    bool stageFullscreen(const QString &display) const;
    bool stageContentVisible(const QString &display) const;
    QRect stageCycleBounds(quintptr id, quintptr outgoing) const;
    bool stageDesktopVisible() const;
    bool stageDesktopVisible(const QString &display) const;
    bool stageWallpaperVisible(const QString &display) const;
    void toggleStageDesktop(const QString &display,
                            const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets = {});
    bool addToStageGroup(quintptr id, std::optional<QPoint> drop = std::nullopt,
                         const DesktopWindowMotion::StagePreviewSlices &preview = {});
    bool removeFromStageGroup(quintptr id);
    bool mergeStageRows(quintptr source, quintptr target);
    bool moveStageRow(quintptr source, quintptr target, bool after);
    void setStageStripTarget(std::function<DesktopWindowMotion::StagePreviewSlices(const QString &, quintptr, quintptr)> resolver) {
        m_stageStripTarget = std::move(resolver);
    }
    const DesktopWindow *stageDropCandidate(quintptr id, const QString &display) const;
    bool sendToStageStrip(quintptr id, const QString &display, const QRect &originalBounds = {});
    void applyStage(quintptr selected, const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets = {});
    void setMinimizeTarget(std::function<QRect(const DesktopWindow &)> resolver, bool nativeTakeover = false);
    static void showDesktop();
    void toggleWallpaper(QScreen* screen);
    void restoreWallpaperWindows(const QString& display = {}, bool animate = false);
    static bool desktopIconsVisible();
    static void setDesktopIconsVisible(bool visible);
  signals:
    void changed();
    void dockMinimizeStarted();
    void activeChanged(quintptr id);
    void stageDesktopChanged();
    void stageWorkspaceChanged();
    void failed(const QString &reason);

  protected:
    bool eventFilter(QObject *, QEvent *) override;

  private:
    bool activateStageSelection(quintptr id, const QRect &dockAnchor = {});
    bool activateWindow(quintptr id, const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets,
                        const QRect &restoreBounds = {});
    friend class WidgetRegression;
    bool nativeMinimizeEnabled() const;
    void updateNativeMinimizeWindows();
    DockMinimizeHook::Result nativeMinimizeStarted(quintptr id);
    struct WindowSnapshot {
        QVector<DesktopWindow> windows;
        QUuid workspace;
    };
    struct TrackedWindow {
        quint32 process;
        QRect lastVisibleBounds;
        QRect visibleFrame;
        QString display;
        QDeadlineTimer stageAdmission;
    };
    enum class StageDesktop { Wallpaper, Parked };
    struct StageWorkspace {
        QHash<quintptr, qint64> recency;
        QVector<QSet<quintptr>> groups;
        QHash<QString, quintptr> selections;
        QHash<QString, StageDesktop> desktopDisplays;
        QHash<QString, QVector<quintptr>> stripOrder;
        QHash<quintptr, QRect> returnBounds;
    };
    static QVector<DesktopWindow> enumerateCurrent(const QSet<quintptr> &ownedWindows, bool checkWorkspaces);
    void acceptSnapshot(QVector<DesktopWindow> windows, bool shellForeground,
                        const QUuid &workspace = {}, const QSet<QUuid> &availableWorkspaces = {});
    StageWorkspace &stageWorkspace();
    const StageWorkspace &stageWorkspace() const;
    bool stageWorkspaceIsCurrent();
    static void resolveActiveWindow(QVector<DesktopWindow> &windows, quintptr foreground);
    void restoreManagedWindow(quintptr id);
    void restoreStageMember(quintptr id, bool disabling = false);
    DesktopWindowMotion::StagePreviewSlices stageMotionTarget(const DesktopWindow &window, quintptr selected,
                                                             const QRect &dockAnchor = {}) const;
    const DesktopWindow *windowById(quintptr id) const;
    bool explicitStage(quintptr id) const;
    bool stageWindowAvailable(const DesktopWindow &window) const;
    StagePlan stagePlanForDisplay(const QString &display, quintptr selected) const;
    void applyStagePlan(const StagePlan &plan,
                        const QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> &exitTargets = {});
    bool minimizeStageWindow(quintptr id, const DesktopWindowMotion::StagePreviewSlices &target,
                             bool allowWithoutPreview);
    void reconcileStages();
    static QRect stageDropBounds(quintptr id, const QRect &bounds, QPoint drop);
    void positionStageDrop(quintptr id, quint32 process, QPoint drop, int attempts = 0, quint64 sequence = 0);
    void positionTile(quintptr id, quint32 process, int layout, quint64 request, int attempts = 0);
    static QRect tileRectangle(const QRect &workArea, int layout, int gap, const QSize &currentSize = {});
    struct SavedPlacement {
        quint32 process = 0;
        QByteArray bytes;
    };
    QVector<DesktopWindow> m_windows;
    QHash<QString, QVector<DesktopWindow>> m_wallpaperWindows;
    QFutureWatcher<WindowSnapshot> m_scan;
    QTimer m_debounce, m_verify, m_stageAdmission;
    QUuid m_stageWorkspaceId;
    QHash<QUuid, StageWorkspace> m_stageWorkspaces;
    QHash<quintptr, TrackedWindow> m_trackedWindows;
    QHash<quintptr, SavedPlacement> m_restore;
    QHash<quintptr, quint64> m_tileRequests;
    QHash<quintptr, QPointer<QVariantAnimation>> m_stageMoves;
    QHash<quintptr, quint64> m_pendingStageDrops;
    quint64 m_stageDropSequence = 0;
    quint64 m_tileSerial = 0;
    QSet<quintptr> m_hidden, m_stageHidden, m_pendingMinimize;
    std::function<QRect(const DesktopWindow &)> m_minimizeTarget;
    std::function<DesktopWindowMotion::StagePreviewSlices(const QString &, quintptr, quintptr)> m_stageStripTarget;
    quintptr m_active = 0;
    quintptr m_stageIncoming = 0;
    bool m_stage = false, m_again = false, m_nativeTakeover = false;
};
