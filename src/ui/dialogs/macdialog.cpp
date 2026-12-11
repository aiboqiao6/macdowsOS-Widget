#include "macdialog.h"
#include "windowtransitions.h"
#include "titlebaractions.h"
#include "app/appsettings.h"
#include "app/fontsettings.h"
#include "rendering/nativewindows.h"
#include "ui/settings/settingsappearance.h"
#include "ui/settings/settingscontrolpaint.h"
#include "ui/settings/textcontrols.h"
#include "ui/menus/liquidglassmenu.h"
#include "rendering/liquidglasswidget.h"
#include "shell/settings/shellpreferences.h"
#include <QTimer>
#include <QChronoTimer>

#include <QApplication>
#include <QComboBox>
#include <QSignalBlocker>
#include <QGridLayout>
#include <QDateEdit>
#include <QAbstractItemView>
#include <QAbstractItemModel>
#include <QDialogButtonBox>
#include <QEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStyle>
#include <QToolButton>
#include <QTextLayout>
#include <QGlyphRun>
#include <QRawFont>
#include <QVBoxLayout>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
class TrafficButton final : public QPushButton {
  public:
    TrafficButton(QWidget *theme, QWidget *parent) : QPushButton(parent), m_theme(theme) {}

  protected:
    void paintEvent(QPaintEvent *) override {
        if (isEnabled()) {
            SettingsAppearance::paintControl(m_theme, this);
        } else {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(SettingsAppearance::color(m_theme, "separator"), 1));
            p.setBrush(SettingsAppearance::color(m_theme, "input"));
            p.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));
        }
    }

  private:
    QWidget *m_theme;
};
class AlertButton final : public AppText::Control<QPushButton> {
  public:
    using AppText::Control<QPushButton>::Control;

  protected:
    void paintEvent(QPaintEvent *event) override {
        AppText::Control<QPushButton>::paintEvent(event);
        if (!hasFocus() || !window()->property("macKeyboardNavigation").toBool())
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor ring = property("primary").toBool()
                                ? QColor("#b5d7ff")
                                : SettingsAppearance::color(window(), "accent");
        p.setPen(QPen(ring, 2));
        p.setBrush(Qt::NoBrush);
        const qreal radius = qMax(0, height() - 2) * .5;
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius, radius);
    }
};
// Center short alert text by visible glyphs, including the side bearings of
// punctuation. Keep QLabel's selection, wrapping and accessibility behavior.
class AlertLabel final : public AppText::Label {
  public:
    using AppText::Label::Label;

  protected:
    bool event(QEvent *event) override {
        const bool result = AppText::Label::event(event);
        if (!m_adjusting && (event->type() == QEvent::Resize ||
                             event->type() == QEvent::FontChange ||
                             event->type() == QEvent::StyleChange ||
                             event->type() == QEvent::PolishRequest))
            centerVisibleText();
        return result;
    }

  private:
    void centerVisibleText() {
        m_adjusting = true;
        QMargins margins;
        if (!text().isEmpty() && text().size() <= 512 &&
            !text().contains(QLatin1Char('\n'))) {
            QTextLayout layout(text(), font(), this);
            layout.beginLayout();
            const auto line = layout.createLine();
            layout.endLayout();
            QRectF ink;
            // Wrapped explanations retain normal layout and avoid glyph-outline work.
            if (line.isValid() && line.naturalTextWidth() <= width()) {
                for (const auto &run : layout.glyphRuns()) {
                    const auto glyphs = run.glyphIndexes();
                    const auto positions = run.positions();
                    for (qsizetype i = 0; i < glyphs.size(); ++i) {
                        const auto bounds = run.rawFont().pathForGlyph(glyphs[i]).boundingRect();
                        if (!bounds.isEmpty())
                            ink |= bounds.translated(positions[i]);
                    }
                }
            }
            if (line.isValid() && !ink.isEmpty()) {
                const int correction = qRound(line.naturalTextWidth() - 2 * ink.center().x());
                // Padding must never turn a fitting line into a wrapped one.
                if (line.naturalTextWidth() + qAbs(correction) <= width())
                    margins = QMargins(qMax(0, correction), 0, qMax(0, -correction), 0);
            }
        }
        if (margins != contentsMargins())
            setContentsMargins(margins);
        m_adjusting = false;
    }
    bool m_adjusting = false;
};
class AlertScrollArea final : public QScrollArea {
  public:
    using QScrollArea::QScrollArea;

  protected:
    void keyPressEvent(QKeyEvent *event) override {
        // An alert has no horizontal navigation. Home/End reach the complete
        // explanation instead of targeting the disabled horizontal scrollbar.
        if (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::ControlModifier) {
            if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
                verticalScrollBar()->triggerAction(event->key() == Qt::Key_Home
                                                       ? QAbstractSlider::SliderToMinimum
                                                       : QAbstractSlider::SliderToMaximum);
                event->accept();
                return;
            }
        }
        QScrollArea::keyPressEvent(event);
    }
};
class CalendarDay final : public QPushButton {
  public:
    explicit CalendarDay(QWidget *parent) : QPushButton(parent) {
        setFocusPolicy(Qt::NoFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setObjectName("macCalendarDay");
        setCursor(Qt::PointingHandCursor);
    }
    QDate date;
    bool selected = false, currentMonth = true;
    QSize sizeHint() const override { return {38, 34}; }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter destination(this);
        destination.setRenderHint(QPainter::Antialiasing);
        const QRectF area = QRectF(rect()).adjusted(2, 2, -2, -2);
        const QColor accent = SettingsAppearance::color(window(), "accent");
        if (selected || underMouse()) {
            destination.setPen(Qt::NoPen);
            destination.setBrush(selected ? accent : SettingsAppearance::color(window(), "hover"));
            destination.drawRoundedRect(area, 7, 7);
        }
        if (date == QDate::currentDate() && !selected) {
            destination.setPen(QPen(accent, 1));
            destination.setBrush(Qt::NoBrush);
            destination.drawRoundedRect(area, 7, 7);
        }
        AppText::PaintDevice device(destination);
        QPainter text(&device);
        text.setFont(font());
        text.setPen(!isEnabled() ? SettingsAppearance::color(window(), "secondary").darker(125)
                    : selected   ? QColor(Qt::white)
                                 : SettingsAppearance::color(window(), currentMonth ? "foreground"
                                                                                    : "secondary"));
        text.drawText(rect(), Qt::AlignCenter, this->text());
    }
};
class MacDatePicker final : public QWidget {
  public:
    MacDatePicker(QDateEdit *date, QWidget *theme)
        : QWidget(date, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint),
          m_date(date), m_cursor(date->date()) {
        setObjectName("macDatePicker");
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        setFocusPolicy(Qt::StrongFocus);
        AppFonts::useInterfaceText(this);
        SettingsAppearance::load(this);
        setProperty("settingsDark", theme->property("settingsDark"));
        setPalette(theme->palette());
        setStyleSheet(
            SettingsAppearance::stylesheet(this) +
            QStringLiteral(
                "QPushButton {background:transparent;border:0;padding:3px "
                "6px;min-height:22px;border-radius:6px;}"
                "QPushButton:hover {background:%1;}"
                "QSpinBox {background:transparent;border:0;padding:3px;min-height:22px;}"
                "QSpinBox QLineEdit {background:transparent;border:0;padding:0;min-height:0;}")
                .arg(SettingsAppearance::color(this, "input").name()));
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(12, 10, 12, 12);
        root->setSpacing(4);
        auto *header = new QHBoxLayout;
        m_previous = new QPushButton(QStringLiteral("‹"), this);
        m_previous->setAccessibleName(QStringLiteral("上个月"));
        m_previous->setFixedWidth(30);
        header->addWidget(m_previous);
        m_month = new QPushButton(this);
        m_month->setObjectName("macCalendarMonth");
        m_month->setAccessibleName(QStringLiteral("选择月份"));
        header->addWidget(m_month, 1);
        m_year = new AppText::SpinBox(this);
        m_year->setObjectName("macCalendarYear");
        m_year->setAccessibleName(QStringLiteral("年份"));
        m_year->setRange(date->minimumDate().year(), date->maximumDate().year());
        m_year->setButtonSymbols(QAbstractSpinBox::NoButtons);
        m_year->setKeyboardTracking(false);
        m_year->setAlignment(Qt::AlignCenter);
        m_year->setFixedWidth(72);
        header->addWidget(m_year);
        m_next = new QPushButton(QStringLiteral("›"), this);
        m_next->setAccessibleName(QStringLiteral("下个月"));
        m_next->setFixedWidth(30);
        header->addWidget(m_next);
        root->addLayout(header);
        auto *grid = new QGridLayout;
        grid->setHorizontalSpacing(2);
        grid->setVerticalSpacing(1);
        const QStringList weekdays{QStringLiteral("一"), QStringLiteral("二"), QStringLiteral("三"),
                                   QStringLiteral("四"), QStringLiteral("五"), QStringLiteral("六"),
                                   QStringLiteral("日")};
        for (int i = 0; i < 7; ++i) {
            auto *label = new AppText::Label(weekdays[i], this);
            label->setAlignment(Qt::AlignCenter);
            label->setFixedHeight(25);
            grid->addWidget(label, 0, i);
        }
        for (int i = 0; i < 42; ++i) {
            auto *day = new CalendarDay(this);
            m_days.append(day);
            grid->addWidget(day, i / 7 + 1, i % 7);
            connect(day, &QPushButton::clicked, this, [this, day] { choose(day->date); });
        }
        root->addLayout(grid);
        connect(m_previous, &QPushButton::clicked, this,
                [this] { moveCursor(m_cursor.addMonths(-1)); });
        connect(m_next, &QPushButton::clicked, this, [this] { moveCursor(m_cursor.addMonths(1)); });
        connect(m_year, &QSpinBox::valueChanged, this, [this](int year) {
            const QDate first(year, m_cursor.month(), 1);
            moveCursor(QDate(year, m_cursor.month(), qMin(m_cursor.day(), first.daysInMonth())));
        });
        auto *months = new LiquidGlassMenu(font(), this);
        months->setHostWidget(this);
        for (int month = 1; month <= 12; ++month) {
            auto *action = months->addAction(QLocale(QLocale::Chinese).monthName(month));
            action->setCheckable(true);
            connect(action, &QAction::triggered, this, [this, month] {
                const QDate first(m_cursor.year(), month, 1);
                moveCursor(QDate(first.year(), month, qMin(m_cursor.day(), first.daysInMonth())));
            });
        }
        connect(m_month, &QPushButton::clicked, this, [this, months] {
            if (months->isVisible()) {
                months->dismissFromAnchor();
                return;
            }
            const auto actions = months->actions();
            for (int month = 0; month < actions.size(); ++month)
                actions.at(month)->setChecked(month + 1 == m_cursor.month());
            const QRect anchor(m_month->mapToGlobal(QPoint()), m_month->size());
            months->popup(anchor.bottomLeft() + QPoint(0, 1), anchor);
        });
        resize(336, 315);
        refresh();
    }
    static void open(QDateEdit *date, QWidget *theme) {
        auto *picker = new MacDatePicker(date, theme);
        const QRect anchor(date->mapToGlobal(QPoint()), date->size());
        const QRect work = date->screen()->availableGeometry();
        int x = anchor.left(), y = anchor.bottom() + 4;
        if (y + picker->height() > work.bottom())
            y = anchor.top() - picker->height() - 4;
        picker->move(qBound(work.left(), x, qMax(work.left(), work.right() - picker->width() + 1)),
                     qBound(work.top(), y, qMax(work.top(), work.bottom() - picker->height() + 1)));
        picker->show();
        picker->setFocus(Qt::PopupFocusReason);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(SettingsAppearance::color(this, "group"));
        p.setPen(QPen(SettingsAppearance::color(this, "rim"), 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 12, 12);
    }
    void keyPressEvent(QKeyEvent *event) override {
        QDate next = m_cursor;
        switch (event->key()) {
        case Qt::Key_Left:
            next = next.addDays(-1);
            break;
        case Qt::Key_Right:
            next = next.addDays(1);
            break;
        case Qt::Key_Up:
            next = next.addDays(-7);
            break;
        case Qt::Key_Down:
            next = next.addDays(7);
            break;
        case Qt::Key_PageUp:
            next = next.addMonths(-1);
            break;
        case Qt::Key_PageDown:
            next = next.addMonths(1);
            break;
        case Qt::Key_Home:
            next = QDate::currentDate();
            break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            choose(next);
            return;
        case Qt::Key_Escape:
            close();
            return;
        default:
            QWidget::keyPressEvent(event);
            return;
        }
        moveCursor(next);
        event->accept();
    }

  private:
    void choose(QDate date) {
        if (m_date)
            m_date->setDate(date);
        close();
    }
    void moveCursor(QDate date) {
        if (!m_date || !date.isValid())
            return;
        m_cursor = qBound(m_date->minimumDate(), date, m_date->maximumDate());
        refresh();
    }
    void refresh() {
        if (!m_date)
            return;
        const QDate first(m_cursor.year(), m_cursor.month(), 1);
        const QDate start = first.addDays(1 - first.dayOfWeek());
        m_month->setText(QLocale(QLocale::Chinese).monthName(m_cursor.month()));
        const QSignalBlocker blocked(m_year);
        m_year->setValue(m_cursor.year());
        m_previous->setEnabled(
            first > QDate(m_date->minimumDate().year(), m_date->minimumDate().month(), 1));
        m_next->setEnabled(first <
                           QDate(m_date->maximumDate().year(), m_date->maximumDate().month(), 1));
        for (int i = 0; i < m_days.size(); ++i) {
            auto *day = m_days[i];
            day->date = start.addDays(i);
            day->selected = day->date == m_cursor;
            day->currentMonth = day->date.month() == m_cursor.month();
            day->setText(QString::number(day->date.day()));
            day->setAccessibleName(day->date.toString(QStringLiteral("yyyy 年 M 月 d 日")));
            day->setEnabled(day->date >= m_date->minimumDate() &&
                            day->date <= m_date->maximumDate());
            day->update();
        }
        setAccessibleName(QStringLiteral("选择日期：") +
                          m_cursor.toString(QStringLiteral("yyyy 年 M 月 d 日")));
    }
    QPointer<QDateEdit> m_date;
    QDate m_cursor;
    QPushButton *m_previous = nullptr, *m_next = nullptr, *m_month = nullptr;
    QSpinBox *m_year = nullptr;
    QList<CalendarDay *> m_days;
};
bool darkAppearance(QWidget *parent) {
    for (auto *window = parent; window; window = window->parentWidget())
        if (window->property("settingsDark").isValid())
            return window->property("settingsDark").toBool();
    return AppSettings().value(QStringLiteral("appearance/darkMode"), false).toBool();
}
} // namespace

// A child GL surface preserves QDialog's modal loop, keyboard handling and result codes.
// Only validated external pixels enter the cache; our own native window is excluded.
class MacAlertSurface final : public QtGlassFlowScene {
  public:
    explicit MacAlertSurface(MacDialog *host) : QtGlassFlowScene(host), m_host(host) {
        setObjectName(QStringLiteral("macMessageGlass"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setAnimationEnabled(false);
        setLiquidGlassSurface(LiquidGlassStyle::Surface::Alert);
        m_object = addGlassObject({}, host->size());
        updateCaptureCadence();
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(this, &QtGlassFlowScene::displayCadenceChanged, this, [this] {
            updateCaptureCadence();
        });
        connect(&m_timer, &QChronoTimer::timeout, this, [this] { refreshBackdrop(); });
        host->installEventFilter(this);
        connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
                [this](const QString &key) {
                    if (key.startsWith("material/") || key.startsWith("appearance/") ||
                        key.startsWith("performance/") || key == "shell/wallpaperTint")
                        synchronizeMaterial();
                });
        synchronizeMaterial();
        fit();
    }
    ~MacAlertSurface() override { DesktopCapture::setFrameListener(this, {}); }
    void updateCaptureCadence() {
        const bool realtime = ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
        setRealtimeBackdropRendering(realtime);
        m_timer.setInterval(realtime ? displayFrameInterval(screen()) : std::chrono::milliseconds(250));
    }
    void synchronizeMaterial() {
        updateCaptureCadence();
        reloadMaterialFromSettings(m_host->property("settingsDark").toBool(), true);
        AppSettings settings;
        const float scale = qBound(.5f, settings.value("performance/renderScale", .6).toFloat(), 1.5f);
        const bool scaleChanged = !qFuzzyCompare(scale, renderScale());
        setRenderScale(scale);
        setImageAntialiasingEnabled(settings.value("appearance/imageAntialiasing", true).toBool());
        if (scaleChanged && canSample())
            resetBackdrop();
    }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (object == m_host) {
            switch (event->type()) {
            case QEvent::Show:
            case QEvent::WindowStateChange:
                if (canSample()) {
                    m_frameNotificationsActive = !ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
#ifdef QT_TESTLIB_LIB
                    m_frameNotificationsActive &= !property("forcePopupPollingForTest").toBool();
#endif
                    if (m_frameNotificationsActive)
                        DesktopCapture::setFrameListener(this, [this] {
                            if (!canSample()) return;
                            m_frameAvailable = true;
                            refreshBackdrop();
                        });
                    resetBackdrop();
                    m_timer.start();
                } else {
                    stopBackdrop();
                }
                break;
            case QEvent::Hide:
                stopBackdrop();
                break;
            case QEvent::Resize:
                fit();
                [[fallthrough]];
            case QEvent::Move:
            case QEvent::WinIdChange:
            case QEvent::ScreenChangeInternal:
                if (canSample())
                    resetBackdrop();
                break;
            default:
                break;
            }
        }
        return QtGlassFlowScene::eventFilter(object, event);
    }

  private:
    bool canSample() const { return m_host->isVisible() && !m_host->isMinimized(); }
    void stopBackdrop() {
        DesktopCapture::setFrameListener(this, {});
        m_frameNotificationsActive = false;
        m_frameAvailable = false;
        m_timer.stop();
        ++m_generation;
        m_pending = false;
        m_cache.clear();
        m_last = {};
    }
    void fit() {
        setGeometry(m_host->rect());
        setGlassObjectGeometry(m_object, QPointF(.5, .5), QSizeF(width() - 1, height() - 1));
        // Reference outline: about 50 physical pixels at DPR 1.25.
        setGlassObjectCornerRadius(m_object, 40.f);
    }
    QRect captureArea() const { return QRect(m_host->mapToGlobal(QPoint()), m_host->size()); }
    void resetBackdrop() {
        if (!canSample()) return;
        ++m_generation;
        m_pending = false;
        m_cache.clear();
        m_last = {};
        m_frameAvailable = false;
        updateCaptureCadence();
        QTimer::singleShot(0, this, [this] { refreshBackdrop(); });
    }
    void refreshBackdrop() {
        if (!canSample() || m_pending || !m_host->internalWinId())
            return;
        m_pending = true;
        m_frameAvailable = false;
        const quint64 generation = m_generation;
        const QRect area = captureArea();
        const WId id = m_host->internalWinId();
        const bool realtime = ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
        DesktopCapture::request(
            area, devicePixelRatioF() * renderScale(), id, this,
            [this, generation, area, id, realtime](DesktopCapture::Frame frame) {
                if (generation != m_generation)
                    return;
                m_pending = false;
                if (!canSample())
                    return;
                if (area != captureArea() || id != m_host->internalWinId()) {
                    resetBackdrop();
                    return;
                }
                const QImage image = LiquidGlassWidget::mergeDesktopBackdrop(m_cache, std::move(frame), area, id, realtime);
                if (!realtime && image.isNull())
                    return;
                const bool changed = realtime || image != m_last;
                if (changed) {
                    m_last = image;
                    setBackgroundImage(image);
                }
                if (m_frameAvailable)
                    QTimer::singleShot(0, this, [this, generation] {
                        if (generation == m_generation && m_frameAvailable) refreshBackdrop();
                    });
            },
            1, true, false, realtime);
    }
    MacDialog *m_host;
    QChronoTimer m_timer;
    DesktopCapture::Cache m_cache;
    QImage m_last;
    quint64 m_generation = 0;
    bool m_pending = false;
    bool m_frameNotificationsActive = false, m_frameAvailable = false;
    int m_object = -1;
};

MacDialog::MacDialog(QWidget *parent, Qt::WindowFlags type, Presentation presentation)
    : QDialog(parent, type | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint),
      m_alert(presentation == Presentation::Alert) {
    MacUi::install();
    setProperty("macDialog", true);
    setProperty("desktopApplicationWindow", !m_alert && windowType() == Qt::Window);
    setProperty("macAlert", m_alert);
    // Alert selectors need the final name before ancestor style rules are cached.
    setObjectName(m_alert ? QStringLiteral("macMessageDialog") : QStringLiteral("macDialog"));
    setAttribute(Qt::WA_TranslucentBackground);
    AppFonts::useInterfaceText(this);
    SettingsAppearance::load(this);
    setProperty("settingsDark", darkAppearance(parent));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(m_alert ? 0 : 1, m_alert ? 0 : 1, m_alert ? 0 : 1, m_alert ? 0 : 1);
    root->setSpacing(0);
    m_toolbar = new QWidget(this);
    m_toolbar->setObjectName(QStringLiteral("macWindowToolbar"));
    m_toolbar->installEventFilter(this);
    auto *bar = new QHBoxLayout(m_toolbar);
    bar->setContentsMargins(18, 0, 18, 0);
    bar->setSpacing(9);
    const QStringList names{QStringLiteral("关闭"), QStringLiteral("最小化"),
                            QStringLiteral("缩放窗口")};
    for (int i = 0; i < 3; ++i) {
        auto *button = new TrafficButton(this, m_toolbar);
        button->setObjectName(QStringList{QStringLiteral("macClose"), QStringLiteral("macMinimize"),
                                          QStringLiteral("macZoom")}
                                  .at(i));
        button->setProperty("traffic", true);
        button->setProperty("settingsPaint", QStringLiteral("traffic"));
        button->setProperty("trafficIndex", i);
        button->setAutoDefault(false);
        button->setAccessibleName(names[i]);
        button->setToolTip(names[i]);
        button->setFixedSize(14, 14);
        button->setCursor(Qt::PointingHandCursor);
        bar->addWidget(button);
        if (i == 0)
            connect(button, &QPushButton::clicked, this, [this] { close(); });
        else if (i == 1) {
            m_minimize = button;
            connect(button, &QPushButton::clicked, this, [this] { MacUi::minimizeTitleWindow(this); });
        } else {
            m_zoom = button;
            connect(button, &QPushButton::clicked, this,
                    [this] { MacUi::toggleTitleZoom(this); });
        }
    }
    m_title = new AppText::Label(m_toolbar);
    m_title->setObjectName(QStringLiteral("macWindowTitle"));
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    bar->addWidget(m_title, 1);
    bar->addSpacing(60);
    root->addWidget(m_toolbar);
    m_body = new QWidget(this);
    m_body->setObjectName(QStringLiteral("macWindowBody"));
    root->addWidget(m_body, 1);
    connect(this, &QWidget::windowTitleChanged, m_title, &QLabel::setText);
    m_toolbar->setVisible(!m_alert);
    if (m_alert) {
        m_alertSurface = new MacAlertSurface(this);
        m_alertSurface->lower();
        m_body->raise();
    }
    setResizable(false);
    applyTheme();
}

MacDialog::~MacDialog() {
    if (m_registeredWindow)
        NativeWindows::unregisterGlassWindow(m_registeredWindow);
}

void MacDialog::setDarkAppearance(bool dark) {
    setProperty("settingsDark", dark);
    applyTheme();
}

void MacDialog::setResizable(bool enabled) {
    m_resizable = enabled && !m_alert;
    m_minimize->setEnabled(m_resizable && !isModal());
    m_zoom->setEnabled(m_resizable);
}

void MacDialog::applyTheme() {
    if (m_applyingTheme)
        return;
    m_applyingTheme = true;
    QString css = SettingsAppearance::stylesheet(this);
    css += QStringLiteral(R"(
QDialogButtonBox { button-layout:1; }
QDialog[macDialog=true], QWidget#macWindowBody, QWidget#macWindowToolbar { background:transparent; border:0; }
QLabel#macWindowTitle { font-weight:600; }
QPushButton[primary=true] { background:%1; color:white; border-color:%1; padding:6px 18px; }
QPushButton[primary=true]:hover { background:%2; }
QPushButton[destructive=true] { color:#ed4c55; }
QPushButton[primary=true][destructive=true] { color:white; background:#d73545; border-color:#d73545; }
QPushButton:default { border-color:%1; }
QPushButton, QToolButton { padding:6px 12px; }
QToolButton { background:%3; color:%4; border:1px solid %5; border-radius:7px; }
QToolButton:hover { background:%6; }
QToolButton::menu-indicator { image:none; }
QLineEdit, QDateEdit, QSpinBox, QDoubleSpinBox { background:%3; border:1px solid %5; border-radius:7px; padding:6px 8px; min-height:20px; }
QPlainTextEdit, QTextEdit, QTextBrowser, QListWidget, QTreeView { background:%7; color:%4; border:1px solid %5; border-radius:9px; selection-background-color:%1; selection-color:white; outline:0; }
QAbstractItemView::item { padding:5px 7px; border:0; border-radius:5px; }
QAbstractItemView::item:hover { background:%6; }
QAbstractItemView::item:selected { background:%1; color:white; }
QHeaderView::section { background:%7; color:%8; padding:6px 8px; border:0; border-bottom:1px solid %5; }
QTreeView::branch { background:transparent; }
QComboBox { background:%3; border:1px solid %5; padding:6px 30px 6px 9px; min-height:20px; border-radius:7px; }
QComboBox::drop-down { border:0; width:26px; }
QComboBox::down-arrow { image:url(:/settings/chevron-down.svg); width:10px; height:10px; }
QAbstractSpinBox::up-button { subcontrol-origin:border; subcontrol-position:top right; width:23px; height:17px; border:0; }
QAbstractSpinBox::down-button { subcontrol-origin:border; subcontrol-position:bottom right; width:23px; height:17px; border:0; }
QAbstractSpinBox::up-arrow { image:url(:/settings/chevron-up.svg); width:9px; height:7px; }
QAbstractSpinBox::down-arrow { image:url(:/settings/chevron-down.svg); width:9px; height:7px; }
QDateEdit::drop-down { border:0; width:24px; }
QDateEdit::down-arrow { image:url(:/settings/chevron-down.svg); width:10px; height:10px; }
QCheckBox { spacing:8px; }
QCheckBox::indicator { width:38px; height:20px; image:url(:/settings/toggle-off.svg); }
QCheckBox::indicator:checked { image:url(:/settings/toggle-on.svg); }
QCheckBox::indicator:disabled { image:url(:/settings/toggle-disabled.svg); }
QTabWidget::pane { border:1px solid %5; border-radius:9px; background:%7; }
QTabBar::tab { background:%3; color:%8; border:0; border-radius:6px; padding:7px 15px; margin:3px; }
QTabBar::tab:selected { background:%1; color:white; }
QSplitter::handle { background:transparent; width:9px; height:9px; }
QCalendarWidget QWidget { background:%7; color:%4; }
QCalendarWidget QAbstractItemView { border:0; border-radius:8px; selection-background-color:%1; }
QCalendarWidget QToolButton { border:0; background:transparent; padding:7px; }
QCalendarWidget #qt_calendar_prevmonth { qproperty-icon:url(:/settings/chevron-left.svg); }
QCalendarWidget #qt_calendar_nextmonth { qproperty-icon:url(:/settings/chevron-right.svg); }
QWidget#macPreviewHost { background:%7; border:1px solid %5; border-radius:12px; }
QWidget#macPickerSidebar { background:%3; border:1px solid %5; border-radius:10px; }
QLabel[secondary=true] { color:%8; }
)")
               .arg(SettingsAppearance::color(this, "accent").name(),
                    SettingsAppearance::color(this, "accentHover").name(),
                    SettingsAppearance::color(this, "input").name(),
                    SettingsAppearance::color(this, "foreground").name(),
                    SettingsAppearance::color(this, "separator").name(),
                    QStringLiteral("rgba(%1,%2,%3,%4)")
                        .arg(SettingsAppearance::color(this, "hover").red())
                        .arg(SettingsAppearance::color(this, "hover").green())
                        .arg(SettingsAppearance::color(this, "hover").blue())
                        .arg(SettingsAppearance::color(this, "hover").alpha()),
                    SettingsAppearance::color(this, "group").name(),
                    SettingsAppearance::color(this, "secondary").name());
    if (m_alert) {
        const bool dark = property("settingsDark").toBool();
        // 43 + two 2px borders gives 47px. Qt discards a radius above half that height.
        css += QStringLiteral(R"(
QScrollArea#macMessageContentScroll, QWidget#macMessageContent, QWidget#macMessageViewport { background:transparent; border:0; }
QDialog#macMessageDialog[macAlert=true] QLabel#macMessageHeading, QDialog#macMessageDialog[macAlert=true] QLabel#macMessageText { color:%9; }
QDialog#macMessageDialog[macAlert=true] QPushButton { min-height:43px; max-height:43px; border:2px solid transparent; border-radius:23px; padding:0 14px; font-size:20px; font-weight:600; background:%1; color:%2; }
QDialog#macMessageDialog[macAlert=true] QPushButton:hover { background:%3; }
QDialog#macMessageDialog[macAlert=true] QPushButton:pressed { background:%4; }
QDialog#macMessageDialog[macAlert=true] QPushButton[primary=true] { background:%5; color:white; border-color:transparent; }
QDialog#macMessageDialog[macAlert=true] QPushButton[primary=true]:hover { background:%6; }
QDialog#macMessageDialog[macAlert=true] QPushButton[primary=true]:pressed { background:%7; }
QDialog#macMessageDialog[macAlert=true] QPushButton[destructive=true][primary=false] { color:%8; }
)")
                   .arg(dark ? "#303030" : "#e0e0e5", dark ? "#dfdfdf" : "#242426",
                        dark ? "#414141" : "#d3d3d9", dark ? "#292929" : "#c7c7cf",
                        SettingsAppearance::color(this, "accent").name(),
                        SettingsAppearance::color(this, "accentHover").name(),
                        SettingsAppearance::color(this, "accent").darker(115).name(),
                        dark ? "#ff6974" : "#bd2434",
                        dark ? "#dddddd" : SettingsAppearance::color(this, "foreground").name());
    }
    setStyleSheet(css);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, SettingsAppearance::color(this, "canvas"));
    palette.setColor(QPalette::Base, SettingsAppearance::color(this, "group"));
    palette.setColor(QPalette::Text, SettingsAppearance::color(this, "foreground"));
    palette.setColor(QPalette::WindowText, SettingsAppearance::color(this, "foreground"));
    palette.setColor(QPalette::ButtonText, SettingsAppearance::color(this, "foreground"));
    palette.setColor(QPalette::Highlight, SettingsAppearance::color(this, "accent"));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    setPalette(palette);
    m_toolbar->setFixedHeight(qMax(46, qRound(fontMetrics().height() * 2.5)));
    if (isVisible())
        prepareControls();
    if (m_alert) {
        if (auto *icon = findChild<QLabel *>("macMessageIcon")) {
            const QString resource =
                icon->property(property("settingsDark").toBool() ? "darkIconResource"
                                                                 : "lightIconResource")
                    .toString();
            if (!resource.isEmpty()) {
                icon->setProperty("iconResource", resource);
                icon->setPixmap(QIcon(resource).pixmap(QSize(101, 101), devicePixelRatioF()));
            }
        }
    }
    if (m_alertSurface)
        m_alertSurface->synchronizeMaterial();
    m_applyingTheme = false;
    update();
}

void MacDialog::prepareControls() {
    for (auto *combo : body()->findChildren<QComboBox *>()) {
        if (combo->property("macChoices").toBool())
            continue;
        combo->setProperty("macChoices", true);
    }
    for (auto *buttons : body()->findChildren<QDialogButtonBox *>()) {
        for (auto *button : buttons->buttons()) {
            auto *push = qobject_cast<QPushButton *>(button);
            if (!push)
                continue;
            const auto role = buttons->buttonRole(push);
            if (!push->property("primary").isValid() &&
                (role == QDialogButtonBox::AcceptRole || role == QDialogButtonBox::YesRole ||
                 role == QDialogButtonBox::ApplyRole))
                push->setProperty("primary", true);
            switch (buttons->standardButton(push)) {
            case QDialogButtonBox::Cancel:
                push->setText(QStringLiteral("取消"));
                break;
            case QDialogButtonBox::Close:
                push->setText(QStringLiteral("关闭"));
                break;
            case QDialogButtonBox::Save:
                push->setText(QStringLiteral("保存"));
                break;
            case QDialogButtonBox::Ok:
                if (push->text().contains(QStringLiteral("OK"), Qt::CaseInsensitive))
                    push->setText(QStringLiteral("好"));
                break;
            default:
                break;
            }
        }
    }
    for (auto *button : body()->findChildren<QPushButton *>()) {
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
    for (auto *date : body()->findChildren<QDateEdit *>())
        date->setProperty("macDatePicker", date->calendarPopup());
    for (auto *area : body()->findChildren<QAbstractScrollArea *>())
        AppText::installViewport(area);
}

bool MacDialog::event(QEvent *event) {
    const bool handled = QDialog::event(event);
    // Creating the first GL child can replace its host's HWND.
    if (event->type() == QEvent::WinIdChange && isVisible() &&
        m_registeredWindow != internalWinId()) {
        NativeWindows::unregisterGlassWindow(m_registeredWindow);
        m_registeredWindow = internalWinId();
        if (m_registeredWindow)
            NativeWindows::registerGlassWindow(m_registeredWindow);
    }
    return handled;
}

void MacDialog::setVisible(bool visible) {
    if (!visible)
        WindowTransitions::prepareHide(this);
    QDialog::setVisible(visible);
}

void MacDialog::showEvent(QShowEvent *event) {
    if (m_alert) {
        setProperty("macKeyboardNavigation", false);
    }
    prepareControls();
    m_minimize->setEnabled(m_resizable && !isModal());
    if (!m_registeredWindow) {
        m_registeredWindow = winId();
        NativeWindows::registerGlassWindow(m_registeredWindow);
    }
    QDialog::showEvent(event);
    if (screen()) {
        const QSize available =
            (screen()->availableGeometry().size() - QSize(24, 24)).expandedTo(QSize(240, 180));
        if (width() > available.width() || height() > available.height()) {
            setMinimumSize(minimumSize().boundedTo(available));
            resize(size().boundedTo(available));
        }
    }
}
void MacDialog::hideEvent(QHideEvent *event) {
    m_dragging = false;
    if (m_registeredWindow) {
        NativeWindows::unregisterGlassWindow(m_registeredWindow);
        m_registeredWindow = 0;
    }
    QDialog::hideEvent(event);
}
void MacDialog::changeEvent(QEvent *event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::FontChange && m_body)
        applyTheme();
    if (event->type() == QEvent::WindowStateChange || event->type() == QEvent::ActivationChange)
        update();
}
void MacDialog::paintEvent(QPaintEvent *) {
    if (m_alert)
        return; // The GL child owns the complete rounded alert surface.
    using namespace SettingsAppearance;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal inset = .5 / devicePixelRatioF();
    const QRectF bounds = QRectF(rect()).adjusted(inset, inset, -inset, -inset);
    const qreal radius = isMaximized() ? 0 : px(this, "windowRadius");
    QPainterPath outline;
    outline.addRoundedRect(bounds, radius, radius);
    p.setClipPath(outline);
    p.fillRect(rect(), color(this, "canvas"));
    QLinearGradient toolbar(0, 0, 0, m_toolbar->height());
    toolbar.setColorAt(0, color(this, "toolbarTop"));
    toolbar.setColorAt(1, color(this, "toolbarBottom"));
    p.fillRect(QRect(0, 0, width(), m_toolbar->height() + 1), toolbar);
    p.setPen(color(this, "separator"));
    p.drawLine(1, m_toolbar->height(), width() - 2, m_toolbar->height());
    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color(this, "rim"), 1 / devicePixelRatioF()));
    p.drawPath(outline);
}

void MacComboBox::showPopup() {
    MacUi::showChoices(this, window());
    QComboBox::hidePopup();
}

void MacUi::showChoices(QComboBox *combo, QWidget *host) {
    if (combo->isEditable() || !combo->isEnabled() || combo->count() == 0)
        return;
    QPointer<QComboBox> safe = combo;
    QPointer<LiquidGlassMenu> menu = LiquidGlassMenu::reusable(
        host ? host->window() : combo->window(), QStringLiteral("choices"));
    if (!menu)
        return;
    menu->setFont(combo->font());
    menu->setHostWidget(combo);
    QAction* current = nullptr;
    for (int i = 0; i < combo->count(); ++i) {
        const QPersistentModelIndex item(combo->model()->index(i, combo->modelColumn(), combo->rootModelIndex()));
        auto *action = menu->addAction(combo->itemIcon(i), combo->itemText(i));
        action->setCheckable(true);
        action->setChecked(i == combo->currentIndex());
        action->setEnabled(item.flags().testFlag(Qt::ItemIsEnabled));
        if (i == combo->currentIndex() && action->isEnabled())
            current = action;
        QObject::connect(action, &QAction::triggered, combo, [safe, item] {
            // A screen change can rebuild the selector while its menu is open.
            if (!safe || item.model() != safe->model() || !item.flags().testFlag(Qt::ItemIsEnabled))
                return;
            const int i = item.row();
            safe->setCurrentIndex(i);
            if (!safe)
                return;
            emit safe->activated(i);
            if (safe)
                emit safe->textActivated(safe->currentText());
        });
    }
    menu->popupForControl(QRect(combo->mapToGlobal(QPoint()), combo->size()));
    if (menu && current)
        menu->setActiveAction(current);
}
bool MacDialog::eventFilter(QObject *object, QEvent *event) {
    if (object != m_toolbar)
        return QDialog::eventFilter(object, event);
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton && !isMaximized()) {
            m_dragOffset = mouse->globalPosition().toPoint() - frameGeometry().topLeft();
            if (windowHandle() && windowHandle()->startSystemMove())
                return true;
            m_dragging = true;
            m_toolbar->grabMouse();
            return true;
        }
    } else if (event->type() == QEvent::MouseMove && m_dragging) {
        move(static_cast<QMouseEvent *>(event)->globalPosition().toPoint() - m_dragOffset);
        return true;
    } else if (event->type() == QEvent::MouseButtonRelease ||
               event->type() == QEvent::UngrabMouse) {
        m_dragging = false;
        if (QWidget::mouseGrabber() == m_toolbar)
            m_toolbar->releaseMouse();
    } else if (event->type() == QEvent::MouseButtonDblClick &&
               static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        m_dragging = false;
        if (QWidget::mouseGrabber() == m_toolbar)
            m_toolbar->releaseMouse();
        MacUi::applyTitleDoubleClick(this, m_minimize->isEnabled(), m_resizable);
        return true;
    }
    return QDialog::eventFilter(object, event);
}
bool MacDialog::nativeEvent(const QByteArray &type, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    const auto *native = static_cast<MSG *>(message);
    if (m_resizable && !isMaximized() && native->message == WM_NCHITTEST) {
        RECT bounds{};
        GetWindowRect(native->hwnd, &bounds);
        const int x = short(LOWORD(native->lParam)), y = short(HIWORD(native->lParam));
        const int edge = qMax(4, qRound(5 * devicePixelRatioF()));
        const bool left = x < bounds.left + edge, right = x >= bounds.right - edge;
        const bool top = y < bounds.top + edge, bottom = y >= bounds.bottom - edge;
        const int hit = top      ? (left    ? HTTOPLEFT
                                    : right ? HTTOPRIGHT
                                            : HTTOP)
                        : bottom ? (left    ? HTBOTTOMLEFT
                                    : right ? HTBOTTOMRIGHT
                                            : HTBOTTOM)
                        : left   ? HTLEFT
                        : right  ? HTRIGHT
                                 : HTCLIENT;
        if (hit != HTCLIENT) {
            *result = hit;
            return true;
        }
    }
#endif
    return QDialog::nativeEvent(type, message, result);
}

MacMessageDialog::MacMessageDialog(QWidget *parent, const QString &title, const QString &message,
                                   const QString &action, bool destructive, const QString &discard,
                                   Symbol symbol, Buttons buttons)
    : MacDialog(parent, Qt::Dialog, Presentation::Alert) {
    setObjectName(QStringLiteral("macMessageDialog"));
    setWindowTitle(title);
    setAccessibleName(title);
    setWindowModality(parent ? Qt::WindowModal : Qt::ApplicationModal);
    auto *layout = new QVBoxLayout(body());
    layout->setContentsMargins(24, 29, 24, 24);
    layout->setSpacing(0);
    // The actions stay outside the scrollable content on compact displays.
    // With short messages the transparent viewport has the reference's exact spacing.
    this->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    m_scroll = new AlertScrollArea(body());
    m_scroll->setObjectName(QStringLiteral("macMessageContentScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setMinimumSize(0, 0);
    m_scroll->viewport()->setObjectName(QStringLiteral("macMessageViewport"));
    m_scroll->viewport()->setAutoFillBackground(false);
    m_content = new QWidget;
    m_content->setObjectName(QStringLiteral("macMessageContent"));
    m_content->setAutoFillBackground(false);
    m_content->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);
    contentLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_scroll->setWidget(m_content);
    layout->addWidget(m_scroll, 1);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this,
            [this](int, int maximum) {
                m_scroll->setFocusPolicy(maximum > 0 ? Qt::StrongFocus : Qt::NoFocus);
            });
    auto *icon = new AppText::Label(m_content);
    icon->setObjectName(QStringLiteral("macMessageIcon"));
    const QString resource = symbol == Symbol::Trash ? QStringLiteral(":/desktop/trash-full.png")
                                                     : QStringLiteral(":/desktop/application.png");
    const QString darkResource =
        symbol == Symbol::Trash ? QStringLiteral(":/desktop/trash-full-dark.png") : resource;
    icon->setProperty("lightIconResource", resource);
    icon->setProperty("darkIconResource", darkResource);
    const QString activeResource = property("settingsDark").toBool() ? darkResource : resource;
    icon->setProperty("iconResource", activeResource);
    icon->setPixmap(QIcon(activeResource).pixmap(QSize(101, 101), devicePixelRatioF()));
    icon->setFixedHeight(105);
    icon->setAlignment(Qt::AlignCenter);
    contentLayout->addWidget(icon);
    contentLayout->addSpacing(25);
    auto *heading = new AlertLabel(title, m_content);
    heading->setObjectName(QStringLiteral("macMessageHeading"));
    heading->setTextFormat(Qt::PlainText);
    heading->setProperty("heading", true);
    heading->setAlignment(Qt::AlignCenter);
    heading->setWordWrap(true);
    QFont textFont = font();
    textFont.setPixelSize(20);
    QFont headingFont = textFont;
    headingFont.setWeight(QFont::Bold);
    // Reference tracking adds 0.31 physical pixels per glyph at DPR 1.25.
    headingFont.setLetterSpacing(QFont::AbsoluteSpacing, .25);
    heading->setFont(headingFont);
    heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    contentLayout->addWidget(heading);
    if (!message.isEmpty()) {
        contentLayout->addSpacing(14);
        auto *description = new AlertLabel(message, m_content);
        description->setObjectName(QStringLiteral("macMessageText"));
        description->setTextFormat(Qt::PlainText);
        description->setAlignment(Qt::AlignCenter);
        description->setWordWrap(true);
        QFont descriptionFont = textFont;
        descriptionFont.setWeight(QFont::DemiBold);
        description->setFont(descriptionFont);
        description->setTextInteractionFlags(Qt::TextSelectableByMouse);
        description->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        contentLayout->addWidget(description);
    }
    contentLayout->addSpacing(23);
    auto *row = new QBoxLayout(QBoxLayout::LeftToRight);
    m_actions = row;
    row->setObjectName(QStringLiteral("macMessageActions"));
    row->setSpacing(12);
    QPushButton *cancel = nullptr;
    if (buttons == Buttons::Confirm) {
        cancel = new AlertButton(QStringLiteral("取消"), body());
        cancel->setObjectName(QStringLiteral("macMessageCancel"));
        cancel->setAutoDefault(false);
        cancel->setDefault(true);
        cancel->setMinimumHeight(47);
        cancel->setCursor(Qt::PointingHandCursor);
        row->addWidget(cancel, 1);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    }
    if (!discard.isEmpty()) {
        auto *button = new AlertButton(discard, body());
        button->setObjectName(QStringLiteral("macMessageDiscard"));
        button->setProperty("destructive", true);
        button->setProperty("primary", false);
        button->setAutoDefault(false);
        button->setMinimumHeight(47);
        button->setCursor(Qt::PointingHandCursor);
        row->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [this] { done(Discard); });
    }
    m_action = new AlertButton(action, body());
    m_action->setObjectName(QStringLiteral("macMessageAccept"));
    m_action->setProperty("primary", true);
    m_action->setProperty("destructive", destructive);
    m_action->setAutoDefault(!cancel);
    m_action->setDefault(!cancel);
    m_action->setMinimumHeight(47);
    m_action->setCursor(Qt::PointingHandCursor);
    row->addWidget(m_action, 1);
    connect(m_action, &QPushButton::clicked, this, &QDialog::accept);
    layout->addLayout(row);
    m_preferredWidth = discard.isEmpty() ? 416 : 560;
    m_ready = true;
    fitToScreen();
    (cancel ? cancel : m_action)->setFocus();
}

void MacMessageDialog::reflowContent(int contentWidth) {
    int actionWidth = qMax(0, m_actions->count() - 1) * m_actions->spacing();
    for (int i = 0; i < m_actions->count(); ++i)
        actionWidth += m_actions->itemAt(i)->minimumSize().width();
    m_actions->setDirection(actionWidth > contentWidth ? QBoxLayout::TopToBottom
                                                       : QBoxLayout::LeftToRight);
    // Commit the new action row before measuring the remaining viewport.
    body()->layout()->activate();
    // QScrollArea otherwise uses the label's unconstrained preferred width, which
    // can hide long paths horizontally when the horizontal bar is disabled.
    m_content->setMinimumWidth(0);
    const int viewportWidth = qMax(1, m_scroll->viewport()->width());
    const int contentHeight = qMax(0, m_content->layout()->totalHeightForWidth(viewportWidth));
    m_content->setMinimumHeight(contentHeight);
    // QScrollArea can retain its previous larger widget size after a font/style
    // update reduces the measured minimum. Commit the new wrap geometry now.
    m_content->resize(viewportWidth, qMax(m_scroll->viewport()->height(), contentHeight));
    m_content->layout()->activate();
    // Qt normally commits scrollbar visibility on a queued rangeChanged callback.
    // Resolve this local layout before the first alert frame, without pumping events.
    QEvent scrollLayout(QEvent::LayoutRequest);
    QApplication::sendEvent(m_scroll, &scrollLayout);
    m_content->layout()->activate();
}

void MacMessageDialog::fitToScreen() {
    if (!m_ready || m_fitting)
        return;
    m_fitting = true;
    ensurePolished();
    QScreen *target = screen();
    if (!isVisible() && parentWidget())
        target = parentWidget()->screen();
    const QSize available =
        target ? (target->availableGeometry().size() - QSize(24, 24)) : QSize(1024, 720);
    const QSize limit = available.boundedTo(maximumSize());
    const int targetWidth = qMax(1, qMin(m_preferredWidth, limit.width()));
    const QMargins margins = body()->layout()->contentsMargins();
    const int contentWidth = qMax(1, targetWidth - margins.left() - margins.right());
    reflowContent(contentWidth);
    const int contentHeight = qMax(0, m_content->layout()->totalHeightForWidth(contentWidth));
    const int desiredHeight =
        contentHeight + m_actions->minimumSize().height() + margins.top() + margins.bottom();
    resize(targetWidth, qMax(1, qMin(desiredHeight, limit.height())));
    layout()->activate();
    body()->layout()->activate();
    reflowContent(contentWidth);
    m_fitting = false;
}

bool MacMessageDialog::event(QEvent *event) {
    const bool handled = MacDialog::event(event);
    if (m_ready && (event->type() == QEvent::ScreenChangeInternal ||
                    event->type() == QEvent::DevicePixelRatioChange)) {
        fitToScreen();
        if (auto *icon = findChild<QLabel *>("macMessageIcon"))
            icon->setPixmap(QIcon(icon->property("iconResource").toString())
                                .pixmap(QSize(101, 101), devicePixelRatioF()));
    }
    return handled;
}

void MacMessageDialog::showEvent(QShowEvent *event) {
    MacDialog::showEvent(event);
    fitToScreen();
}

void MacMessageDialog::resizeEvent(QResizeEvent *event) {
    MacDialog::resizeEvent(event);
    if (m_ready) {
        body()->layout()->activate();
        const QMargins margins = body()->layout()->contentsMargins();
        reflowContent(qMax(1, body()->width() - margins.left() - margins.right()));
    }
}

void MacMessageDialog::changeEvent(QEvent *event) {
    MacDialog::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        fitToScreen();
}

bool MacMessageDialog::confirm(QWidget *parent, const QString &title, const QString &message,
                               const QString &action, bool destructive, Symbol symbol) {
    MacMessageDialog dialog(parent, title, message, action, destructive, {}, symbol);
    return dialog.exec() == QDialog::Accepted;
}

namespace {
class MacTransientStyle final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::MouseButtonPress) {
            if (auto *control = qobject_cast<QWidget *>(object);
                control && control->window()->objectName() == "macMessageDialog") {
                const bool keyboard = event->type() == QEvent::KeyPress &&
                    (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Tab ||
                     static_cast<QKeyEvent *>(event)->key() == Qt::Key_Backtab);
                if ((keyboard || event->type() == QEvent::MouseButtonPress) &&
                    control->window()->property("macKeyboardNavigation").toBool() != keyboard) {
                    control->window()->setProperty("macKeyboardNavigation", keyboard);
                    if (auto *focused = control->window()->focusWidget())
                        focused->update();
                }
            }
        }
        if (auto *date = qobject_cast<QDateEdit *>(object);
            date && date->property("macDatePicker").toBool() && date->isEnabled() &&
            !date->isReadOnly()) {
            bool open = event->type() == QEvent::MouseButtonPress &&
                        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton &&
                        static_cast<QMouseEvent *>(event)->position().x() >= date->width() - 26;
            if (event->type() == QEvent::KeyPress) {
                auto *key = static_cast<QKeyEvent *>(event);
                open = key->key() == Qt::Key_F4 ||
                       (key->key() == Qt::Key_Down && key->modifiers().testFlag(Qt::AltModifier));
            }
            if (open) {
                MacDatePicker::open(date, date->window());
                return true;
            }
        }
        if (auto *combo = qobject_cast<QComboBox *>(object);
            combo && combo->property("macChoices").toBool() && !combo->isEditable() &&
            combo->isEnabled()) {
            bool open = event->type() == QEvent::MouseButtonPress &&
                        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton;
            if (event->type() == QEvent::KeyPress) {
                auto *key = static_cast<QKeyEvent *>(event);
                open = key->key() == Qt::Key_Space || key->key() == Qt::Key_F4 ||
                       ((key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) &&
                        key->modifiers().testFlag(Qt::AltModifier));
            }
            if (open) {
                combo->setFocus();
                MacUi::showChoices(combo, combo->window());
                return true;
            }
        }
        if (event->type() != QEvent::Show)
            return false;
        auto *widget = qobject_cast<QWidget *>(object);
        if (!widget || widget->windowType() != Qt::ToolTip)
            return false;
        const bool dark = AppSettings().value("appearance/darkMode", false).toBool();
        widget->setStyleSheet(QStringLiteral("QToolTip {background:%1;color:%2;border:1px solid %3;"
                                             "border-radius:8px;padding:7px 10px;font-size:12px;}")
                                  .arg(dark ? "#303033" : "#f5f5f7", dark ? "#ededf0" : "#252527",
                                       dark ? "#626267" : "#c7c7cd"));
        return false;
    }
};
} // namespace
void MacUi::install() {
    if (!qApp || qApp->property("macUiInstalled").toBool())
        return;
    qApp->setProperty("macUiInstalled", true);
    qApp->installEventFilter(new MacTransientStyle(qApp));
}
