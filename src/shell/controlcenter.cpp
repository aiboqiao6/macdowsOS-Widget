#include "controlcenter.h"
#include <QTextLayout>
#include "menubarwindow.h"
#include "shellmotion.h"
#include "media/systemmediasession.h"
#include "shellpreferences.h"
#include "systemcontrols.h"
#include "ui/liquidglassmenu.h"
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QUrl>
#include <QtMath>
#include <QWheelEvent>
#include <array>
namespace {
// The detail pages share a logical canvas that scales to the available work area.
constexpr qreal canvasWidth = 360;
constexpr qreal detailInset = 12;
constexpr qreal detailTop = 40;
constexpr qreal fullDetailHeight = 610;
constexpr qreal detailRadius = 24;
constexpr int gridColumns = 4;

constexpr auto controlSliderCompact = "controlSliderCompact";

class ControlCenterSliderStyle final : public QProxyStyle {
  public:
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex *option,
                         SubControl part, const QWidget *widget) const override {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (control != CC_Slider || !slider || !widget)
            return QProxyStyle::subControlRect(control, option, part, widget);

        const QRect rect = slider->rect;
        const bool compact = widget->property(controlSliderCompact).toBool();
        if (part == SC_SliderGroove) {
            const int height = compact ? 4 : 6;
            return {rect.x(), rect.y() + (rect.height() - height) / 2, rect.width(), height};
        }
        if (part == SC_SliderHandle) {
            // This geometry supplies the virtual handle length even though we paint no handle.
            const int length = qMin(compact ? 18 : 20, rect.width());
            const int offset = sliderPositionFromValue(slider->minimum, slider->maximum,
                                                       slider->sliderPosition, rect.width() - length,
                                                       slider->upsideDown);
            return {rect.x() + offset, rect.y(), length, rect.height()};
        }
        return QProxyStyle::subControlRect(control, option, part, widget);
    }

    void drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                            QPainter *painter, const QWidget *widget) const override {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (control != CC_Slider || !slider || !widget) {
            QProxyStyle::drawComplexControl(control, option, painter, widget);
            return;
        }

        const QRectF track = subControlRect(control, option, SC_SliderGroove, widget);
        const qreal radius = track.height() / 2;
        const int range = qMax(1, slider->maximum - slider->minimum);
        const qreal fraction = qreal(slider->sliderPosition - slider->minimum) / range;
        const int handleLength = subControlRect(control, option, SC_SliderHandle, widget).width();
        // DesignLibrary tapers the effective handle length over the first and last 2% of travel.
        constexpr qreal endZone = .02;
        const qreal effectiveLength = handleLength * qMin(1., qMin(fraction, 1. - fraction) / endZone);
        QRectF filled = track;
        filled.setWidth(effectiveLength / 2 + fraction * (track.width() - effectiveLength));
        if (slider->upsideDown)
            filled.moveRight(track.right());

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(195, 222, 233, 50));
        painter->drawRoundedRect(track, radius, radius);
        painter->setBrush(QColor(238, 250, 255));
        const qreal fillRadius = qMin(radius, filled.width() / 2);
        painter->drawRoundedRect(filled, fillRadius, fillRadius);
        painter->restore();

        if (slider->state & State_HasFocus) {
            QStyleOptionFocusRect focus;
            focus.initFrom(widget);
            focus.rect = subElementRect(SE_SliderFocusRect, slider, widget);
            drawPrimitive(PE_FrameFocusRect, &focus, painter, widget);
        }
    }
};

class ControlCenterSlider final : public QSlider {
  public:
    explicit ControlCenterSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent) {}

  protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || event->buttons() != Qt::LeftButton ||
            minimum() == maximum()) {
            event->ignore();
            return;
        }
        setSliderDown(true);
        moveToPointer(event->position().x());
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (!isSliderDown()) {
            event->ignore();
            return;
        }
        moveToPointer(event->position().x());
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || !isSliderDown()) {
            event->ignore();
            return;
        }
        if (isEnabled())
            moveToPointer(event->position().x());
        setSliderDown(false);
        event->accept();
    }

    bool event(QEvent *event) override {
        if (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse ||
            (event->type() == QEvent::EnabledChange && !isEnabled()))
            setSliderDown(false);
        return QSlider::event(event);
    }

  private:
    void moveToPointer(qreal x) {
        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect track = style()->subControlRect(QStyle::CC_Slider, &option,
                                                   QStyle::SC_SliderGroove, this);
        const int handleLength = style()->subControlRect(QStyle::CC_Slider, &option,
                                                        QStyle::SC_SliderHandle, this).width();
        const int travel = track.width() - handleLength;
        if (travel <= 0)
            return;
        const qreal fraction = qBound(0., (x - track.left() - handleLength / 2.) / travel, 1.);
        const qreal progress = option.upsideDown ? 1. - fraction : fraction;
        setSliderPosition(minimum() + qRound(progress * (maximum() - minimum())));
    }
};

void setControlSliderAppearance(QSlider *slider, bool compact) {
    if (slider->property(controlSliderCompact) == compact)
        return;
    slider->setProperty(controlSliderCompact, compact);
    slider->update();
}

constexpr int radioListTop = 110;
constexpr qreal radioErrorWidth = 295;
constexpr int radioErrorTextSize = 12;
constexpr int radioErrorGap = 9;

QString radioDetailError(const SystemControlSnapshot &state, bool wifi) {
    if (!wifi)
        return state.bluetoothError;
    if (state.wifiConnected && !state.networkError.isEmpty())
        return state.wifiName.isEmpty()
            ? QStringLiteral("Wi-Fi 已连接。") + state.networkError
            : QStringLiteral("已连接到 %1。").arg(state.wifiName) + state.networkError;
    return state.networkError;
}

int radioErrorHeight(const QFont &widgetFont, const QString &message) {
    if (message.isEmpty())
        return 0;
    QFont font = widgetFont;
    font.setPixelSize(radioErrorTextSize);
    const QRect bounds = QFontMetrics(font).boundingRect(
        QRect(0, 0, qRound(radioErrorWidth), 0), Qt::TextWordWrap, message);
    return bounds.height();
}

QString titleFor(const QString &id) {
    return QHash<QString, QString>{
        {"wifi", "Wi-Fi"},      {"bluetooth", "蓝牙"},   {"media", "播放中"},
        {"nearby", "附近共享"}, {"focus", "专注模式"},   {"mirror", "屏幕镜像"},
        {"keyboard", "键盘"},   {"voice", "语音备忘录"}, {"sound", "声音"},
        {"display", "显示器"},  {"battery", "电池"},     {"dark", "深色模式"},
        {"edit", "编辑控制"},   {"airplay", "无线投放"}, {"music", "音乐"},
        {"screenshot", "截屏"}, {"stage", "台前调度"}, {"energyMode", "能耗模式"}}
        .value(id, id);
}
QStringList defaultControls() {
    return {"wifi",  "media", "bluetooth",  "nearby",   "focus", "airplay",
            "music", "dark",  "screenshot", "keyboard", "stage", "mirror",
            "voice", "sound", "display",    "battery", "energyMode"};
}
QStringList controlOrder() {
    const QStringList defaults = defaultControls();
    QStringList order = ShellPreferences::instance()->value("shell/controls/order").toStringList();
    order.removeDuplicates();
    order.removeIf([&defaults](const QString &control) { return !defaults.contains(control); });
    for (const auto &id : defaults)
        if (!order.contains(id))
            order.append(id);
    return order;
}
struct EditorMetrics {
    qreal inset, gap, rowHeight, headerHeight, footerHeight, suggestionHeight, buttonWidth, buttonHeight;
    int titleSize, rowTextSize;
    explicit EditorMetrics(const QFont &base) {
        inset = ShellAppearance::number("control.editorPadding");
        gap = ShellAppearance::number("control.editorRowGap");
        titleSize = qRound(ShellAppearance::number("control.editorTitleSize"));
        rowTextSize = qRound(ShellAppearance::number("control.editorTextSize"));
        QFont rowFont(base);
        rowFont.setPixelSize(rowTextSize);
        const QFontMetricsF rows(rowFont);
        QFont titleFont(base);
        titleFont.setPixelSize(titleSize);
        titleFont.setWeight(QFont::DemiBold);
        headerHeight = QFontMetricsF(titleFont).height() + gap;
        rowHeight = rows.height() + 2 * gap;
        suggestionHeight = ShellPreferences::instance()->value("shell/controls/suggestions", true).toBool()
            ? rowHeight + gap : 0;
        QFont buttonFont(base);
        buttonFont.setPixelSize(13); // ShellSurface::button label font.
        buttonFont.setWeight(QFont::DemiBold);
        const QFontMetricsF buttons(buttonFont);
        buttonWidth = buttons.horizontalAdvance(QStringLiteral("恢复默认控制")) + 2 * inset;
        buttonHeight = buttons.height() + 2 * gap;
        footerHeight = buttonHeight + gap;
    }
    qreal height(qsizetype rows) const {
        return 2 * inset + headerHeight + gap + suggestionHeight + rows * rowHeight + footerHeight;
    }
};

QStringList hiddenControls() {
    const auto *prefs = ShellPreferences::instance();
    const auto saved = prefs->value("shell/controls/hidden");
    auto hidden = saved.isValid() ? saved.toStringList() : QStringList{"battery"};
    if (!prefs->value("shell/controls/energyModeVisible", false).toBool())
        hidden.append("energyMode");
    return hidden;
}

void setControlVisible(const QString &id, bool visible) {
    auto *prefs = ShellPreferences::instance();
    if (id == "energyMode") {
        prefs->setValue("shell/controls/energyModeVisible", visible);
        return;
    }
    auto hidden = hiddenControls();
    hidden.removeAll("energyMode");
    hidden.removeAll(id);
    if (!visible)
        hidden.append(id);
    prefs->setValue("shell/controls/hidden", hidden);
}

bool showEnergyModeInBatteryDetail(const SystemControlSnapshot &state) {
    return state.energySaverActive
        || ShellPreferences::instance()->value("shell/battery/showEnergyMode").toInt() == 1;
}

QString energyModeStatus(const SystemControlSnapshot &state) {
    if (!state.energySaverKnown)
        return QStringLiteral("状态不可用");
    return state.energySaverActive ? QStringLiteral("低电量") : QStringLiteral("关闭");
}

} // namespace
ControlCenter::ControlCenter(SystemControls *system, std::function<void(const QString &)> action,
                             MenuBarWindow *bar)
    : ShellSurface("desktopControlCenter", true), m_system(system), m_bar(bar),
      m_action(std::move(action)) {
    setAccessibleName(QStringLiteral("控制中心"));
    setProperty("windowTransitionsExcluded", true);
    setDismissOnOutside(true);
    if (m_bar)
        connect(m_bar, &MenuBarWindow::controlAnchorChanged, this, &ControlCenter::updateAnchorFromBar);
    m_volume = new ControlCenterSlider(this);
    m_brightness = new ControlCenterSlider(this);
    m_volume->setObjectName("controlCenterVolume");
    m_brightness->setObjectName("controlCenterBrightness");
    for (auto *slider : {m_volume, m_brightness}) {
        slider->setRange(0, 100);
        auto *style = new ControlCenterSliderStyle;
        style->setParent(slider);
        setControlSliderAppearance(slider, true);
        slider->setStyle(style);
    }
    m_volume->setAccessibleName(QStringLiteral("声音音量"));
    m_brightness->setAccessibleName(QStringLiteral("显示器亮度"));
    connect(m_volume, &QSlider::valueChanged, this,
            [this](int value) { m_system->request(SystemControls::Command::Volume, value); });
    connect(m_brightness, &QSlider::sliderPressed, this, [this] {
        m_brightnessDragTarget = m_system->snapshot().brightnessId;
    });
    connect(m_brightness, &QSlider::valueChanged, this, [this](int value) {
        const auto &target = m_brightness->isSliderDown()
            ? m_brightnessDragTarget : m_system->snapshot().brightnessId;
        m_system->requestBrightness(value, target);
    });
    connect(m_system, &SystemControls::changed, this, [this] {
        synchronizeDetailHeight();
        updateSliders();
        update();
    });
    connect(SystemMediaSession::instance(), &SystemMediaSession::changed, this,
            qOverload<>(&QWidget::update));
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key == "shell/motion" && !ShellPreferences::instance()->motion()) {
                    if (m_animation.state() != QAbstractAnimation::Stopped)
                        m_animation.setCurrentTime(m_animation.duration());
                    if (m_heightAnimation.state() != QAbstractAnimation::Stopped)
                        m_heightAnimation.setCurrentTime(m_heightAnimation.duration());
                    if (m_dismissing || m_visibilityAnimation.state() != QAbstractAnimation::Stopped)
                        animateVisibility(!m_dismissing);
                }
                if (key == "shell/controls/order" || key == "shell/controls/hidden"
                    || key == "shell/controls/energyModeVisible") {
                    buildTiles();
                    updateShapes();
                }
                if (key.startsWith("shell/controls/") || key == "shell/battery/showEnergyMode")
                    synchronizeDetailHeight();
                update();
            });
    m_heightAnimation.setEasingCurve(ShellMotion::curve("out"));
    connect(&m_heightAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& height) {
        m_destination.setHeight(height.toReal());
        updateShapes();
        update();
    });
    m_animation.setEasingCurve(ShellMotion::curve("standard"));
    connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_progress = value.toReal();
        updateShapes();
        update();
        setProperty("sharedElementProgress", m_progress);
        setProperty("sharedElementFrames", property("sharedElementFrames").toULongLong() + 1);
    });
    connect(&m_animation, &QVariantAnimation::finished, this, &ControlCenter::finishSharedTransition);
    m_visibilityAnimation.setEasingCurve(ShellMotion::curve("standard"));
    connect(&m_visibilityAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &opacity) { setWindowOpacity(opacity.toReal()); });
    connect(&m_visibilityAnimation, &QVariantAnimation::finished, this, [this] {
        if (m_dismissing)
            hide();
        else
            setWindowOpacity(1);
    });
    buildTiles();
    updateShapes();
}
void ControlCenter::buildTiles() {
    if (m_building)
        return;
    m_building = true;
    const QStringList order = controlOrder();
    const QStringList hidden = hiddenControls();
    const auto objects = m_tileObjects;
    for (const auto &t : m_tiles) {
        setGlassObjectVisible(t.object, false);
    }
    m_tiles.clear();
    const qreal gap = ShellAppearance::number("control.tileGap");
    const qreal top = ShellAppearance::number("control.gridTop");
    const qreal tileHeight = ShellAppearance::number("control.tileHeight");
    const qreal columnWidth = (canvasWidth - 2 * detailInset + gap) / gridColumns - gap;
    const qreal roundSize = qMin(columnWidth, tileHeight);
    QVector<std::array<bool, gridColumns>> used(defaultControls().size() * 2, std::array<bool, gridColumns>{});
    qreal bottom = top;
    for (const QString &id : order) {
        if (hidden.contains(id) || !defaultControls().contains(id))
            continue;
        const bool round =
            QStringList{"airplay", "music", "dark", "screenshot", "stage", "mirror"}.contains(id);
        const int columns = id == "display" ? gridColumns : round ? 1 : 2;
        const int rows = id == "media" ? 2 : 1;
        int x = 0, y = 0;
        bool found = false;
        for (y = 0; y + rows <= used.size() && !found; ++y)
            for (x = 0; x < gridColumns && !found; ++x) {
                if (x + columns > gridColumns)
                    continue;
                bool free = true;
                for (int j = 0; j < rows; ++j)
                    for (int k = 0; k < columns; ++k)
                        if (used[y + j][x + k])
                            free = false;
                if (free) {
                    for (int j = 0; j < rows; ++j)
                        for (int k = 0; k < columns; ++k)
                            used[y + j][x + k] = true;
                    found = true;
                    break;
                }
            }
        if (!found)
            continue;
        --y;
        const qreal offsetX = round ? (columnWidth - roundSize) / 2 : 0;
        const qreal offsetY = round ? (tileHeight - roundSize) / 2 : 0;
        const QRectF rect(detailInset + x * (columnWidth + gap) + offsetX,
                          top + y * (tileHeight + gap) + offsetY,
                          round ? roundSize : columns * (columnWidth + gap) - gap,
                          round ? roundSize : rows * (tileHeight + gap) - gap);
        bottom = qMax(bottom, rect.bottom());
        int object = objects.value(id, -1);
        if (object < 0)
            object = addGlassObject({}, {});
        m_tileObjects.insert(id, object);
        m_tiles.append({id, titleFor(id), rect, object});
    }
    QFont editorFont = font();
    editorFont.setPixelSize(qRound(ShellAppearance::number("control.editorTextSize")));
    editorFont.setWeight(QFont::DemiBold);
    const QFontMetricsF metrics(editorFont);
    const qreal padding = ShellAppearance::number("control.editorPadding");
    const qreal editorWidth = metrics.horizontalAdvance(QStringLiteral("编辑控制")) + 2 * padding;
    const qreal editorHeight = metrics.height() + padding;
    const qreal editorGap = m_tiles.isEmpty() ? 0 : ShellAppearance::number("control.editorGap");
    m_editorRect = QRectF((canvasWidth - editorWidth) / 2, bottom + editorGap,
                          editorWidth, editorHeight);
    m_rootHeight = m_editorRect.bottom() + padding;
    if (!m_detail.isEmpty()) {
        updateDetailSource();
        m_rootFrame = {};
    }
    if (isVisible()) {
        const QRect geometry = anchoredGeometry();
        setFixedSize(geometry.size());
        move(geometry.topLeft());
    }
    m_building = false;
    setProperty("controlTileCount", m_tiles.size());
}
QRect ControlCenter::anchoredGeometry() {
    auto *target = m_targetScreen ? m_targetScreen.data() : QGuiApplication::primaryScreen();
    if (!target)
        return geometry();

    const int gap = qRound(ShellAppearance::number("control.anchorGap"));
    const int margin = qRound(ShellAppearance::number("control.screenMargin"));
    const QRect area = target->availableGeometry();
    const int idealTop = m_anchor.isEmpty() ? target->geometry().top() + qRound(ShellAppearance::number("bar.height")) + gap
                                           : m_anchor.bottom() + 1 + gap;
    const int top = qBound(area.top(), idealTop, area.bottom());
    const int availableHeight = qMax(1, area.bottom() + 1 - top - margin);
    const int availableWidth = qMax(1, area.width() - 2 * margin);
    const qreal canvasHeight = qMax(m_rootHeight, detailTop + fullDetailHeight + detailInset);
    const qreal preferredScale = ShellAppearance::number("control.preferredWidth") / canvasWidth;
    m_scale = qMin(preferredScale, qMin(availableHeight / canvasHeight, availableWidth / canvasWidth));
    const QSize size(qMax(1, qRound(canvasWidth * m_scale)),
                     qMax(1, qRound(canvasHeight * m_scale)));
    const int x = qMax(area.left(), area.right() + 1 - margin - size.width());
    return QRect(QPoint(x, top), size);
}
void ControlCenter::updateAnchorFromBar() {
    m_anchor = m_bar->anchorFor("control");
    const auto previousScreen = m_targetScreen;
    m_targetScreen = m_bar->targetScreen();
    if (!isVisible())
        return;
    if (previousScreen != m_targetScreen)
        m_system->setDetailsVisible(true, m_detail,
            m_targetScreen ? m_targetScreen->name() : QStringLiteral(""));
    const QRect geometry = anchoredGeometry();
    setFixedSize(geometry.size());
    move(geometry.topLeft());
    updateShapes();
}
bool ControlCenter::isOutsidePressExempt(const QPoint &point) const {
    return m_bar && m_bar->opensControlAt(point);
}
void ControlCenter::open(const QString &control, const QRect &anchor, QScreen *target) {
    const bool opening = !isVisible();
    const bool switchingDetail = !opening && !m_dismissing && control != "control";
    m_dismissing = false;
    if (m_bar) {
        m_bar->setControlPanelOpen(true, control);
        m_anchor = m_bar->anchorFor("control");
        m_targetScreen = m_bar->targetScreen();
    } else {
        m_anchor = anchor;
        m_targetScreen = target;
    }
    if (switchingDetail) {
        const QRect geometry = anchoredGeometry();
        setFixedSize(geometry.size());
        move(geometry.topLeft());
        openDetail(control);
        return;
    }
    m_heightAnimation.stop();
    m_animation.stop();
    m_detail = control == "control" ? QString() : control;
    m_progress = m_detail.isEmpty() ? 0 : 1;
    m_detailScroll = 0;
    m_rootFrame = {};
    m_hits.clear();
    m_hover = m_keyboard = -1;
    if (!m_detail.isEmpty())
        m_destination = QRectF(detailInset, detailTop, canvasWidth - 2 * detailInset, detailHeight(m_detail));
    buildTiles();
    const QRect geometry = anchoredGeometry();
    if (opening)
        setWindowOpacity(ShellMotion::enabled() ? 0 : 1);
    present(geometry, opening);
    m_system->setDetailsVisible(true, m_detail,
        m_targetScreen ? m_targetScreen->name() : QStringLiteral(""));
    finishSharedTransition();
    animateVisibility(true);
}
void ControlCenter::dismiss() {
    if (!isVisible() || m_dismissing)
        return;
    m_dismissing = true;
    m_animation.stop();
    m_heightAnimation.stop();
    m_hits.clear();
    m_volume->hide();
    m_brightness->hide();
    animateVisibility(false);
}
void ControlCenter::animateVisibility(bool show) {
    const qreal start = windowOpacity();
    const qreal end = show ? 1. : 0.;
    const int duration = ShellMotion::duration(show ? "motion.controlShowMs" : "motion.controlHideMs",
                                               qAbs(end - start));
    m_visibilityAnimation.stop();
    if (!duration) {
        if (show)
            setWindowOpacity(1);
        else
            hide();
        return;
    }
    {
        const QSignalBlocker blocker(&m_visibilityAnimation);
        m_visibilityAnimation.setDuration(duration);
        m_visibilityAnimation.setStartValue(start);
        m_visibilityAnimation.setEndValue(end);
        m_visibilityAnimation.setCurrentTime(0);
    }
    m_visibilityAnimation.start();
}
qreal ControlCenter::detailHeight(const QString &id) const {
    const auto &state = m_system->snapshot();
    if (id == "wifi" || id == "bluetooth") {
        const bool wifi = id == "wifi";
        const QString error = radioDetailError(state, wifi);
        const int errorHeight = radioErrorHeight(font(), error);
        const int rowCount = qMax(1, int(wifi ? state.networks.size() : state.devices.size()));
        const int rowStep = wifi ? 53 : 55;
        const int footer = wifi ? 132 : 80;
        const int listOrigin = radioListTop + (errorHeight ? errorHeight + radioErrorGap : 0);
        const qreal content = listOrigin + rowCount * rowStep + footer - detailTop;
        return qBound(wifi ? 300. : 225., content, fullDetailHeight);
    }
    if (id == "edit")
        return qMin(fullDetailHeight, EditorMetrics(font()).height(controlOrder().size()));
    if (id == "focus")
        return 320;
    if (id == "dark")
        return 292;
    if (id == "display")
        return 480;
    if (id == "battery")
        return showEnergyModeInBatteryDetail(state) ? 350 : 295;
    if (id == "energyMode")
        return 225;
    if (id == "sound")
        return qMin(fullDetailHeight, 417. + qMax(1, int(state.outputs.size())) * 57.);
    if (id == "media" || id == "music")
        return 550;
    if (QStringList{"nearby", "keyboard", "mirror", "airplay", "voice"}.contains(id))
        return 370;
    return fullDetailHeight;
}
QRectF ControlCenter::editorButtonRect() const {
    return m_editorRect;
}
void ControlCenter::updateDetailSource() {
    m_source = editorButtonRect();
    for (const auto &tile : m_tiles)
        if (tile.id == m_detail) {
            m_source = tile.rect;
            break;
        }
    m_sourceRadius = qMin(qMin(m_source.width(), m_source.height()), ShellAppearance::number("control.tileHeight")) / 2;
}
void ControlCenter::openDetail(const QString &id) {
    if (m_dismissing || (m_detail == id && m_progress >= 1 &&
                        m_animation.state() == QAbstractAnimation::Stopped))
        return;
    if (m_detail != id) {
        m_animation.stop();
        m_heightAnimation.stop();
        if (m_detail.isEmpty()) {
            if (ShellMotion::enabled()) {
                grabFramebuffer();
                m_rootFrame = surfaceSnapshot(true);
            }
        } else {
            m_progress = 1;
        }
        m_detail = id;
        m_detailScroll = 0;
        updateDetailSource();
        m_destination = QRectF(detailInset, detailTop, canvasWidth - 2 * detailInset, detailHeight(id));
    }
    m_system->setDetailsVisible(true, id);
    setProperty("controlDetail", m_detail);
    animateDetail(1);
}
void ControlCenter::back() {
    if (m_detail.isEmpty() || m_dismissing)
        return;
    m_heightAnimation.stop();
    m_system->setDetailsVisible(true);
    animateDetail(0);
}
void ControlCenter::animateDetail(qreal end) {
    if (m_animation.state() == QAbstractAnimation::Running &&
        m_animation.endValue().toReal() == end)
        return;
    m_animation.stop();
    m_hits.clear();
    m_hover = m_keyboard = -1;
    const qreal start = m_progress;
    const int duration = ShellMotion::duration(
        end > start ? "motion.controlExpandMs" : "motion.controlReturnMs", qAbs(end - start));
    if (!duration) {
        m_progress = end;
        finishSharedTransition();
        return;
    }
    m_volume->hide();
    m_brightness->hide();
    {
        const QSignalBlocker blocker(&m_animation);
        m_animation.setDuration(qMax(ShellMotion::duration("motion.controlMinimumMs"), duration));
        m_animation.setStartValue(start);
        m_animation.setEndValue(end);
        m_animation.setCurrentTime(0);
    }
    m_animation.start();
}
void ControlCenter::finishSharedTransition() {
    if (m_progress <= .001) {
        m_detail.clear();
        m_rootFrame = {};
    }
    setProperty("sharedElementProgress", m_progress);
    setProperty("controlDetail", m_detail);
    setDesktopCaptureEnabled(true);
    updateShapes();
    synchronizeDetailHeight();
    updateSliders();
    update();
}
void ControlCenter::synchronizeDetailHeight() {
    if (!isVisible() || m_dismissing || m_progress < .999
        || m_animation.state() == QAbstractAnimation::Running
        || (m_detail != "wifi" && m_detail != "bluetooth" && m_detail != "sound"
            && m_detail != "battery" && m_detail != "edit")) return;
    const qreal height = detailHeight(m_detail);
    if (m_heightAnimation.state() == QAbstractAnimation::Running
        && qFuzzyCompare(m_heightAnimation.endValue().toReal(), height)) return;
    if (qFuzzyCompare(m_destination.height(), height)) {
        m_heightAnimation.stop();
        return;
    }
    const qreal start = m_destination.height();
    {
        const QSignalBlocker blocker(&m_heightAnimation);
        m_heightAnimation.stop();
        m_heightAnimation.setDuration(ShellMotion::duration("motion.controlHeightMs"));
        m_heightAnimation.setStartValue(start);
        m_heightAnimation.setEndValue(height);
        m_heightAnimation.setCurrentTime(0);
    }
    m_heightAnimation.start();
    if (!m_heightAnimation.duration()) {
        m_destination.setHeight(height);
        updateShapes();
    }
}
void ControlCenter::updateShapes() {
    const bool expanded = !m_detail.isEmpty();
    // Reuse the detail surface for the root edit capsule, including an empty grid.
    setGlassObjectVisible(0, true);
    for (const auto &t : m_tiles) {
        setGlassObjectVisible(t.object, !expanded);
        setGlassObjectGeometry(t.object, t.rect.topLeft() * m_scale, t.rect.size() * m_scale);
        setGlassObjectCornerRadius(t.object, float(qMin(t.rect.width(), ShellAppearance::number("control.tileHeight")) * m_scale / 2));
    }
    if (expanded) {
        m_current =
            QRectF(m_source.topLeft() + (m_destination.topLeft() - m_source.topLeft()) * m_progress,
                   m_source.size() + (m_destination.size() - m_source.size()) * m_progress);
        setGlassObjectGeometry(0, m_current.topLeft() * m_scale, m_current.size() * m_scale);
        setGlassObjectCornerRadius(
            0, float((m_sourceRadius + (detailRadius - m_sourceRadius) * m_progress) * m_scale));
    } else {
        m_current = editorButtonRect();
        setGlassObjectGeometry(0, m_current.topLeft() * m_scale, m_current.size() * m_scale);
        setGlassObjectCornerRadius(0, float(m_current.height() / 2 * m_scale));
    }
    updateSliders();
}
void ControlCenter::updateSliders() {
    const auto &state = m_system->snapshot();
    const auto synchronize = [](QSlider *slider, bool available, int value) {
        const QSignalBlocker blocker(slider);
        slider->setEnabled(available);
        if (!slider->isSliderDown())
            slider->setValue(value);
    };
    synchronize(m_volume, state.audioAvailable, state.volume);
    synchronize(m_brightness, state.brightnessAvailable, state.brightness);
    QRectF volume, brightness;
    if (m_detail.isEmpty()) {
        for (const auto &t : m_tiles)
            if (t.id == "sound")
                volume = t.rect.adjusted(44, 41, -18, -9);
            else if (t.id == "display")
                brightness = t.rect.adjusted(43, 41, -32, -9);
    } else if (m_progress > .999) {
        if (m_detail == "sound")
            volume = QRectF(58, 120, 265, 28);
        if (m_detail == "display")
            brightness = QRectF(58, 120, 265, 28);
    }
    auto position = [&](QSlider *slider, QRectF rect) {
        if (!rect.isEmpty())
            setControlSliderAppearance(slider, m_detail.isEmpty());
        slider->setVisible(isVisible() && !m_dismissing && !rect.isEmpty() &&
                           m_animation.state() != QAbstractAnimation::Running);
        if (!rect.isEmpty())
            slider->setGeometry(
                QRect((rect.topLeft() * m_scale).toPoint(), (rect.size() * m_scale).toSize()));
    };
    position(m_volume, volume);
    position(m_brightness, brightness);
}
void ControlCenter::paintTile(QPainter &p, const Tile &tile) {
    const auto &state = m_system->snapshot();
    const QRectF r = tile.rect;
    const QString id = tile.id;
    if (r.width() < 100) {
        const bool active =
            (id == "dark" && ShellPreferences::instance()->dark()) ||
            (id == "stage" && ShellPreferences::instance()->value("shell/stage/enabled").toBool());
        if (active) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(248, 253, 255));
            p.drawEllipse(r);
        }
        glyph(p, r.adjusted(18, 18, -18, -18), id,
              active ? ShellPreferences::instance()->accent() : ink());
        return;
    }
    if (id == "sound" || id == "display" || id == "keyboard") {
        label(p, QRectF(r.x() + 17, r.y() + 9, r.width() - 34, 24), tile.title, 14, true);
        glyph(p, QRectF(r.x() + 17, r.y() + 41, 21, 20), id, mutedInk());
        if (id == "keyboard")
            label(p, QRectF(r.x() + 45, r.y() + 38, r.width() - 58, 25), QStringLiteral("系统设置"),
                  11, false, mutedInk());
        return;
    }
    if (id == "media") {
        const auto &media = SystemMediaSession::instance()->snapshot();
        QRectF art(r.x() + 17, r.y() + 17, 46, 46);
        if (!media.artwork.isNull())
            p.drawImage(art, media.artwork);
        else
            glyph(p, art, "media", mutedInk());
        label(p, QRectF(r.x() + 17, r.y() + 72, r.width() - 34, 25),
              media.available ? media.title : QStringLiteral("无播放内容"), 14, true);
        label(p, QRectF(r.x() + 17, r.y() + 95, r.width() - 34, 21), media.artist, 12, false,
              mutedInk());
        const QRectF prev(r.x() + 18, r.bottom() - 35, 27, 25),
            play(r.center().x() - 14, r.bottom() - 35, 28, 25),
            next(r.right() - 45, r.bottom() - 35, 27, 25);
        label(p, prev, QStringLiteral("◀◀"), 17, false, media.canPrevious ? ink() : mutedInk(),
              Qt::AlignCenter);
        label(p, play, media.playing ? QStringLiteral("Ⅱ") : QStringLiteral("▶"), 23, true,
              media.canToggle ? ink() : mutedInk(), Qt::AlignCenter);
        label(p, next, QStringLiteral("▶▶"), 17, false, media.canNext ? ink() : mutedInk(),
              Qt::AlignCenter);
        if (m_progress == 0) {
            addHit(
                prev, "mediaPrevious", QStringLiteral("上一首"),
                [] {
                    SystemMediaSession::instance()->sendCommand(
                        SystemMediaSession::Command::Previous);
                },
                media.canPrevious);
            addHit(
                play, "mediaToggle", QStringLiteral("播放或暂停"),
                [] {
                    SystemMediaSession::instance()->sendCommand(
                        SystemMediaSession::Command::TogglePlayback);
                },
                media.canToggle);
            addHit(
                next, "mediaNext", QStringLiteral("下一首"),
                [] {
                    SystemMediaSession::instance()->sendCommand(SystemMediaSession::Command::Next);
                },
                media.canNext);
        }
        return;
    }
    bool active = (id == "wifi" && state.wifiOn) || (id == "bluetooth" && state.bluetoothOn) ||
                  (id == "focus" && ShellPreferences::instance()->value("shell/focus").toBool()) ||
                  (id == "dark" && ShellPreferences::instance()->dark()) ||
                  (id == "energyMode" && state.energySaverActive);
    const QRectF circle(r.x() + 15, r.y() + 14, 40, 40);
    p.setPen(Qt::NoPen);
    p.setBrush(active ? QColor(248, 253, 255) : QColor(235, 248, 255, 34));
    p.drawEllipse(circle);
    const QRectF icon = circle.adjusted(9, 9, -9, -9);
    if (id == "battery")
        batteryGlyph(p, icon, state.hasBattery ? state.battery : -1);
    else
        glyph(p, icon, id == "dark" ? "focus" : id,
              active ? ShellPreferences::instance()->accent() : ink());
    QString status;
    if (id == "wifi")
        status = state.wifiStatus();
    else if (id == "bluetooth")
        status = state.bluetoothAvailable
                     ? (state.bluetoothOn ? QStringLiteral("打开") : QStringLiteral("关闭"))
                     : QStringLiteral("不可用");
    else if (id == "focus" || id == "dark")
        status = active ? QStringLiteral("打开") : QStringLiteral("关闭");
    else if (id == "battery") {
        status = state.batteryPercentage();
        if (status.isEmpty())
            status = state.batteryPresenceKnown && !state.hasBattery
                ? QStringLiteral("无电池") : QStringLiteral("电量未知");
    } else if (id == "energyMode")
        status = energyModeStatus(state);
    else if (id == "nearby")
        status = QStringLiteral("Windows 共享");
    const qreal titleY = status.isEmpty() ? (r.height() - 24) / 2 : 10;
    label(p, QRectF(r.x() + 65, r.y() + titleY, r.width() - 75, 24), tile.title, 15, true);
    if (!status.isEmpty()) {
        QFont statusFont = font();
        statusFont.setPixelSize(12);
        const QFontMetrics metrics(statusFont);
        const int availableWidth = qMax(0, qFloor(r.width() - 75));
        const QRectF statusRect(r.x() + 65, r.y() + 32, availableWidth, r.height() - 39);
        if (id == "wifi" && metrics.horizontalAdvance(status) > availableWidth) {
            QTextLayout layout(status, statusFont);
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(option);
            layout.beginLayout();
            auto line = layout.createLine();
            if (line.isValid()) {
                line.setLineWidth(availableWidth);
                const int length = line.textLength();
                const QString secondLine = metrics.elidedText(status.mid(length).trimmed(), Qt::ElideRight, availableWidth);
                status = status.left(length).trimmed() + QLatin1Char('\n') + secondLine;
            }
            layout.endLayout();
        } else {
            status = metrics.elidedText(status, Qt::ElideRight, availableWidth);
        }
        label(p, statusRect, status, 12, false, mutedInk(), Qt::AlignLeft | Qt::AlignTop);
    }
}
void ControlCenter::paintOverlay(QPainter &p) {
    p.save();
    p.scale(m_scale, m_scale);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    m_hits.clear();
    if (m_detail.isEmpty()) {
        for (const auto &t : m_tiles) {
            addHit(t.rect, "detail:" + t.id, t.title, [this, id = t.id] {
                if (id == "screenshot") {
                    hide();
                    m_action("screenshot");
                } else if (id == "stage")
                    m_action("toggleStage");
                else if (id == "dark")
                    requestToggle(id);
                else
                    openDetail(id);
            });
            paintTile(p, t);
            if (t.id == "wifi" || t.id == "bluetooth" || t.id == "focus" || t.id == "dark")
                addHit(QRectF(t.rect.x() + 10, t.rect.y() + 9, 51, 50), "toggle:" + t.id, t.title,
                       [this, id = t.id] { requestToggle(id); });
        }
        const QRectF edit = editorButtonRect();
        label(p, edit, QStringLiteral("编辑控制"),
                      qRound(ShellAppearance::number("control.editorTextSize")),
                      true, mutedInk(), Qt::AlignCenter);
        addHit(edit, "editControls", QStringLiteral("编辑控制"), [this] { openDetail("edit"); });
    } else {
        if (m_progress < 1) {
            p.save();
            p.setOpacity(1 - m_progress);
            const qreal pixelsPerUnit = m_rootFrame.width() / canvasWidth;
            for (const auto &tile : m_tiles) {
                if (tile.id == m_detail)
                    continue;
                if (m_rootFrame.isNull()) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(darkModeEnabled() ? QColor(38, 61, 71, 190)
                                                 : QColor(235, 246, 251, 190));
                    const qreal radius = qMin(tile.rect.width(), ShellAppearance::number("control.tileHeight")) / 2;
                    p.drawRoundedRect(tile.rect, radius, radius);
                    paintTile(p, tile);
                } else {
                    const QRectF source(tile.rect.topLeft() * pixelsPerUnit,
                                        tile.rect.size() * pixelsPerUnit);
                    p.drawImage(tile.rect, m_rootFrame, source);
                }
            }
            if (m_source != editorButtonRect())
                button(p, editorButtonRect(), QStringLiteral("编辑控制"));
            p.restore();
        }
        p.save();
        QPainterPath clip;
        const qreal radius = m_sourceRadius + (detailRadius - m_sourceRadius) * m_progress;
        clip.addRoundedRect(m_current, radius, radius);
        p.setClipPath(clip);
        p.setOpacity(m_progress);
        if (m_detail == "edit")
            paintEdit(p);
        else
            paintDetail(p);
        p.restore();
        if (m_progress < 1) {
            p.save();
            p.setOpacity(1 - m_progress);
            p.translate(m_current.topLeft() - m_source.topLeft());
            if (m_source == editorButtonRect())
                label(p, m_source, QStringLiteral("编辑控制"),
                      qRound(ShellAppearance::number("control.editorTextSize")),
                      true, mutedInk(), Qt::AlignCenter);
            for (const auto &t : m_tiles)
                if (t.id == m_detail)
                    paintTile(p, t);
            p.restore();
        }
    }
    if (m_dismissing || m_animation.state() != QAbstractAnimation::Stopped)
        m_hits.clear();
    if (m_scale != 1)
        for (auto &hit : m_hits) {
            hit.rect = QRectF(hit.rect.topLeft() * m_scale, hit.rect.size() * m_scale);
        }
    p.restore();
}
void ControlCenter::requestToggle(const QString &id) {
    auto *p = ShellPreferences::instance();
    const auto &state = m_system->snapshot();
    if (id == "wifi") {
        if (state.wifiAvailable)
            m_system->request(SystemControls::Command::Wifi, !state.wifiOn);
        else
            openDetail(id);
    } else if (id == "bluetooth") {
        if (state.bluetoothAvailable)
            m_system->request(SystemControls::Command::Bluetooth, !state.bluetoothOn);
        else
            openDetail(id);
    } else if (id == "focus")
        p->setValue("shell/focus", !p->value("shell/focus").toBool());
    else if (id == "dark")
        p->setValue("shell/theme", p->dark() ? 0 : 1);
    update();
}
void ControlCenter::paintDetail(QPainter &p) {
    const auto &s = m_system->snapshot();
    const QString id = m_detail == "music" ? QStringLiteral("media") : m_detail;
    m_detailScrollMaximum = 0;
    const QRectF backRect(23, 53, 30, 28);
    glyph(p, backRect, "back");
    if (m_progress > .99)
        addHit(backRect, "controlBack", QStringLiteral("返回控制中心"), [this] { back(); });
    label(p, QRectF(60, 54, 220, 29), titleFor(id), 20, true);
    auto line = [&](int y) {
        p.setPen(QColor(216, 242, 250, 36));
        p.drawLine(QPointF(29, y), QPointF(330, y));
    };
    auto text = [&](int y, const QString &title, const QString &subtitle = QString{},
                    std::function<void()> action = {}, bool active = false) {
        QRectF r(28, y, 304, 49);
        if (active) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(218, 242, 253, 28));
            p.drawRoundedRect(r, 12, 12);
        }
        const QRectF titleRect = r.adjusted(8, 0, -8, subtitle.isEmpty() ? 0 : -17);
        QFont titleFont = font();
        titleFont.setPixelSize(15);
        titleFont.setWeight(active ? QFont::DemiBold : QFont::Normal);
        const QString displayTitle = QFontMetrics(titleFont).elidedText(
            title, Qt::ElideRight, qFloor(titleRect.width()));
        label(p, titleRect, displayTitle, 15, active);
        if (!subtitle.isEmpty()) {
            const QRectF subtitleRect = r.adjusted(8, 27, -8, -4);
            titleFont.setPixelSize(11);
            titleFont.setWeight(QFont::Normal);
            const QString displaySubtitle = QFontMetrics(titleFont).elidedText(
                subtitle, Qt::ElideRight, qFloor(subtitleRect.width()));
            label(p, subtitleRect, displaySubtitle, 11, false, mutedInk());
        }
        const QRectF visible = p.hasClipping() ? r.intersected(p.clipBoundingRect()) : r;
        if (action && m_progress > .99 && !visible.isEmpty())
            addHit(visible, title, subtitle.isEmpty() ? title : title + QStringLiteral("，") + subtitle,
                   std::move(action));
    };
    auto setting = [&](const QString &control) {
        const int footer = qRound(m_destination.bottom() - 54);
        const QRectF r(27, footer, 306, 37);
        line(footer - 10);
        label(p, r, titleFor(control) + QStringLiteral("设置…"), 15);
        if (m_progress > .99)
            addHit(r, "nativeSettings", titleFor(control) + QStringLiteral("设置"),
                   [control] { SystemControls::openSettings(control); });
    };
    if (id == "wifi" || id == "bluetooth") {
        const bool available = id == "wifi" ? s.wifiAvailable : s.bluetoothAvailable,
                   on = id == "wifi" ? s.wifiOn : s.bluetoothOn;
        QRectF toggle(272, 56, 52, 27);
        button(p, toggle, on ? QStringLiteral("开") : QStringLiteral("关"), on);
        if (m_progress > .99)
            addHit(
                toggle, "radioToggle", QStringLiteral("无线开关"),
                [this, id] { requestToggle(id); }, available);
        line(99);
        const QString error = radioDetailError(s, id == "wifi");
        const int footer = id == "wifi" ? 132 : 80;
        const int errorHeight = qMin(radioErrorHeight(font(), error),
                                    qMax(0, qRound(m_destination.bottom()) - footer -
                                               radioListTop - radioErrorGap - 55));
        if (errorHeight > 0) {
            const QRectF errorRect(31, radioListTop, radioErrorWidth, errorHeight);
            p.save();
            p.setClipRect(errorRect, Qt::IntersectClip);
            label(p, errorRect, error, radioErrorTextSize, false, mutedInk(),
                  Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap);
            p.restore();
        }
        const int listTop = radioListTop + (errorHeight ? errorHeight + radioErrorGap : 0);
        if (id == "wifi") {
            const int listBottom = qRound(m_destination.bottom() - 132);
            m_detailScrollMaximum = qMax(0, int(s.networks.size()) * 53 - (listBottom - listTop));
            m_detailScroll = qBound(0, m_detailScroll, m_detailScrollMaximum);
            int y = listTop - m_detailScroll;
            p.save();
            p.setClipRect(QRectF(27, listTop, 304, listBottom - listTop), Qt::IntersectClip);
            for (const auto &n : s.networks) {
                if (y + 49 < listTop) {
                    y += 53;
                    continue;
                }
                if (y >= listBottom)
                    break;
                text(
                    y, n.name,
                    QStringLiteral("信号 %1% · %2")
                        .arg(n.signal)
                        .arg(n.connected ? QStringLiteral("已连接")
                             : n.secure  ? QStringLiteral("安全网络")
                                         : QStringLiteral("开放网络")),
                    [this, n] {
                        if (n.connected)
                            m_system->request(SystemControls::Command::DisconnectWifi);
                        else if (!n.profile.isEmpty())
                            m_system->request(SystemControls::Command::ConnectWifi, n.profile);
                        else
                            SystemControls::openSettings("wifi");
                    },
                    n.connected);
                y += 53;
            }
            p.restore();
            if (s.networks.isEmpty() && s.networkError.isEmpty())
                text(122, on ? QStringLiteral("没有发现网络") : QStringLiteral("Wi-Fi 已关闭"));
            text(listBottom + 10, QStringLiteral("其他网络…"),
                 QStringLiteral("使用 Windows 安全界面连接或输入凭据"),
                 [] { SystemControls::openSettings("wifi"); });
        } else {
            const int listBottom = qRound(m_destination.bottom() - 80);
            m_detailScrollMaximum = qMax(0, int(s.devices.size()) * 55 - (listBottom - listTop));
            m_detailScroll = qBound(0, m_detailScroll, m_detailScrollMaximum);
            int y = listTop - m_detailScroll;
            p.save();
            p.setClipRect(QRectF(27, listTop, 304, listBottom - listTop), Qt::IntersectClip);
            for (const auto &d : s.devices) {
                if (y + 49 < listTop) {
                    y += 55;
                    continue;
                }
                if (y >= listBottom)
                    break;
                QString status = d.connected ? QStringLiteral("已连接") : QStringLiteral("已配对");
                if (d.connected && d.battery >= 0 && d.battery <= 100)
                    status += QStringLiteral(" · %1%").arg(d.battery);
                text(y, d.name, status,
                     [] { SystemControls::openSettings("bluetooth"); }, d.connected);
                y += 55;
            }
            p.restore();
            if (s.devices.isEmpty())
                text(y, QStringLiteral("未显示已连接或已配对的设备"),
                     QStringLiteral("在 Windows 蓝牙设置中查看或添加设备"));
        }
        setting(id);
    } else if (id == "sound") {
        glyph(p, QRectF(30, 122, 23, 23), "sound");
        text(
            166, s.muted ? QStringLiteral("取消静音") : QStringLiteral("静音"), {},
            [this, s] { m_system->request(SystemControls::Command::Mute, !s.muted); }, s.muted);
        line(223);
        label(p, QRectF(35, 233, 290, 22), QStringLiteral("输出"), 13, true, mutedInk());
        const int listTop = 265;
        const int helpTop = qRound(m_destination.bottom()) - 170;
        const int listBottom = helpTop - 22;
        m_detailScrollMaximum = qMax(0, int(s.outputs.size()) * 57 - (listBottom - listTop));
        m_detailScroll = qBound(0, m_detailScroll, m_detailScrollMaximum);
        int y = listTop - m_detailScroll;
        p.save();
        p.setClipRect(QRectF(27, listTop, 306, listBottom - listTop), Qt::IntersectClip);
        for (const auto &output : s.outputs) {
            if (y + 49 < listTop) {
                y += 57;
                continue;
            }
            if (y >= listBottom)
                break;
            text(
                y, (output.current ? QStringLiteral("✓ ") : QString{}) + output.name,
                output.current ? QStringLiteral("当前输出")
                               : QStringLiteral("打开 Windows 设备设置"),
                [id = output.id] { SystemControls::openAudioOutputSettings(id); },
                output.current);
            y += 57;
        }
        p.restore();
        if (!s.audioAvailable)
            text(260, s.audioError);
        label(p, QRectF(35, helpTop, 290, 75),
              QStringLiteral("耳机降噪、空间音频和对话感知取决于设备驱动。请使用设"
                             "备应用或 Windows 声音设置。"),
              12, false, mutedInk(), Qt::TextWordWrap);
        setting(id);
    } else if (id == "display") {
        glyph(p, QRectF(30, 122, 23, 23), "display");
        if (!s.brightnessAvailable)
            label(p, QRectF(32, 163, 296, 67), s.displayError, 12, false, mutedInk(),
                  Qt::TextWordWrap);
        text(
            255, QStringLiteral("深色模式"),
            ShellPreferences::instance()->dark() ? QStringLiteral("打开") : QStringLiteral("关闭"),
            [this] { requestToggle("dark"); }, ShellPreferences::instance()->dark());
        text(319, QStringLiteral("夜间模式…"), QStringLiteral("Windows 夜间模式设置"),
             [] { SystemControls::openSettings("night"); });
        text(383, QStringLiteral("颜色与原彩显示…"), QStringLiteral("原彩显示由显示器和驱动提供"),
             [] { SystemControls::openSettings("color"); });
        setting(id);
    } else if (id == "battery") {
        const QString percentage = s.batteryPercentage();
        QString level = percentage.isEmpty() ? QStringLiteral("电量未知") : percentage;
        if (s.batteryPresenceKnown && !s.hasBattery)
            level = QStringLiteral("无电池");
        QString source;
        if (s.acPower)
            source = QStringLiteral("电源：电源适配器");
        else if (s.acPowerKnown && s.hasBattery)
            source = QStringLiteral("电源：电池");
        text(100, level, source);

        QString status;
        if (s.charging)
            status = QStringLiteral("正在充电");
        else if (s.hasBattery && s.acPower)
            status = s.battery == 100 ? QStringLiteral("已充满电")
                                      : QStringLiteral("电池没有在充电");
        else if (s.remainingMinutes >= 0)
            status = QStringLiteral("预计剩余 %1 分钟").arg(s.remainingMinutes);
        if (!status.isEmpty())
            text(155, status);

        const bool showEnergyMode = showEnergyModeInBatteryDetail(s);
        const int energySettingsTop = showEnergyMode ? 275 : 220;
        if (showEnergyMode) {
            const QString mode = s.energySaverActive ? QStringLiteral("打开") : energyModeStatus(s);
            text(210, QStringLiteral("低电量模式"), mode, {}, s.energySaverActive);
        }
        line(energySettingsTop - 9);
        text(energySettingsTop, QStringLiteral("能耗设置…"), {},
             [] { SystemControls::openSettings("power"); });
        setting(id);
    } else if (id == "energyMode") {
        text(100, QStringLiteral("低电量模式"), energyModeStatus(s), {}, s.energySaverActive);
        line(158);
        text(166, QStringLiteral("能耗设置…"), {},
             [] { SystemControls::openSettings("power"); });
    } else if (id == "media") {
        const auto &media = SystemMediaSession::instance()->snapshot();
        QRectF art(95, 115, 170, 170);
        if (!media.artwork.isNull())
            p.drawImage(art, media.artwork);
        else
            glyph(p, art.adjusted(45, 45, -45, -45), "media");
        label(p, QRectF(30, 306, 300, 48),
              media.available ? media.title : QStringLiteral("无播放内容"), 20, true, {},
              Qt::AlignCenter | Qt::TextWordWrap);
        label(p, QRectF(30, 360, 300, 32), media.artist, 14, false, mutedInk(), Qt::AlignCenter);
        const QStringList symbols = {"◀◀", media.playing ? "Ⅱ" : "▶", "▶▶"};
        for (int i = 0; i < 3; ++i) {
            QRectF r(61 + i * 81, 416, 66, 58);
            button(p, r, symbols[i]);
            if (m_progress > .99)
                addHit(
                    r, "mediaCommand" + QString::number(i), symbols[i],
                    [i] {
                        SystemMediaSession::instance()->sendCommand(
                            i == 0   ? SystemMediaSession::Command::Previous
                            : i == 1 ? SystemMediaSession::Command::TogglePlayback
                                     : SystemMediaSession::Command::Next);
                    },
                    i == 0   ? media.canPrevious
                    : i == 1 ? media.canToggle
                             : media.canNext);
        }
        label(p, QRectF(35, 514, 290, 48), media.source, 12, false, mutedInk(), Qt::AlignCenter);
    } else if (id == "focus") {
        text(
            118, QStringLiteral("项目免打扰"),
            ShellPreferences::instance()->value("shell/focus").toBool() ? QStringLiteral("打开")
                                                                        : QStringLiteral("关闭"),
            [this] { requestToggle("focus"); },
            ShellPreferences::instance()->value("shell/focus").toBool());
        text(205, QStringLiteral("Windows 专注设置…"), QStringLiteral("系统通知和专注时段"),
             [] { SystemControls::openSettings("focus"); });
        setting(id);
    } else if (id == "dark") {
        text(
            130, QStringLiteral("浅色"), {},
            [] { ShellPreferences::instance()->setValue("shell/theme", 0); },
            !ShellPreferences::instance()->dark());
        text(
            194, QStringLiteral("深色"), {},
            [] { ShellPreferences::instance()->setValue("shell/theme", 1); },
            ShellPreferences::instance()->dark());
        text(258, QStringLiteral("自动"), QStringLiteral("跟随 Windows 外观"),
             [] { ShellPreferences::instance()->setValue("shell/theme", 2); });
    } else {
        const QString explanation =
            id == "nearby"     ? QStringLiteral("使用 Windows 附近共享接收与发送文件。AirDrop "
                                                    "是设备专有协议。")
            : id == "keyboard" ? QStringLiteral("键盘亮度由硬件驱动控制；此设备没有通用亮度接口。")
            : id == "mirror" || id == "airplay"
                ? QStringLiteral("通过 Windows 无线投影连接显示器。")
                : QStringLiteral("使用 Windows 录音机创建真实录音。");
        label(p, QRectF(34, 126, 292, 120), explanation, 16, false, {}, Qt::TextWordWrap);
        text(301, QStringLiteral("打开…"), {}, [id] {
            if (id == "mirror" || id == "airplay")
                SystemControls::projectScreen();
            else if (id == "voice")
                QDesktopServices::openUrl(QUrl("ms-callrecording:"));
            else
                SystemControls::openSettings(id);
        });
    }
    if (id != "battery" && !s.error.isEmpty())
        label(p, QRectF(30, m_destination.bottom() - 100, 300, 34), s.error, 11, false,
              QColor(255, 211, 161), Qt::TextWordWrap);
}
void ControlCenter::paintEdit(QPainter &p) {
    const EditorMetrics metrics(font());
    const QRectF body = m_destination.adjusted(metrics.inset, metrics.inset, -metrics.inset, -metrics.inset);
    const QRectF backButton(body.topLeft(), QSizeF(metrics.headerHeight, metrics.headerHeight));
    glyph(p, backButton, "back");
    addHit(backButton, "editBack", QStringLiteral("返回"), [this] { back(); });
    label(p, QRectF(backButton.right() + metrics.gap, body.top(),
                    body.width() - backButton.width() - metrics.gap, metrics.headerHeight),
          titleFor("edit"), metrics.titleSize, true);
    const QStringList hidden = hiddenControls();
    const auto order = controlOrder();
    qreal listTop = body.top() + metrics.headerHeight + metrics.gap;
    if (metrics.suggestionHeight > 0) {
        const auto &state = m_system->snapshot();
        const QPair<QString, bool> suggestions[] = {
            {QStringLiteral("sound"), state.audioAvailable},
            {QStringLiteral("display"), state.brightnessAvailable},
            {QStringLiteral("wifi"), state.wifiAvailable},
            {QStringLiteral("bluetooth"), state.bluetoothAvailable},
            {QStringLiteral("energyMode"), state.energySaverKnown}
        };
        QString suggested;
        for (const auto &[id, available] : suggestions) {
            if (available && hidden.contains(id)) {
                suggested = id;
                break;
            }
        }
        const QRectF suggestion(body.left(), listTop, body.width(), metrics.rowHeight);
        label(p, suggestion,
              suggested.isEmpty() ? QStringLiteral("已显示所有适用控制")
                                  : QStringLiteral("建议添加：%1  ＋").arg(titleFor(suggested)),
              metrics.rowTextSize, false, mutedInk());
        if (!suggested.isEmpty())
            addHit(suggestion, "suggested:" + suggested, QStringLiteral("添加建议控制"),
                   [suggested] {
                       setControlVisible(suggested, true);
                   });
        listTop += metrics.suggestionHeight;
    }
    const QRectF list(body.left(), listTop, body.width(), qMax(0., body.bottom() - metrics.footerHeight - listTop));
    m_detailScrollMaximum = qMax(0, qCeil(order.size() * metrics.rowHeight - list.height()));
    m_detailScroll = qBound(0, m_detailScroll, m_detailScrollMaximum);
    const qreal arrowSize = metrics.rowHeight - metrics.gap;
    p.save();
    p.setClipRect(list, Qt::IntersectClip);
    for (qsizetype index = 0; index < order.size(); ++index) {
        const auto id = order.at(index);
        const qreal y = list.top() + index * metrics.rowHeight - m_detailScroll;
        const QRectF row(list.left(), y, list.width(), metrics.rowHeight);
        if (!row.intersects(list))
            continue;
        const QRectF down(row.right() - arrowSize, y + metrics.gap / 2, arrowSize, arrowSize);
        const QRectF up = down.translated(-arrowSize - metrics.gap, 0);
        const QRectF name(row.left(), row.top(), up.left() - row.left() - metrics.gap, row.height());
        label(p, name,
              (hidden.contains(id) ? QStringLiteral("○  ") : QStringLiteral("✓  ")) + titleFor(id),
              metrics.rowTextSize);
        button(p, up, QStringLiteral("↑"));
        button(p, down, QStringLiteral("↓"));
        addHit(name.intersected(list), "visibility:" + id, titleFor(id), [id] {
            setControlVisible(id, hiddenControls().contains(id));
        });
        if (index > 0 && up.intersects(list))
            addHit(up.intersected(list), "up:" + id, QStringLiteral("上移"), [this, id] { reorder(id, -1); });
        if (index + 1 < order.size() && down.intersects(list))
            addHit(down.intersected(list), "down:" + id, QStringLiteral("下移"), [this, id] { reorder(id, 1); });
    }
    p.restore();
    const qreal resetWidth = qMin(body.width(), metrics.buttonWidth);
    const QRectF reset(body.center().x() - resetWidth / 2, body.bottom() - metrics.buttonHeight,
                       resetWidth, metrics.buttonHeight);
    button(p, reset, QStringLiteral("恢复默认控制"));
    addHit(reset, "resetControls", QStringLiteral("恢复默认"), [] {
        auto *p = ShellPreferences::instance();
        p->setValue("shell/controls/order", defaultControls());
        p->setValue("shell/controls/hidden", QStringList{"battery"});
        p->setValue("shell/controls/energyModeVisible", false);
    });
}
void ControlCenter::reorder(const QString &id, int direction) {
    auto *prefs = ShellPreferences::instance();
    auto order = controlOrder();
    const int index = order.indexOf(id), next = index + direction;
    if (index >= 0 && next >= 0 && next < order.size()) {
        order.swapItemsAt(index, next);
        prefs->setValue("shell/controls/order", order);
    }
}
void ControlCenter::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    updateShapes();
}
void ControlCenter::hideEvent(QHideEvent *e) {
    m_visibilityAnimation.stop();
    m_dismissing = false;
    setWindowOpacity(1);
    if (m_bar)
        m_bar->setControlPanelOpen(false);
    m_heightAnimation.stop();
    m_animation.stop();
    m_system->setDetailsVisible(false);
    m_volume->hide();
    m_brightness->hide();
    setDesktopCaptureEnabled(true);
    ShellSurface::hideEvent(e);
}
void ControlCenter::showEvent(QShowEvent *e) {
    ShellSurface::showEvent(e);
    updateShapes();
    updateSliders();
}
void ControlCenter::keyPressEvent(QKeyEvent *e) {
    if (!m_detail.isEmpty() && (e->key() == Qt::Key_PageUp || e->key() == Qt::Key_PageDown)) {
        m_detailScroll = qBound(0, m_detailScroll + (e->key() == Qt::Key_PageUp ? -320 : 320),
                                m_detailScrollMaximum);
        update();
        e->accept();
        return;
    }
    if ((e->key() == Qt::Key_Escape || e->key() == Qt::Key_Backspace) && !m_detail.isEmpty()) {
        back();
        return;
    }
    ShellSurface::keyPressEvent(e);
}
void ControlCenter::wheelEvent(QWheelEvent *e) {
    if (!m_detail.isEmpty() && m_progress == 1. && m_detailScrollMaximum > 0) {
        const int delta = e->pixelDelta().isNull() ? e->angleDelta().y() / 2 : e->pixelDelta().y();
        m_detailScroll = qBound(0, m_detailScroll - delta, m_detailScrollMaximum);
        update();
        e->accept();
        return;
    }
    ShellSurface::wheelEvent(e);
}
void ControlCenter::contextMenuEvent(QContextMenuEvent *e) {
    const int hit = hitAt(e->pos());
    if (hit < 0)
        return;
    auto *menu = LiquidGlassMenu::reusable(this, QStringLiteral("context"));
    if (!menu)
        return;
    connect(menu->addAction(QStringLiteral("编辑控制…")), &QAction::triggered, menu,
            [this] { openDetail("edit"); });
    menu->popup(e->globalPos());
}
