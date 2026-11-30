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
class DesktopInput final : public QObject, public QAbstractNativeEventFilter {
  public:
    DesktopInput(std::function<void(const QString &)> action,
                 std::function<void(const QString &)> error, QObject *parent = nullptr);
    ~DesktopInput() override;
    void applyPreferences();
    void invoke(const QString &action);
    void movedWindow(quintptr id);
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
    std::function<void(const QString &)> m_action, m_error;
    QHash<int, QString> m_keys;
    QStringList m_shortcuts, m_shortcutErrors;
    bool m_keysInitialized = false;
    QTimer m_corners;
    QElapsedTimer m_dwell, m_cooldown;
    int m_corner = -1;
    quintptr m_moveHook = 0, m_mouseHook = 0;
};
