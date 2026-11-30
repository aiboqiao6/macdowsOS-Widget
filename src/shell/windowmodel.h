#pragma once
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QSet>
#include <QTimer>
#include <functional>
#include <QVector>

struct DesktopWindow {
    quintptr id = 0;
    quint32 process = 0;
    QString title, executable;
    QRect bounds, lastVisibleBounds;
    QImage icon;
    bool minimized = false, active = false;
    qint64 activated = 0;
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
    void refresh();
    bool activate(quintptr id);
    bool activateFromDock(quintptr id, const QRect &dockItem, int dockPosition);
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
    void applyStage(quintptr selected);
    void setMinimizeTarget(std::function<QRect(const QString &)> resolver, bool nativeTakeover = false);
    static void showDesktop();
    static bool desktopIconsVisible();
    static void setDesktopIconsVisible(bool visible);
  signals:
    void changed();
    void activeChanged(quintptr id);
    void failed(const QString &reason);

  protected:
    bool eventFilter(QObject *, QEvent *) override;

  private:
    friend class WidgetRegression;
    bool nativeMinimizeEnabled() const;
    void updateNativeMinimizeWindows();
    bool nativeMinimizeStarted(quintptr id);
    void acceptSnapshot(QVector<DesktopWindow> windows, bool shellForeground);
    static void resolveActiveWindow(QVector<DesktopWindow> &windows, quintptr foreground);
    void restoreManagedWindow(quintptr id);
    void positionTile(quintptr id, quint32 process, int layout, quint64 request, int attempts = 0);
    static QRect tileRectangle(const QRect &workArea, int layout, int gap, const QSize &currentSize = {});
    struct SavedPlacement {
        quint32 process = 0;
        QByteArray bytes;
    };
    QVector<DesktopWindow> m_windows;
    QFutureWatcher<QVector<DesktopWindow>> m_scan;
    QTimer m_debounce, m_verify;
    QHash<quintptr, qint64> m_recency;
    QHash<quintptr, SavedPlacement> m_restore;
    QHash<quintptr, quint64> m_tileRequests;
    quint64 m_tileSerial = 0;
    QSet<quintptr> m_hidden, m_stageHidden, m_pendingMinimize;
    std::function<QRect(const QString &)> m_minimizeTarget;
    quintptr m_active = 0;
    bool m_stage = false, m_again = false, m_nativeTakeover = false;
};
