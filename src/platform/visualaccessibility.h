#pragma once
#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QColor>

// Read-only system preferences. The monitor never writes accessibility or personalization settings.
class VisualAccessibility final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    struct State {
        bool increasedContrast=false, highContrastTheme=false;
        QColor ink, surface;
        bool operator==(const State &other) const {
            return increasedContrast==other.increasedContrast && highContrastTheme==other.highContrastTheme
                && ink == other.ink && surface == other.surface;
        }
    };
    static VisualAccessibility *instance();
    const State &state() const { return m_state; }
    void refresh();
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override;
    bool eventFilter(QObject *, QEvent *) override;
signals:
    void changed();
private:
    friend class WidgetRegression;
    explicit VisualAccessibility(QObject *parent);
    ~VisualAccessibility() override;
    void queueRefresh();
    State m_state;
    bool m_refreshQueued=false;
};
