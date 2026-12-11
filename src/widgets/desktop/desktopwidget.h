#pragma once

#include "ui/dialogs/windowtransitions.h"

#include "rendering/liquidglasswidget.h"
#include "rendering/nativewindows.h"
#include "widgets/custom/customwidget.h"
#include "platform/powerdevices.h"
#include "widgets/cards/countdowncard.h"
#include "widgets/cards/systemresourcecard.h"

#include <QTime>
#include <QDateTime>
#include <QPoint>
#include <QString>
#include <QTimer>
#include <QVector>
#include <QRect>
#include <QRectF>
#include <QList>
#include <QFutureWatcher>
#include <QPointer>
#include <functional>

class QAction;
class QIcon;
class QFont;
class QSystemTrayIcon;
class QNetworkAccessManager;
class QNetworkReply;
class QPainter;
class QMoveEvent;
class QContextMenuEvent;
class WidgetLibraryDialog;
class NotificationPanel;
class HtmlWidgetView;
class LiquidGlassMenu;

// 独立桌面卡片：本类协调生命周期、放置和持久化，绘制、数据与设置分文件实现。
class DesktopWidget final : public LiquidGlassWidget
{
public:
    // 图库拖动编码使用枚举值，新增类型必须追加，避免改变已有编码。
    enum class CardKind {
        Battery, Weather, Clock, Dictionary, Music, Countdown, Custom, SystemResources,
        CpuMonitor, GpuMonitor, TemperatureMonitor, NetworkMonitor, DiskMonitor
    };

    static constexpr bool isSystemMonitor(CardKind kind)
    {
        return kind >= CardKind::SystemResources && kind <= CardKind::DiskMonitor;
    }

    static constexpr SystemResourceCard::Metric resourceMetric(CardKind kind)
    {
        return static_cast<SystemResourceCard::Metric>(int(kind) - int(CardKind::SystemResources));
    }

    explicit DesktopWidget(QWidget* parent = nullptr,
                           CardKind kind = CardKind::Battery,
                           bool ownsTray = true,
                           const QString& instanceId = QString(),
                           int variant = -1, bool previewOnly = false, bool sidebarOnly = false);
    ~DesktopWidget() override;

    QString instanceId() const { return m_instanceId; }
    CardKind cardKind() const { return m_cardKind; }
    int cardVariant() const { return m_cardVariant; }
    QVector<int> cardSizeVariants() const;
    bool setCardVariant(int variant);
    int resourceStyle() const { return m_resourceStyle; }
    void setResourceStyle(int style, bool animate, std::function<void()> repaintHost = {});
    bool placeAtDesktopPoint(const QPoint& point);
    void saveConfiguration() const;
    static void showSettingsDialog();
    static void openLibrary() { showWidgetLibrary(); }
    static void openSidebarLibrary(NotificationPanel* panel);
    static bool sidebarLibraryIsOpen(const NotificationPanel* panel);
    static bool sidebarLibraryContains(const NotificationPanel* panel, const QPoint& point);
    static void closeSidebarLibrary(const NotificationPanel* panel);
    static DesktopWidget* createSidebarWidget(QWidget* owner, CardKind kind, const QString& id,
                                               int variant, const QString& definitionId);
    bool isSidebarOnly() const { return m_sidebarOnly; }
    static void initializeDesktopServices();
    static QList<DesktopWidget*> desktopInstances();
    QSize sidebarSize(int targetWidth) const;
    void paintSidebar(QPainter& painter, const QRectF& target);
    void refreshSidebarContent();
    QImage renderSidebar(int width, qreal dpr = 1);
    static void setShellVisibility(const std::function<bool(const QScreen*)>& visibleOnScreen);
    static void setShellDimmed(bool dimmed);
    void editCountdown();
    static void openCustomWidgetEditor(const QString& definitionId = {},
                                       QWidget* modalParent = nullptr);
    static DesktopWidget* addCustomWidget(const CustomWidgets::Definition& definition, const QPoint& desktopPoint);
    static bool saveCustomDefinition(const CustomWidgets::Definition& definition, QString* error = nullptr);
    static bool confirmCustomWidgetEditorClose();

    static QList<DesktopWidget*> restoreWidgets(bool* validConfiguration = nullptr);
    static DesktopWidget* addWidget(CardKind kind, const QPoint& desktopPoint,
                                    int variant = -1);
    // 图库复用桌面内容绘制；尺寸为逻辑像素，图像按目标屏幕密度生成。
    enum class PreviewSurface { Solid, GalleryGlass };
    static QImage renderPreview(CardKind kind, int variant, const QSize& size,
                                qreal devicePixelRatio = 1.0,
                                PreviewSurface surface = PreviewSurface::Solid);
    // 向导、设置和桌面共用尺寸计算，返回逻辑像素，屏幕 DPR 由 Qt 处理。
    static QSize cardSize(CardKind kind, int variant, qreal scale, const QRect& workArea, bool desktop = false);
    // 统一注册内置苹方字体，应用、测试与图库共用同一字体族。
    static QString pingFangFontFamily();
    // 统一字体模式：0 关闭，1 标准灰阶，2 清晰灰阶，3 原生像素灰阶，4 ClearType（默认）。
    static void setGlobalFontSmoothing(int level);
    static int globalFontSmoothing();
    static void applyFontSmoothing(QFont& font);
    static void setGlobalDarkMode(bool enabled);
    static void setGlobalImageAntialiasing(bool enabled);
    static void shutdown();

protected:
    void paintOverlay(QPainter& painter) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void windowDragStarted() override;
    void windowDragFinished() override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    friend class WidgetRegression;
    using ConnectedDevice = PowerDevices::Device;
    struct WeatherHour {
        QString time;
        QString temperature;
        int code = -1;
        bool night = false;
    };
    struct WeatherDay {
        QString label;
        QString high;
        QString low;
        int code = -1;
        bool night = false;
    };

    void paintBatteryCard(QPainter& painter, const QRectF& card) const;
    void paintWeatherCard(QPainter& painter, const QRectF& card) const;
    void paintClockCard(QPainter& painter, const QRectF& card,
                        const QDateTime& now = QDateTime::currentDateTime()) const;
    void paintDictionaryCard(QPainter& painter, const QRectF& card) const;
    void refreshBattery();
    void refreshConnectedDevices();
    static void drawBatteryIcon(QPainter& painter, const QRectF& rect, int level, bool charging);
    void drawDeviceRing(QPainter& painter, const QPointF& center, qreal radius,
                         int level, int iconKind, bool connected,
                         bool showCaption = true) const;
    static void setupTrayIcon();
    static void toggleWidgetVisibility();
    static void rearrangeWidgets();
    void syncGroupSettings(qreal scale, bool mouseThrough, bool lowPower,
                           qreal renderQuality, int fontSmoothing,
                           bool imageAntialiasing = true);
    void applyScale(qreal scale);
    bool resizeDesktopCard(int variant, qreal cardScale);
    bool setInstanceScale(int percent);
    static void updateTrayVisibilityLabel();
    static void updateRearrangeLabel();
    static void setStartupEnabled(bool enabled);
    static bool isStartupEnabled();
    void showAboutDialog();
    static QIcon createTrayIcon();
    static void refreshTrayPower();
    void refreshWeather();
    void handleWeatherReply(QNetworkReply* reply);
    void refreshDictionary();
    void handleDictionaryReply(QNetworkReply* reply);
    static void searchWeatherCity(QWidget* parent = nullptr);
    void updateCardGeometry();
    qreal cardPaintScale() const;
    void drawAnalogClock(QPainter& painter, const QRectF& rect, QTime time,
                         bool darkPlate, bool transparentDial, bool worldDial = false) const;
    void drawClockFace(QPainter& painter, const QRectF& rect, int style, const QDateTime& now) const;
    void drawDigitalClock(QPainter& painter, const QRectF& rect, const QDateTime& now) const;
    QRectF drawWeatherIcon(QPainter& painter, const QRectF& rect, bool night,
                           int weatherCode = -1) const;
    static int gridCellForScale(qreal scale, bool previewOnly = false, const QRect& area = {});
    static int gridGapForArea(const QRect& area, qreal scale, bool previewOnly = false);
    static void arrangeGroup();
    void moveToGroupPosition();
    static void showWidgetLibrary();
    static WidgetLibraryDialog* widgetLibrary();
    void removeFromDesktop();
    void applyCustomContent();
    static void closeCustomWidgetEditor();
    static QRect nearestGridRect(CardKind kind, int variant,
                                 const QPoint& requestedTopLeft, qreal scale,
                                 const DesktopWidget* ignored = nullptr);
    static QRect nearbyWidgetRect(CardKind kind, int variant,
                                  const QPoint& requestedTopLeft, qreal scale,
                                  const DesktopWidget* ignored = nullptr);
    static bool overlapsVisibleWidget(const QRect& rect,
                                      const DesktopWidget* ignored = nullptr);
    static void showGridPreview(CardKind kind, int variant, const QPoint& desktopPoint);
    static void showGridPreviewRect(const QRect& rect);
    static void hideGridPreview();
    static QString kindName(CardKind kind);
    static CardKind kindFromName(const QString& value);
    static QString configurationPath();
    static void saveAllConfigurations();

    QTimer m_batteryTimer;
    QTimer m_weatherTimer;
    void scheduleDigitalClockUpdate();
    bool wantsVisible() const;
    void setUserVisible(bool visible);
    void animateCardOpacity(qreal target);
    WindowTransitions::FrameGate m_revealFrame;
    WindowTransitions::OpacityFade m_visibilityFade;
    bool m_fadingOut = false;
    QTimer m_clockMinuteTimer;
    QTimer m_settingsTimer;
    static QTimer* s_trayClickTimer;
    static QTimer* s_trayPowerTimer;
    static QPointer<LiquidGlassMenu> s_trayMenu;
    int m_batteryLevel = -1;          // 首次系统电量读取前为未知状态。
    bool m_charging = false;
    bool m_hasBattery = false;
    CardKind m_cardKind = CardKind::Battery;
    int m_resourceStyle = 0;
    SystemResourceCard::StyleWeights m_resourceStyleWeights{1., 0., 0.};
    SystemResourceCard::StyleWeights m_resourceStyleFrom{};
    std::unique_ptr<QVariantAnimation> m_resourceStyleMotion;
    std::function<void()> m_repaintResourceHost;
    int m_cardVariant = 0;
    int m_dictionaryCompactVariant = 0;
    bool m_customSizeOverride = false;
    bool m_previewOnly = false;
    const bool m_sidebarOnly;
    bool m_shellHidden = false;
    bool m_shellDimmed = false;
    bool m_beforeShellVisible = false;
    PreviewSurface m_previewSurface = PreviewSurface::Solid;
    CountdownCard::Event m_countdown;
    CustomWidgets::Definition m_custom;
    HtmlWidgetView* m_customView = nullptr;
    QImage m_sidebarCustomPreview;
    bool m_sidebarCapturePending = false;
    QDate m_countdownLastDate = QDate::currentDate();
    QString m_hostDeviceName;
    QString m_instanceId;
    bool m_restoringPosition = false;
    bool m_hasSavedPosition = false;
    QPoint m_dragOrigin;
    std::shared_ptr<NativeWindows::ExternalWindowHiding> m_dragWindowHiding;
    bool m_clickPending = false;
    bool m_dragPreviewQueued = false;
    int m_instanceScalePercent = 0; // Zero follows the desktop widget default.
    qreal m_widgetScale = 1.0;
    int m_devicePollCount = 0;
    QVector<ConnectedDevice> m_connectedDevices;
    QFutureWatcher<QVector<ConnectedDevice>> m_deviceWatcher;
    static QSystemTrayIcon* m_trayIcon;
    static QAction* m_visibilityAction;
    static QAction* m_rearrangeAction;
    static QAction* m_startupAction;
    static WidgetLibraryDialog* m_library;
    QNetworkAccessManager* m_weatherNetwork = nullptr;
    QNetworkAccessManager* m_dictionaryNetwork = nullptr;
    QPointer<QNetworkReply> m_weatherReply;
    QPointer<QNetworkReply> m_dictionaryReply;
    QString m_weatherLocation;
    QString m_weatherCityId;
    QString m_weatherTemperature;
    QString m_weatherDescription;
    QString m_weatherHigh;
    QString m_weatherLow;
    QVector<WeatherHour> m_weatherHours;
    QVector<WeatherDay> m_weatherDays;
    QString m_weatherHumidity, m_weatherWind, m_weatherAirQuality, m_weatherRain;
    QTime m_weatherSunrise, m_weatherSunset;
    int m_weatherCode = -1;
    bool m_weatherNight = false;
    int m_weatherReplySerial = 0;
    QTimer m_dictionaryTimer;
    QString m_dictionaryWord;
    QString m_dictionaryPhonetic;
    QString m_dictionaryPartOfSpeech;
    QString m_dictionaryDefinition;
    int m_dictionaryReplySerial = 0;
    static QList<DesktopWidget*> s_instances;
    static QPointer<LiquidGlassMenu> s_contextMenu;
};
