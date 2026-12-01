#include "desktopcontroller.h"
#include "finder/FinderHost.h"
#include "app/appsettings.h"
#include "applicationcatalog.h"
#include "controlcenter.h"
#include "desktopinput.h"
#include "dockwindow.h"
#include "menubarwindow.h"
#include "notificationpanel.h"
#include "notificationstore.h"
#include "scrollpolicy.h"
#include "searchpanel.h"
#include "shellpreferences.h"
#include "shellappearance.h"
#include "systemcontrols.h"
#include "ui/settingsdialog.h"
#include "ui/macdialog.h"
#include "widgets/desktopwidget.h"
#include "windowmodel.h"
#include "windowoverview.h"
#include <QApplication>
#include <QDesktopServices>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QStorageInfo>
#include <QFontMetricsF>
#include <QCursor>
#include <QtMath>
#include <QStyleHints>
#include <QStyleOptionSlider>
#include <QSysInfo>
#include <QTimer>
#include <QWindow>
#include <QUrl>
#include <QVariant>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <powrprof.h>
#pragma comment(lib, "powrprof.lib")
#endif
namespace {
class NotificationBanner final : public ShellSurface {
  public:
    NotificationBanner(NotificationStore *store, QString title, QString body,
                       std::function<void()> open)
        : ShellSurface("desktopNotificationBanner"), m_store(store), m_title(std::move(title)),
          m_body(std::move(body)), m_open(std::move(open)) {
        connect(store, &NotificationStore::previewVisibilityChanged, this,
                [this] { update(); });
        setAccessibleName(QStringLiteral("macdowsOS Desktop 通知"));
        QTimer::singleShot(5500, this, [this] {
            hide();
            deleteLater();
        });
    }

  protected:
    void paintOverlay(QPainter &painter) override {
        m_hits.clear();
        const bool privateMode = !m_store->showsPreviews();
        painter.drawImage(QRectF(18, 20, 32, 32), QImage(":/desktop/finder.png"));
        label(painter, QRectF(63, 15, width() - 103, 21), "macdowsOS Desktop", 12, true);
        label(painter, QRectF(63, 39, width() - 81, 22),
              privateMode ? QStringLiteral("新通知") : m_title, 14, true);
        label(painter, QRectF(20, 70, width() - 40, 41),
              privateMode ? QStringLiteral("内容已隐藏") : m_body, 12, false, mutedInk(),
              Qt::TextWordWrap);
        const QRectF content(4, 4, width() - 8, height() - 8);
        addHit(content, "openNotification", QStringLiteral("打开通知中心"), [this] {
            auto open = m_open;
            hide();
            deleteLater();
            if (open)
                open();
        });
        glyph(painter, QRectF(width() - 31, 12, 18, 18), "close", mutedInk());
        addHit(QRectF(width() - 39, 5, 33, 33), "closeNotification", QStringLiteral("关闭通知"),
               [this] {
                   hide();
                   deleteLater();
               });
    }

  private:
    NotificationStore *m_store;
    QString m_title, m_body;
    std::function<void()> m_open;
};

qreal aboutMetric(const char *key) {
    return ShellAppearance::number(key);
}

#ifdef Q_OS_WIN
QString systemSerialNumber() {
    constexpr DWORD provider = 'RSMB';
    constexpr int headerSize = 8;
    const auto size = GetSystemFirmwareTable(provider, 0, nullptr, 0);
    if (size <= headerSize)
        return {};
    QByteArray data(size, Qt::Uninitialized);
    if (GetSystemFirmwareTable(provider, 0, data.data(), size) != size)
        return {};
    const QByteArray terminator(2, '\0');
    for (qsizetype offset = headerSize; offset + 4 <= data.size();) {
        const int length = uchar(data[offset + 1]);
        if (length < 4 || offset + length >= data.size())
            break;
        const qsizetype strings = offset + length;
        const qsizetype tail = data.indexOf(terminator, strings);
        if (tail < 0)
            break;
        if (data[offset] == 1 && length > 7) {
            int index = uchar(data[offset + 7]);
            for (qsizetype cursor = strings; index > 0 && cursor < tail; --index) {
                const qsizetype next = data.indexOf('\0', cursor);
                if (index == 1)
                    return QString::fromLatin1(data.constData() + cursor, next - cursor).trimmed();
                cursor = next + 1;
            }
            break;
        }
        offset = tail + terminator.size();
    }
    return {};
}
#endif

class ComputerPanel final : public ShellSurface {
  public:
    explicit ComputerPanel() : ShellSurface("desktopComputerInfo", true) {
        setWindowTitle(QStringLiteral("关于本机"));
        setAccessibleName(windowTitle());
        setDismissOnOutside(false);
        setGlassRenderingEnabled(false);
        setDesktopCaptureEnabled(false);

        QString cpu = QSysInfo::currentCpuArchitecture();
        QString ram, serial;
        m_model = QSysInfo::machineHostName();
        m_subtitle = QSysInfo::currentCpuArchitecture();
#ifdef Q_OS_WIN
        QSettings processor(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"),
                            QSettings::NativeFormat);
        cpu = processor.value("ProcessorNameString", cpu).toString().simplified();
        QSettings bios(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\BIOS"),
                       QSettings::NativeFormat);
        const QString product = bios.value("SystemProductName").toString().trimmed();
        if (!product.isEmpty() && product.compare(QStringLiteral("System Product Name"), Qt::CaseInsensitive) != 0)
            m_model = product;
        const QString family = bios.value("SystemFamily").toString().trimmed();
        if (!family.isEmpty() && family != m_model && family.compare(QStringLiteral("To be filled by O.E.M."), Qt::CaseInsensitive) != 0)
            m_subtitle = family;
        MEMORYSTATUSEX memory{sizeof(memory)};
        if (GlobalMemoryStatusEx(&memory))
            ram = QStringLiteral("%1 GB").arg(memory.ullTotalPhys / 1073741824., 0, 'f', 0);
        serial = systemSerialNumber();
#endif
        const QString drive = qEnvironmentVariable("SystemDrive");
        const QStorageInfo boot(drive.isEmpty() ? QDir::rootPath() : drive + QLatin1Char('/'));
        m_details = {{QStringLiteral("芯片"), cpu},
                     {QStringLiteral("内存"), ram},
                     {QStringLiteral("启动磁盘"), boot.displayName()},
                     {QStringLiteral("序列号"), serial},
                     {QStringLiteral("系统"), QSysInfo::prettyProductName()}};
    }

    static QSize referenceSize() {
        return QSize(qRound(aboutMetric("about.width")), qRound(aboutMetric("about.height")));
    }

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && event->position().y() < m_titlebarHeight
            && hitAt(event->position()) < 0 && windowHandle() && windowHandle()->startSystemMove()) {
            event->accept();
            return;
        }
        ShellSurface::mousePressEvent(event);
    }

    void paintOverlay(QPainter &p) override {
        m_hits.clear();
        const QSize design = referenceSize();
        const qreal scale = qMin(width() / qreal(design.width()), height() / qreal(design.height()));
        const QRectF frame(0, 0, design.width(), design.height());
        const qreal radius = aboutMetric("about.radius");
        const bool dark = darkModeEnabled();
        const auto color = [dark](const char *key) { return ShellAppearance::color(key, dark); };
        const QColor text = color("about.ink");
        const QColor muted = color("about.secondary");
        const qreal titlebar = aboutMetric("about.titlebarHeight");
        m_titlebarHeight = titlebar * scale;
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.scale(scale, scale);
        const QTransform inputTransform = QTransform::fromScale(scale, scale);
        p.setBrush(color("about.background"));
        p.setPen(QPen(color("about.border"), 1. / (scale * devicePixelRatioF())));
        const qreal stroke = p.pen().widthF() / 2;
        p.drawRoundedRect(frame.adjusted(stroke, stroke, -stroke, -stroke), radius, radius);

        const qreal dot = aboutMetric("about.trafficDiameter");
        const qreal trafficX = aboutMetric("about.trafficX");
        const qreal step = aboutMetric("about.trafficGap");
        const QPointF closeCenter(trafficX, titlebar / 2);
        const QRectF closeBounds(closeCenter - QPointF(step / 2, step / 2), QSizeF(step, step));
        const QRectF closeHit = inputTransform.mapRect(closeBounds);
        addHit(closeHit, "closeInfo", QStringLiteral("关闭"), [this] { hide(); });
        const bool hoverClose = closeHit.contains(mapFromGlobal(QCursor::pos()));
        p.setPen(Qt::NoPen);
        p.setBrush(ShellAppearance::sourceColor("about.trafficClose"));
        p.drawEllipse(closeCenter, dot / 2, dot / 2);
        p.setBrush(color("about.trafficInactive"));
        for (int index = 1; index <= 2; ++index)
            p.drawEllipse(closeCenter + QPointF(step * index, 0), dot / 2, dot / 2);
        if (hoverClose)
            glyph(p, QRectF(closeCenter - QPointF(dot / 2, dot / 2), QSizeF(dot, dot)),
                  QStringLiteral("close"), ShellAppearance::sourceColor("about.trafficCloseInk"));

        const qreal inset = aboutMetric("about.contentInset");
        const qreal artWidth = aboutMetric("about.deviceWidth");
        const qreal artHeight = aboutMetric("about.deviceHeight");
        const QRectF art((frame.width() - artWidth) / 2, aboutMetric("about.deviceTop"), artWidth, artHeight);
        const QSizeF deviceSize = QSizeF(m_device.size()).scaled(art.size(), Qt::KeepAspectRatio);
        p.drawImage(QRectF(art.center() - QPointF(deviceSize.width(), deviceSize.height()) / 2,
                           deviceSize), m_device);
        const auto centeredText = [&](const char *top, qreal height) {
            return QRectF(inset, aboutMetric(top), design.width() - 2 * inset, height);
        };
        const int titleSize = qRound(aboutMetric("about.titleFont"));
        const int bodySize = qRound(aboutMetric("about.bodyFont"));
        const int noteSize = qRound(aboutMetric("about.noteFont"));
        const auto clipped = [&](const QString &value, qreal available, int size, bool bold = false) {
            QFont display = font();
            display.setPixelSize(size);
            display.setWeight(bold ? QFont::DemiBold : QFont::Normal);
            return QFontMetrics(display).elidedText(value, Qt::ElideRight, qFloor(available));
        };
        const qreal line = aboutMetric("about.lineHeight");
        const QRectF title = centeredText("about.titleTop", titleSize + line / 2);
        label(p, title, clipped(m_model, title.width(), titleSize, true), titleSize, true, text, Qt::AlignCenter);
        const auto subtitle = centeredText("about.subtitleTop", line);
        label(p, subtitle, clipped(m_subtitle, subtitle.width(), noteSize), noteSize, false, muted, Qt::AlignCenter);

        const qreal axis = frame.width() * aboutMetric("about.detailsAxis");
        const qreal halfGap = aboutMetric("about.detailsGap") / 2;
        qreal y = aboutMetric("about.detailsTop");
        for (const auto &pair : m_details) {
            const QRectF name(inset, y, axis - halfGap - inset, line);
            const QRectF value(axis + halfGap, y, frame.width() - axis - halfGap - inset, line);
            label(p, name, pair.first, bodySize, true, text, Qt::AlignRight | Qt::AlignVCenter);
            label(p, value, clipped(pair.second.isEmpty() ? QStringLiteral("—") : pair.second,
                                    value.width(), bodySize), bodySize, false, muted);
            y += line;
        }

        const qreal buttonWidth = aboutMetric("about.buttonWidth");
        const QRectF more((frame.width() - buttonWidth) / 2, aboutMetric("about.buttonTop"),
                          buttonWidth, aboutMetric("about.buttonHeight"));
        const QRectF moreHit = inputTransform.mapRect(more);
        p.setPen(Qt::NoPen);
        p.setBrush(color(moreHit.contains(mapFromGlobal(QCursor::pos()))
                             ? "about.buttonHover" : "about.button"));
        const qreal buttonRadius = aboutMetric("about.buttonRadius");
        p.drawRoundedRect(more, buttonRadius, buttonRadius);
        label(p, more, QStringLiteral("更多信息…"), bodySize, true, text, Qt::AlignCenter);
        addHit(moreHit, "moreInfo", QStringLiteral("更多信息…"),
               [] { QDesktopServices::openUrl(QUrl("ms-settings:about")); });

        const QRectF report = centeredText("about.reportTop", line);
        const QString reportText = QStringLiteral("系统报告");
        QFont reportFont = font();
        reportFont.setPixelSize(noteSize);
        const qreal reportWidth = QFontMetricsF(reportFont).horizontalAdvance(reportText);
        const QRectF reportLink(report.center().x() - reportWidth / 2, report.y(), reportWidth, report.height());
        label(p, reportLink, reportText, noteSize, false, muted, Qt::AlignCenter);
        p.setPen(muted);
        p.drawLine(reportLink.left(), reportLink.bottom() - stroke, reportLink.right(), reportLink.bottom() - stroke);
        addHit(inputTransform.mapRect(reportLink), "systemReport", reportText,
               [] { QProcess::startDetached("msinfo32.exe", {}); });
        label(p, centeredText("about.noticeTop", line * 2),
              QStringLiteral("© Microsoft Corporation\n保留所有权利。"), noteSize,
              false, muted, Qt::AlignCenter);
        p.restore();
    }

  private:
    QImage m_device{QStringLiteral(":/desktop/about-computer.png")};
    QList<QPair<QString, QString>> m_details;
    QString m_model, m_subtitle;
    qreal m_titlebarHeight = 0;
};
} // namespace
DesktopController::DesktopController(QObject *parent, bool registerInput) : QObject(parent) {
    qApp->setProperty("desktopShellController", QVariant::fromValue<QObject *>(this));
    m_apps = new ApplicationCatalog(this);
    connect(m_apps, &ApplicationCatalog::finderRequested, this, [this](const QString &path) {
        if (!openFinderFolder(path))
            m_notices->post(QStringLiteral("Finder"), QStringLiteral("无法打开文件夹：%1").arg(path));
    });
    m_windows = new WindowModel(this);
    m_system = new SystemControls(this);
    m_notices = new NotificationStore(this);
    const auto action = [this](const QString &command) { dispatch(command); };
    m_dock = new DockWindow(m_apps, m_windows, action);
    m_windows->setMinimizeTarget(
        [this](const QString &executable) { return m_dock->minimizeTarget(executable); }, registerInput);
    m_bar = new MenuBarWindow(m_apps, m_windows, m_system, action);
    // Error reports are real notifications. No placeholder network or device
    // data.
    connect(m_notices, &NotificationStore::posted, this,
            [this](const QString &title, const QString &body) {
                auto *prefs = ShellPreferences::instance();
                if (NotificationStore::localAlertsMuted())
                    return;
                if (prefs->value("shell/notifications/sound").toBool())
                    QApplication::beep();
                if (!prefs->value("shell/notifications/banner", true).toBool())
                    return;
                if (m_toast) {
                    m_toast->hide();
                    delete m_toast;
                }
                auto *banner = new NotificationBanner(
                    m_notices, title, body, [this] { dispatch("notifications"); });
                m_toast = banner;
                if (auto *screen = targetScreen()) {
                    const QRect area = screen->availableGeometry();
                    const int width = qMin(380, area.width() - 24);
                    banner->present(QRect(area.right() - width - 12, area.top() + 38, width, 124));
                }
            });
    connect(m_apps, &ApplicationCatalog::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("应用程序"), error); });
    connect(m_windows, &WindowModel::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("窗口操作"), error); });
    connect(m_system, &SystemControls::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("系统控制"), error); });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            &DesktopController::apply);
    connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen *screen) {
        connect(screen, &QScreen::geometryChanged, this, [this] { apply("shell/display"); });
        connect(screen, &QScreen::availableGeometryChanged, this,
                [this] { apply("shell/display"); });
        apply("shell/display");
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] { apply("shell/display"); });
    for (auto *screen : QGuiApplication::screens()) {
        connect(screen, &QScreen::geometryChanged, this, [this] { apply("shell/display"); });
        connect(screen, &QScreen::availableGeometryChanged, this, [this] {
            if (!m_applying)
                QTimer::singleShot(0, this, [this] { apply("shell/display"); });
        });
    }
    qApp->installEventFilter(this);
    if (registerInput)
        m_input = new DesktopInput(
            action,
            [this](const QString &error) { m_notices->post(QStringLiteral("快捷键"), error); },
            this);
}
DesktopController::~DesktopController() {
    qApp->removeEventFilter(this);
    delete m_finder;
    delete m_input;
    m_input = nullptr;
    closePanels();
    delete m_about;
    delete m_toast;
    delete m_stage;
    delete m_overview;
    delete m_notificationPanel;
    delete m_control;
    delete m_search;
    delete m_bar;
    m_windows->setMinimizeTarget({});
    delete m_dock;
    m_windows->setStageEnabled(false);
    if (qApp->property("desktopShellController").value<QObject *>() == this)
        qApp->setProperty("desktopShellController", {});
}
void DesktopController::start() {
    m_started = true;
    apply();
}
QScreen *DesktopController::targetScreen() const {
    const QString wanted = ShellPreferences::instance()->value("shell/display").toString();
    for (auto *screen : QGuiApplication::screens())
        if (screen->name() == wanted)
            return screen;
    return QGuiApplication::primaryScreen();
}
void DesktopController::apply(const QString &key) {
    if (m_applying)
        return;
    m_applying = true;
    auto *prefs = ShellPreferences::instance();
    if (key.isEmpty() || key == "shell/display")
        m_dock->applyPreferences();
    if (key.isEmpty() || key == "shell/display")
        m_bar->applyPreferences();
    if (key.isEmpty() || key == "shell/theme" || key == "shell/accent" ||
        key == "shell/highlight") {
        DesktopWidget::setGlobalDarkMode(prefs->dark());
        QPalette palette = qApp->palette();
        QColor accent = prefs->accent();
        qApp->setProperty("desktopAccent", accent);
        static const QStringList highlightColors = {"#0a84ff", "#0a84ff", "#af52de",
                                                    "#ff4fa3", "#ff453a", "#ff9f0a",
                                                    "#ffd60a", "#30d158", "#8e8e93"};
        const int highlight = prefs->value("shell/highlight").toInt();
        palette.setColor(QPalette::Highlight,
                         highlight ? QColor(highlightColors.value(highlight, highlightColors[0]))
                                   : accent);
        palette.setColor(QPalette::HighlightedText, Qt::white);
        qApp->setPalette(palette);
        for (auto *widget : QApplication::allWidgets()) {
            if (auto *settings = dynamic_cast<SettingsDialog *>(widget))
                settings->setDarkAppearance(prefs->dark());
            else if (auto *dialog = dynamic_cast<MacDialog *>(widget))
                dialog->setDarkAppearance(prefs->dark());
        }
    }
    if (key.isEmpty() || key == "shell/iconStyle" || key == "shell/accent" ||
        key == "shell/wallpaperTint")
        for (auto *widget : QApplication::allWidgets())
            if (auto *surface = qobject_cast<QtGlassFlowScene *>(widget))
                surface->reloadShellAppearance();
    if (key.isEmpty() || key == "shell/motion") {
        qApp->setProperty("desktopReduceMotion", !prefs->motion());
        qApp->setProperty("windowMotionDisabled", !prefs->motion());
    }
    if (key.isEmpty() || key == "shell/sidebarSize") {
        qApp->setProperty(
            "desktopSidebarScale",
            QList<qreal>{.82, 1., 1.2}.value(prefs->value("shell/sidebarSize", 1).toInt(), 1.));
        for (auto *w : QApplication::allWidgets())
            if (auto *settings = dynamic_cast<SettingsDialog *>(w))
                settings->refreshShellPreferences();
    }
    if (key.isEmpty() || key.startsWith("shell/stage/")) {
        m_windows->setStageEnabled(prefs->value("shell/stage/enabled").toBool());
        const bool stage =
            m_windows->stageEnabled() && prefs->value("shell/stage/recent", true).toBool();
        if (stage) {
            if (!m_stage)
                m_stage = new WindowOverview(m_windows, true,
                                             [this](const QString &action) { dispatch(action); });
            m_stage->open(targetScreen());
        } else if (m_stage)
            m_stage->hide();
    }
    if (key == "shell/focus" || key.startsWith("shell/notifications/")) {
        if (m_toast) {
            if (prefs->value("shell/focus").toBool() ||
                !prefs->value("shell/notifications/enabled", true).toBool() ||
                !prefs->value("shell/notifications/banner", true).toBool() ||
                NotificationStore::localAlertsMuted()) {
                m_toast->hide();
                m_toast->deleteLater();
            } else
                m_toast->update();
        }
    }
    if (key == "shell/desktop/icons")
        WindowModel::setDesktopIconsVisible(prefs->value(key).toBool());
    if (key.isEmpty() || key.startsWith("shell/widgets/") || key.startsWith("shell/stage/"))
        applyWidgets();
    if (key.isEmpty() || key == "shell/scrollbars" || key == "shell/scrollClick")
        for (auto *widget : QApplication::allWidgets())
            if (auto *area = qobject_cast<QScrollArea *>(widget)) {
                DesktopScrollPolicy::configure(area);
            }
    m_system->setEnabled(prefs->value("shell/dock/enabled", true).toBool() ||
                         prefs->value("shell/bar/enabled", true).toBool());
    m_applying = false;
}
void DesktopController::applyWidgets() {
    auto *p = ShellPreferences::instance();
    const bool visible =
        p->value("shell/widgets/desktop", true).toBool() &&
        (!m_windows->stageEnabled() || p->value("shell/widgets/stage", true).toBool());
    DesktopWidget::setShellVisibility(visible);
    DesktopWidget::setShellDimmed(p->value("shell/widgets/alwaysDim", false).toBool());
}
void DesktopController::closePanels(QWidget *except) {
    if (m_search && m_search != except)
        m_search->dismiss();
    if (m_notificationPanel && m_notificationPanel != except)
        m_notificationPanel->dismiss();
    for (QWidget *panel : QList<QWidget *>{m_control, m_overview})
        if (panel && panel != except)
            panel->hide();
}
FinderHost *DesktopController::finderHost() {
    if (!m_finder) {
        m_finder = new FinderHost(this);
        connect(m_finder, &FinderHost::settingsRequested, this,
                [this] { dispatch(QStringLiteral("settings:Windows")); });
    }
    return m_finder;
}

bool DesktopController::openFinderFolder(const QString &path) {
    return finderHost()->open(path);
}

void DesktopController::revealFinderFile(const QString &path) {
    finderHost()->revealFile(path);
}

ExplorerWindowActivation DesktopController::prepareExplorerWindow(const ExplorerWindowState &state) {
    return finderHost()->prepareExplorerWindow(state);
}

void DesktopController::dispatch(const QString &action) {
    const auto callback = [this](const QString &command) { dispatch(command); };
    auto *prefs = ShellPreferences::instance();
    if (action == "finder:new") {
        if (!finderHost()->open({}, false))
            m_notices->post(QStringLiteral("Finder"), QStringLiteral("无法创建访达窗口"));
        return;
    }
    if (action == "finder" || action.startsWith("finder:")) {
        m_apps->launch("builtin:finder", action.startsWith("finder:") ? QStringList{action.mid(7)} : QStringList{});
        return;
    }
    if (action == "search" || action == "launchpad" || action == "panel:search") {
        if (!m_search)
            m_search = new SearchPanel(m_apps, callback, m_bar);
        if (m_search->isVisible() && m_search->launchpadMode() == (action == "launchpad")) {
            m_search->dismiss();
            return;
        }
        closePanels(m_search);
        m_search->open(action == "launchpad", targetScreen());
        return;
    }
    if (action == "notifications") {
        if (!m_notificationPanel)
            m_notificationPanel = new NotificationPanel(m_notices, callback, m_bar);
        if (m_notificationPanel->isVisible() && !m_notificationPanel->isClosing()) {
            m_notificationPanel->dismiss();
            return;
        }
        closePanels(m_notificationPanel);
        m_notificationPanel->open(targetScreen(), m_bar->anchorFor("clock"));
        return;
    }
    if (action.startsWith("panel:")) {
        QString id = action.mid(6);
        if (QStringList{"backup", "input", "user", "voice"}.contains(id)) {
            SystemControls::openSettings(id);
            return;
        }
        if (!m_control)
            m_control = new ControlCenter(m_system, callback, m_bar);
        if (m_control->isVisible() && !m_control->isDismissing() && id == "control" &&
            (!m_control->detail().isEmpty() || m_control->isEditing())) {
            m_control->back();
            return;
        }
        if (m_control->isVisible() && !m_control->isDismissing() &&
            (id == "control" || m_control->detail() == id)) {
            m_control->dismiss();
            return;
        }
        closePanels(m_control);
        m_control->open(id, {}, targetScreen());
        return;
    }
    if (action == "overview" || action.startsWith("overview:")) {
        if (!m_overview)
            m_overview = new WindowOverview(m_windows, false, callback);
        if (m_overview->isVisible()) {
            m_overview->hide();
            return;
        }
        closePanels(m_overview);
        m_overview->open(targetScreen(),
                         action.startsWith("overview:") ? action.mid(9) : QString{});
        return;
    }
    if (action.startsWith("settings")) {
        closePanels();
        const QString page = action.section(':', 1);
        if (!page.isEmpty())
            QTimer::singleShot(0, qApp, [page] {
                const QHash<QString, SettingsDialog::Page> pages = {
                    {"Desktop", SettingsDialog::Desktop},
                    {"MenuBar", SettingsDialog::MenuBar},
                    {"Windows", SettingsDialog::Windows},
                    {"Notifications", SettingsDialog::Notifications},
                    {"Appearance", SettingsDialog::Appearance},
                    {"About", SettingsDialog::About}};
                for (auto *widget : QApplication::topLevelWidgets())
                    if (auto *dialog = dynamic_cast<SettingsDialog *>(widget)) {
                        dialog->selectPage(pages.value(page, SettingsDialog::General));
                        break;
                    }
            });
        DesktopWidget::showSettingsDialog();
        return;
    }
    if (action == "library") {
        DesktopWidget::openLibrary();
        return;
    }
    if (action.startsWith("pin:")) {
        m_dock->pin(action.mid(4));
        return;
    }
    if (action == "toggleStage") {
        prefs->setValue("shell/stage/enabled", !prefs->value("shell/stage/enabled").toBool());
        return;
    }
    if (action == "showDesktop") {
        closePanels();
        WindowModel::showDesktop();
        return;
    }
    if (action == "hideApp") {
        m_windows->hideApplication(m_windows->activeWindow().executable);
        return;
    }
    if (action == "hideOthers") {
        m_windows->hideApplication(m_windows->activeWindow().executable, true);
        return;
    }
    if (action == "showAll") {
        m_windows->restoreHidden();
        return;
    }
    if (action == "closeActive") {
        const auto active = m_windows->activeWindow();
        auto *modal = QApplication::activeModalWidget();
        if (active.process == QCoreApplication::applicationPid()) {
            if (active.executable == "builtin:finder") {
                if (modal) return;
                for (auto *window : QGuiApplication::topLevelWindows())
                    if (window->winId() == active.id && window->property("desktopApplicationId").toString() == "builtin:finder") {
                        window->close();
                        return;
                    }
                return;
            }
            auto *window = QWidget::find(WId(active.id));
            if (!window || !window->isVisible() ||
                !window->property("desktopApplicationWindow").toBool())
                return;
            if (modal) {
                auto *owner = modal;
                while (owner && owner != window)
                    owner = owner->parentWidget();
                if (owner)
                    modal->close();
                return;
            }
            if (!window->isEnabled())
                return;
        } else if (modal) {
            // A local modal must not close an unrelated retained application.
            return;
        }
#ifdef Q_OS_WIN
        DWORD process = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(active.id), &process);
        if (!process || process != active.process)
            return;
#endif
        m_windows->closeWindow(active.id);
        return;
    }
    if (action == "revealActive") {
        const auto active = m_windows->activeWindow();
        m_apps->reveal(active.executable);
        return;
    }
    if (action.startsWith("window:")) {
        const quintptr id = m_windows->activeWindow().id;
        const QString operation = action.mid(7);
        if (operation == "minimize")
            m_windows->minimize(id);
        else
            m_windows->tile(id, operation);
        return;
    }
    if (action.startsWith("minimizeId:")) {
        m_windows->minimize(action.mid(11).toULongLong());
        return;
    }
    if (action.startsWith("tileId:")) {
        const QStringList parts = action.split(':');
        if (parts.size() == 3)
            m_windows->tile(parts[1].toULongLong(), parts[2].toInt());
        return;
    }
    if (action.startsWith("edit:")) {
        editCommand(action.mid(5));
        return;
    }
    if (action.startsWith("power:")) {
        power(action.mid(6));
        return;
    }
    if (action.startsWith("location:")) {
        const QString id = action.mid(9);
        const QHash<QString, QStandardPaths::StandardLocation> locations = {
            {"home", QStandardPaths::HomeLocation},
            {"desktop", QStandardPaths::DesktopLocation},
            {"documents", QStandardPaths::DocumentsLocation},
            {"downloads", QStandardPaths::DownloadLocation},
            {"pictures", QStandardPaths::PicturesLocation},
            {"music", QStandardPaths::MusicLocation},
            {"videos", QStandardPaths::MoviesLocation}};
        if (locations.contains(id))
            m_apps->launch("builtin:finder", {QStandardPaths::writableLocation(locations.value(id))});
        else if (id == "applications")
            QProcess::startDetached("explorer.exe", {"shell:AppsFolder"});
        else if (id == "computer")
            QProcess::startDetached("explorer.exe", {"shell:MyComputerFolder"});
        else if (id == "network")
            QProcess::startDetached("explorer.exe", {"shell:NetworkPlacesFolder"});
        else if (id == "trash")
            m_apps->launch("builtin:trash");
        return;
    }
    if (action == "screenshot") {
        closePanels();
        QDesktopServices::openUrl(QUrl("ms-screenclip:"));
        return;
    }
    if (action == "clipboard") {
#ifdef Q_OS_WIN
        INPUT keys[4]{};
        for (auto &key : keys)
            key.type = INPUT_KEYBOARD;
        keys[0].ki.wVk = VK_LWIN;
        keys[1].ki.wVk = 'V';
        keys[2].ki.wVk = 'V';
        keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].ki.wVk = VK_LWIN;
        keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
#endif
        return;
    }
    if (action == "emptyTrash") {
        QTimer::singleShot(0, this, [this] { finderHost()->emptyTrash(); });
        return;
    }
    if (action == "systemInformation") {
        QProcess::startDetached("msinfo32.exe", {});
        return;
    }
    if (action == "taskmanager") {
        QProcess::startDetached("taskmgr.exe", {});
        return;
    }
    if (action == "store") {
        QDesktopServices::openUrl(QUrl("ms-windows-store:"));
        return;
    }
    if (action == "aboutComputer") {
        if (!m_about)
            m_about = new ComputerPanel;
        auto *screen = targetScreen();
        if (!screen)
            return;
        const QRect area = screen->availableGeometry();
        QSize size = ComputerPanel::referenceSize();
        if (size.width() > area.width() || size.height() > area.height())
            size.scale(area.size(), Qt::KeepAspectRatio);
        const int x = area.left() + (area.width() - size.width()) / 2;
        const int y = area.top() + qRound((area.height() - size.height()) * aboutMetric("about.verticalPosition"));
        m_about->present(QRect(QPoint(x, y), size));
        return;
    }
    if (action == "help") {
        QString file =
            QDir(QCoreApplication::applicationDirPath()).filePath("docs/desktop/使用说明.md");
        if (!QFileInfo::exists(file))
            file = QDir(QCoreApplication::applicationDirPath())
                       .filePath("../../docs/desktop/使用说明.md");
        QDesktopServices::openUrl(QUrl::fromLocalFile(file));
    }
}
void DesktopController::editCommand(const QString &command) {
#ifdef Q_OS_WIN
    const QHash<QString, int> keys = {{"undo", 'Z'}, {"redo", 'Y'},  {"cut", 'X'},
                                      {"copy", 'C'}, {"paste", 'V'}, {"all", 'A'}};
    if (!keys.contains(command))
        return;
    const auto active = m_windows->activeWindow();
    const quintptr target = active.id;
    if (active.process == QCoreApplication::applicationPid()) {
        auto *window = QWidget::find(WId(target));
        if (!window || !window->isVisible() ||
            !window->property("desktopApplicationWindow").toBool())
            return;
        if (auto *modal = QApplication::activeModalWidget()) {
            auto *owner = modal;
            while (owner && owner != window)
                owner = owner->parentWidget();
            if (!owner)
                return;
            window = modal;
        }
        if (!window->isEnabled())
            return;
        QPointer<QWidget> focus = window->focusWidget();
        if (!focus || !focus->isVisible() || !focus->isEnabled())
            return;
        // Menus already retain the owning editor. Deliver within this process
        // without global keyboard injection or a foreground-activation race.
        focus->setFocus(Qt::ShortcutFocusReason);
        QKeyEvent press(QEvent::KeyPress, keys.value(command), Qt::ControlModifier);
        QCoreApplication::sendEvent(focus, &press);
        if (focus) {
            QKeyEvent release(QEvent::KeyRelease, keys.value(command), Qt::ControlModifier);
            QCoreApplication::sendEvent(focus, &release);
        }
        return;
    }
    // A local modal sheet must never forward edits to a previously active app.
    if (QApplication::activeModalWidget())
        return;
    DWORD targetProcess = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(target), &targetProcess);
    if (!targetProcess || targetProcess == GetCurrentProcessId() ||
        (active.process && active.process != targetProcess) || !m_windows->activate(target))
        return;
    QTimer::singleShot(50, this, [target, targetProcess, key = keys.value(command)] {
        DWORD currentProcess = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(target), &currentProcess);
        if (currentProcess != targetProcess ||
            GetForegroundWindow() != reinterpret_cast<HWND>(target))
            return;
        INPUT input[4]{};
        for (auto &i : input)
            i.type = INPUT_KEYBOARD;
        input[0].ki.wVk = VK_CONTROL;
        input[1].ki.wVk = WORD(key);
        input[2].ki.wVk = WORD(key);
        input[2].ki.dwFlags = KEYEVENTF_KEYUP;
        input[3].ki.wVk = VK_CONTROL;
        input[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, input, sizeof(INPUT));
    });
#else
    Q_UNUSED(command);
#endif
}
void DesktopController::power(const QString &command) {
#ifdef Q_OS_WIN
    if (command == "lock") {
        LockWorkStation();
        return;
    }
    const QHash<QString, QString> titles = {
        {"sleep", "睡眠"}, {"restart", "重新启动"}, {"shutdown", "关机"}, {"signout", "退出登录"}};
    if (!titles.contains(command))
        return;
    if (!MacMessageDialog::confirm(nullptr, titles.value(command),
            QStringLiteral("确定要%1吗？请先保存正在编辑的内容。").arg(titles.value(command)),
            titles.value(command), true))
        return;
    if (command == "sleep")
        SetSuspendState(FALSE, FALSE, FALSE);
    else if (command == "signout")
        ExitWindowsEx(EWX_LOGOFF, 0);
    else
        QProcess::startDetached("shutdown.exe", {command == "restart" ? "/r" : "/s", "/t", "0"});
#else
    Q_UNUSED(command);
#endif
}
bool DesktopController::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::Show) {
        if (auto *area = qobject_cast<QScrollArea *>(object))
            DesktopScrollPolicy::configure(area);
        if (auto *widget = dynamic_cast<DesktopWidget *>(object)) {
            if (!widget->instanceId().startsWith("gallery-preview") && !m_widgetsPending) {
                m_widgetsPending = true;
                QTimer::singleShot(0, this, [this] {
                    m_widgetsPending = false;
                    applyWidgets();
                });
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress) {
        if (auto *bar = qobject_cast<QScrollBar *>(object)) {
            if (bar->property("desktopAbsoluteTrackClick").toBool()) {
                auto *mouse = static_cast<QMouseEvent *>(event);
                QStyleOptionSlider option;
                option.initFrom(bar);
                option.orientation = bar->orientation();
                option.minimum = bar->minimum();
                option.maximum = bar->maximum();
                option.sliderPosition = bar->sliderPosition();
                option.sliderValue = bar->value();
                option.pageStep = bar->pageStep();
                const auto control = bar->style()->hitTestComplexControl(
                    QStyle::CC_ScrollBar, &option, mouse->position().toPoint(), bar);
                if (control == QStyle::SC_ScrollBarAddPage ||
                    control == QStyle::SC_ScrollBarSubPage) {
                    const int extent =
                        bar->orientation() == Qt::Vertical ? bar->height() : bar->width();
                    const int point = bar->orientation() == Qt::Vertical ? mouse->position().y()
                                                                         : mouse->position().x();
                    bar->setValue(QStyle::sliderValueFromPosition(bar->minimum(), bar->maximum(),
                                                                  point, extent));
                    return true;
                }
            }
        }
    }
    return QObject::eventFilter(object, event);
}



