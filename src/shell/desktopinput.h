#pragma once
#include <QAbstractNativeEventFilter>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QRect>
#include <QStringList>
#include <QVector>
#include <functional>
#include <utility>
class QMouseEvent;
class DesktopInput final : public QObject, public QAbstractNativeEventFilter {
  public:
    DesktopInput(std::function<void(const QString &)> action,
                 std::function<void(const QString &)> error, QObject *parent = nullptr);
    ~DesktopInput() override;
    void applyPreferences();
    static bool isPromotedTouch();
    static bool isDirectTouch(const QMouseEvent *event);
    void invoke(const QString &action);
    void startWindowMove(quintptr id);
    void movedWindow(quintptr id);
    void setDockPointerMotionHandler(std::function<void(QPoint)> handler);
    void setStageDragHandler(std::function<void(quintptr, QPoint)> handler) {
        m_stageDrag = std::move(handler);
    }
    void setStageDropHandler(std::function<bool(quintptr, QPoint, const QRect &, int)> handler) {
        m_stageDrop = std::move(handler);
    }
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override;

  private:
    friend class WidgetRegression;
    enum class EdgeGesture { None = 0, Left = 1, Right = 2, Maximize = 3, Overview = 4 };
    struct EdgePolicy {
        bool sides = false, top = false, alt = false, overview = false;
    };
    static EdgeGesture edgeGesture(QPoint cursor, QRect bounds, qreal scale, EdgePolicy policy);
    void checkCorners();
    static int cornerAt(QPoint point, const QVector<QRect> &screens);
    void trackCorner(int corner);
    void unregisterKeys();
#ifdef Q_OS_WIN
    void updateRawMouseRegistration();
    void stopRawMouse();
    quintptr m_rawMouseReceiver = 0;
    quintptr m_notificationKeyHook = 0;
#endif
    std::function<void(QPoint)> m_dockPointerMotion;
    std::function<void(const QString &)> m_action, m_error;
    QHash<int, QString> m_keys;
    QStringList m_shortcuts, m_shortcutErrors;
    bool m_keysInitialized = false;
    QTimer m_corners;
    QElapsedTimer m_dwell, m_cooldown;
    int m_corner = -1;
    QRect movingStageBounds() const;
    void clearStageDrag();
    std::function<void(quintptr, QPoint)> m_stageDrag;
    std::function<bool(quintptr, QPoint, const QRect &, int)> m_stageDrop;
    QTimer m_stageDragTimer;
    quintptr m_movingWindow = 0;
    QRect m_moveStart;
    quintptr m_moveHook = 0, m_mouseHook = 0;
};
