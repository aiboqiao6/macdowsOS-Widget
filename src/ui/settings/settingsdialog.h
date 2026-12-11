#pragma once

#include "rendering/desktopcapture.h"
#include "ui/dialogs/windowtransitions.h"
#include <optional>
#include <QDialog>
#include <QChronoTimer>
#include <QPixmap>
#include <QPointer>
#include <QVector>

class QVBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class UpdateChecker;
class SettingsPageCurtain;

class SettingsDialog final : public QDialog
{
public:
    enum Page { General, Appearance, Material, Weather, Widgets, About, Desktop, MenuBar, Windows, Notifications, DesktopTakeover, Controls, Search, PageCount };
    explicit SettingsDialog(bool darkMode);
    ~SettingsDialog() override;
    QVBoxLayout* addGroup(Page page, const QString& title = {});
    void addRow(QVBoxLayout* group, const QString& label, QWidget* control,
                const QString& description = {});
    void setDarkAppearance(bool dark);
    void setInterfaceScale(qreal scale);
    void selectPage(int index);
    void refreshShellPreferences();
    void setVisible(bool visible) override;
    void done(int result) override;
protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
private:
    friend class WidgetRegression;
    void animateWindowOpacity(qreal target);
    void seedWindowBackdrop();
    void refreshBackdrop();
    void updateBackdropCadence();
    void presentBackdrop(DesktopCapture::Frame frame);
    void refreshLayout();
    void updateInterfaceScale();
    void refreshNavigationInk();
    void showPage(int index);
    void animateNavigation(QPushButton* button, bool selected);
    void beginPageTransition();
    void finishPageTransition();
    void closeSelectorPopups();
    void navigateHistory(int offset);
    void filterPages(const QString& query);
    void buildAboutPage();
    void buildUpdateSection();
    void showUpdateDialog(UpdateChecker* checker);
    QWidget* m_blur;
    QWidget* m_sidebar;
    QStackedWidget* m_stack;
    SettingsPageCurtain* m_curtain = nullptr;
    QLabel* m_title;
    QPushButton* m_back;
    QPushButton* m_forward;
    QLabel* m_noResults;
    QLineEdit* m_search;
    QVector<QVBoxLayout*> m_pages;
    QVector<QPushButton*> m_navigation;
    QVector<QPointer<QWidget>> m_rowControls;
    QVector<int> m_pageHistory;
    int m_historyPosition = -1;
    bool m_dark = false;
    bool m_pageMotionArmed = false;
    bool m_capturePending = false;
    bool m_dragging = false;
    bool m_layoutDirty = true;
    bool m_updatingScale = false;
    qreal m_interfaceScale = 1;
    qreal m_effectiveScale = 1;
    QFont m_baseFont;
    QSizeF m_unscaledWindowSize;
    QMetaObject::Connection m_screenConnection, m_refreshRateConnection;
    QFont m_layoutFont;
    qreal m_layoutDpi = 0, m_layoutDpr = 0;
    int m_layoutWidth = -1;
    int m_controlMaximum = -1;
    QPoint m_dragOffset;
    quint64 m_generation = 0;
    quint64 m_presentationSequence = 0;
    QRect m_seededBackdropArea;
    WId m_registeredWindow = 0;
    WindowTransitions::OpacityFade m_windowFade;
    WindowTransitions::FrameGate m_windowFrame;
    std::optional<int> m_closeResult;
    bool m_revealOnPaint = false;
    QChronoTimer m_backdropTimer;
    QImage m_lastBackdrop;
};
