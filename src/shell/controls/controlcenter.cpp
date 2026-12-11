#include "platform/visualaccessibility.h"
#include "controlcenter.h"
#include "controlgallery.h"
#include "controllayout.h"
#include "controlmotion.h"
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QApplication>
#include <QLineF>
#include <QTextLayout>
#include "shell/menubar/menubarwindow.h"
#include "shell/shellmotion.h"
#include "media/systemmediasession.h"
#include "shell/settings/shellpreferences.h"
#include "systemcontrols.h"
#include "ui/menus/liquidglassmenu.h"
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
#include <QCursor>
#include <algorithm>
#include <array>
#include <utility>
namespace {
// The detail pages share a logical canvas that scales to the available work area.
struct ControlGeometry {
    const qreal canvasWidth = ShellAppearance::number("control.canvasWidth");
    const qreal detailInset = ShellAppearance::number("control.canvasInset");
    const qreal detailTop = ShellAppearance::number("control.detailTop");
    const qreal fullDetailHeight = ShellAppearance::number("control.detailHeight");
    // The reference widths are measured in logical Mac points.
    const qreal referenceUnit = (canvasWidth - 2 * detailInset) / ShellAppearance::number("control.referenceGridWidth");
    const qreal detailPanelWidth = qMin(canvasWidth, ShellAppearance::number("control.referenceDetailWidth") * referenceUnit);
    const qreal detailPanelInset = (canvasWidth - detailPanelWidth) / 2;
    const qreal detailRadius = ShellAppearance::number("control.detailRadius") * referenceUnit;
};
const ControlGeometry &controlGeometry() {
    static const ControlGeometry geometry;
    return geometry;
}
constexpr int gridColumns = 4;

constexpr auto controlSliderCompact = "controlSliderCompact";

bool compactSliderOption(const QStyleOptionSlider *option, const QWidget *widget) {
    if (option->subControls == QStyle::SC_SliderGroove) return true;
    if (option->subControls == QStyle::SC_SliderHandle) return false;
    return widget->property(controlSliderCompact).toBool();
}

class ControlCenterSliderStyle final : public QProxyStyle {
  public:
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex *option,
                         SubControl part, const QWidget *widget) const override {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (control != CC_Slider || !slider || !widget)
            return QProxyStyle::subControlRect(control, option, part, widget);

        const QRect rect = slider->rect;
        const bool compact = compactSliderOption(slider, widget);
        if (part == SC_SliderGroove) {
            const int height = compact ? 4 : 6;
            return {rect.x(), rect.y() + (rect.height() - height) / 2, rect.width(), height};
        }
        if (part == SC_SliderHandle) {
            const int length = qMin(compact ? 18 : 16, rect.width());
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

        const bool compact = compactSliderOption(slider, widget);
        const auto &access = VisualAccessibility::instance()->state();
        const QColor fillColor = access.increasedContrast ? access.ink : QColor(248, 253, 255);
        QColor trackColor = access.increasedContrast ? access.ink : QColor(195, 222, 233);
        trackColor.setAlpha(50);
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
        painter->setBrush(trackColor);
        painter->drawRoundedRect(track, radius, radius);
        painter->setBrush(fillColor);
        const qreal fillRadius = qMin(radius, filled.width() / 2);
        painter->drawRoundedRect(filled, fillRadius, fillRadius);
        if (!compact) {
            const QRectF handle = subControlRect(control, option, SC_SliderHandle, widget);
            const qreal diameter = qMin(handle.width(), handle.height());
            painter->setBrush(fillColor);
            painter->drawEllipse(handle.center(), diameter / 2, diameter / 2);
        }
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
    void paintIdentity(QPainter &painter, const QRect &rectangle, bool compact) const {
        QStyleOptionSlider option; initStyleOption(&option);
        option.rect = rectangle;
        option.subControls = compact ? QStyle::SC_SliderGroove : QStyle::SC_SliderHandle;
        style()->drawComplexControl(QStyle::CC_Slider, &option, &painter, this);
    }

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

struct DetailMetrics {
    const QFont &font;
    const qreal unit = controlGeometry().referenceUnit;
    const QRectF panel{controlGeometry().detailPanelInset, controlGeometry().detailTop, controlGeometry().detailPanelWidth, controlGeometry().fullDetailHeight};
    const qreal padding = 14 * controlGeometry().referenceUnit, spacing = 4 * controlGeometry().referenceUnit;
    QRectF body() const { return panel.adjusted(padding, 0, -padding, 0); }
    int textSize() const { return qRound(13 * unit); }
    qreal textHeight(const QString &text, int pixels, qreal width, bool bold = false) const {
        if (text.isEmpty()) return 0;
        QFont face = font;
        face.setPixelSize(pixels);
        face.setWeight(bold ? QFont::DemiBold : QFont::Normal);
        const QFontMetricsF measure(face);
        const qreal height = measure.boundingRect(QRectF(0, 0, qMax(1., width), 0),
            Qt::TextWordWrap | Qt::TextWrapAnywhere, text).height();
        const int lines = qMax(1, qRound(height / measure.height()));
        return qCeil(lines * measure.ascent());
    }
    qreal headerHeight() const {
        return qMax(24 * unit, textHeight(QStringLiteral("控制中心"), textSize(), body().width(), true) + 4 * unit);
    }
    qreal headerBottom() const { return panel.top() + 40 * unit; }
    QRectF slider(const QString &id = QStringLiteral("sound")) const {
        const auto r = body();
        const qreal leading = id == "display" ? 22.5 : id == "keyboard" ? 25 : 20;
        const qreal trailing = id == "display" ? 24 : id == "keyboard" ? 27 : 30;
        const qreal top = id == "display" ? 43 : id == "keyboard" ? 41 : 38.5;
        return QRectF(r.left() + leading * unit, panel.top() + top * unit,
                      qMax(0., r.width() - (leading + trailing) * unit), 16 * unit);
    }
};

struct CompactSliderLayout {
    enum class Trailing { None, Title, Track };
    QRectF title, leadingIcon, trailingIcon, track;

    CompactSliderLayout(const QRectF &tile, const QFont &base, Trailing trailing) {
        QFont font = base;
        font.setPixelSize(14);
        font.setWeight(QFont::DemiBold);
        const qreal textHeight = QFontMetricsF(font).height();
        const qreal inset = tile.height() * .23;
        const qreal iconSize = qMin(textHeight, tile.height() / 3);
        const qreal padding = iconSize / 2;
        const qreal top = tile.top() + (tile.height() - textHeight - padding - iconSize) / 2;
        const qreal left = tile.left() + inset;
        const qreal right = tile.right() - inset;
        title = QRectF(left, top, qMax(0., right - left - (trailing == Trailing::Title ? iconSize + padding : 0)), textHeight);
        leadingIcon = QRectF(left, title.bottom() + padding, iconSize, iconSize);
        if (trailing != Trailing::None)
            trailingIcon = QRectF(right - iconSize, trailing == Trailing::Track ? leadingIcon.top() : top,
                                  iconSize, iconSize);
        const qreal trackRight = right - (trailing == Trailing::Track ? iconSize + padding : 0);
        track = QRectF(leadingIcon.right() + padding, leadingIcon.top(),
                       qMax(0., trackRight - leadingIcon.right() - padding), iconSize);
    }
};

QString volumeIcon(const SystemControlSnapshot &state) {
    if (state.muted || state.volume == 0)
        return QStringLiteral("sound-muted");
    return state.volume <= 50 ? QStringLiteral("sound-low") : QStringLiteral("sound-high");
}

QString titleFor(const QString &id) {
    return QHash<QString, QString>{
        {"wifi", "Wi‑Fi"},      {"bluetooth", "蓝牙"},   {"media", "播放中"},
        {"nearby", "隔空投送"}, {"focus", "专注模式"},   {"mirror", "屏幕镜像"},
        {"keyboard", "键盘"},   {"voice", "语音备忘录"}, {"sound", "声音"},
        {"display", "显示器"},  {"battery", "电池"},     {"dark", "深色模式"},
        {"edit", "编辑控制"},   {"airplay", "自动隐藏程序坞"}, {"music", "背景音"},
        {"screenshot", "截屏"}, {"stage", "台前调度"}, {"energyMode", "能耗模式"},
        {"mute", "静音"}, {"lock", "锁定屏幕"}, {"desktop", "显示桌面"},
        {"settings", "设置"}, {"notifications", "通知中心"}, {"input", "输入法"}}
        .value(id, id);
}
QStringList defaultControls() {
    return {"wifi", "media", "bluetooth", "focus", "airplay", "dark", "screenshot", "stage", "mirror",
            "sound", "display", "battery", "energyMode", "mute", "lock", "desktop", "settings", "notifications", "input"};
}
QStringList additionalControls() { return {"mute", "lock", "desktop", "settings", "notifications", "input"}; }
QSize initialSpan(const QString &id) {
    if (id == "media") return QSize(2, 2);
    if (id == "display") return QSize(4, 1);
    if (QStringList{"wifi", "bluetooth", "focus", "sound", "battery", "energyMode"}.contains(id)) return QSize(2, 1);
    return QSize(1, 1);
}
QSize savedSpan(const QString &id) {
    const QString text = ShellPreferences::instance()->value("shell/controls/sizes").toMap().value(id).toString();
    const auto parts = text.split('x');
    if (parts.size() == 2) {
        const QSize span(parts[0].toInt(), parts[1].toInt());
        if (span.width() > 0 && span.height() > 0)
            return ControlLayout::normalizedSize(id, span);
    }
    return initialSpan(id);
}
QString categoryFor(const QString &id) {
    if (id == "media") return QStringLiteral("播放中");
    if (id == "battery" || id == "energyMode") return QStringLiteral("电池");
    if (id == "wifi" || id == "bluetooth" || id == "mirror") return QStringLiteral("连接状态");
    if (id == "sound" || id == "mute") return QStringLiteral("声音");
    if (id == "display" || id == "dark") return QStringLiteral("显示与亮度");
    if (id == "focus") return QStringLiteral("专注模式");
    if (id == "screenshot") return QStringLiteral("截屏");
    if (id == "airplay" || id == "desktop" || id == "stage") return QStringLiteral("桌面与访达");
    if (id == "lock") return QStringLiteral("锁定屏幕");
    return QStringLiteral("实用工具");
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

QStringList hiddenControls() {
    const auto *prefs = ShellPreferences::instance();
    const auto saved = prefs->value("shell/controls/hidden");
    auto hidden = saved.isValid() ? saved.toStringList() : QStringList{"battery"};
    const auto added = prefs->value("shell/controls/added").toStringList();
    for (const auto &id : additionalControls()) if (!added.contains(id)) hidden.append(id);
    if (!prefs->value("shell/controls/energyModeVisible", false).toBool())
        hidden.append("energyMode");
    hidden.removeDuplicates();
    return hidden;
}

void setControlVisible(const QString &id, bool visible) {
    auto *prefs = ShellPreferences::instance();
    if (additionalControls().contains(id)) {
        auto added = prefs->value("shell/controls/added").toStringList();
        added.removeAll(id); if (visible) added.append(id);
        prefs->setValue("shell/controls/added", added);
    }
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
    enableShapeInput();
    setDismissOnOutside(true);
    setAcceptDrops(true);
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
        if (m_available != availableControls()) { buildTiles(); updateShapes(); updateGallery(); }
        synchronizeDetailHeight();
        updateSliders();
        update();
    });
    connect(SystemMediaSession::instance(), &SystemMediaSession::changed, this, [this] {
        synchronizeDetailHeight();
        update();
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("shell/controls/")
                    || key == "shell/controls/energyModeVisible") {
                    buildTiles();
                    updateShapes();
                }
                if (key.startsWith("shell/controls/") || key == "shell/battery/showEnergyMode")
                    synchronizeDetailHeight();
                update();
            });
    m_heightAnimation.setEasingCurve(QEasingCurve::Linear);
    connect(this, &QtGlassFlowScene::framePreparing, this, [this] {
        if (m_motionFramePending)
            updateShapes();
    });
    connect(&m_heightAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& height) {
        const auto state = ControlMotion::sample(m_heightStart, m_heightInitialVelocity, m_heightTarget,
                                                  height.toReal(), m_heightResponse);
        m_heightVelocity = state.velocity;
        m_destination.setHeight(qMax(1., state.position));
        scheduleMotionFrame();
    });
    m_animation.setEasingCurve(QEasingCurve::Linear);
    connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const auto state = ControlMotion::sample(m_springStart, m_springInitialVelocity, m_springTarget,
                                                  value.toReal(), m_springResponse);
        m_springVelocity = state.velocity;
        const qreal progress = qBound(0., state.position, 1.);
        if (progress == m_progress)
            return;
        m_progress = progress;
        scheduleMotionFrame();
        setProperty("sharedElementProgress", m_progress);
        setProperty("sharedElementFrames", property("sharedElementFrames").toULongLong() + 1);
    });
    connect(&m_animation, &QVariantAnimation::finished, this, [this] {
        m_progress = m_springTarget; m_springVelocity = 0;
        finishSharedTransition();
    });
    connect(&m_heightAnimation, &QVariantAnimation::finished, this, [this] {
        m_destination.setHeight(m_heightTarget); m_heightVelocity = 0;
        updateShapes(); update();
    });
    m_gridAnimation.setEasingCurve(QEasingCurve::Linear);
    connect(&m_gridAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &seconds) {
        for (auto &tile : m_tiles) {
            const QRectF target = m_gridTargets.value(tile.id, tile.rect);
            const auto state = ControlMotion::sampleRect(m_gridSources.value(tile.id, target),
                m_gridInitialVelocities.value(tile.id), target, seconds.toReal());
            tile.rect = state.position;
            m_gridVelocities.insert(tile.id, state.velocity);
        }
        scheduleMotionFrame();
    });
    connect(&m_gridAnimation, &QVariantAnimation::finished, this, [this] {
        for (auto &tile : m_tiles) tile.rect = m_gridTargets.value(tile.id, tile.rect);
        m_gridVelocities.clear();
        updateShapes(); update();
    });
    m_editAnimation.setEasingCurve(ShellMotion::curve("out"));
    connect(&m_editAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_editProgress = value.toReal();
        scheduleMotionFrame();
    });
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
QStringList ControlCenter::availableControls() const {
    auto ids = defaultControls();
    const auto &state = m_system->snapshot();
    if (state.initialized) {
        // Temporary device loss changes the controls' enabled state, not the grid.
        // Battery and energy mode describe hardware-specific capabilities.
        if (!state.audioAvailable) ids.removeAll("mute");
        if (!state.hasBattery) ids.removeAll("battery");
        if (!state.energySaverKnown) ids.removeAll("energyMode");
    }
    return ids;
}
void ControlCenter::buildTiles() {
    if (m_building) return;
    m_building = true;
    m_gridAnimation.stop();
    QHash<QString, QRectF> previousRects;
    for (const auto &tile : m_tiles) previousRects.insert(tile.id, tile.rect);
    m_available = availableControls();
    const QStringList hidden = hiddenControls();
    QSet<QString> removed;
    for (const auto &tile : m_tiles)
        removed.insert(tile.id);
    m_tiles.clear();
    const qreal gap = ShellAppearance::number("control.tileGap");
    const qreal top = ShellAppearance::number("control.gridTop");
    const qreal tileHeight = ShellAppearance::number("control.tileHeight");
    const qreal cellWidth = (controlGeometry().canvasWidth - 2 * controlGeometry().detailInset + gap) / gridColumns - gap;
    const qreal roundSize = qMin(cellWidth, tileHeight);
    QVector<std::array<bool, gridColumns>> occupied(64, std::array<bool, gridColumns>{});
    const auto positions = ShellPreferences::instance()->value("shell/controls/positions").toMap();
    qreal bottom = top;
    for (const auto &id : controlOrder()) {
        if (hidden.contains(id) || !m_available.contains(id)) continue;
        const QSize span = savedSpan(id);
        const auto fits = [&](int x, int y) {
            if (x < 0 || y < 0 || x + span.width() > gridColumns || y + span.height() > occupied.size()) return false;
            for (int j=0;j<span.height();++j) for(int i=0;i<span.width();++i) if(occupied[y+j][x+i]) return false;
            return true;
        };
        int column=-1,row=-1;
        const auto saved = positions.value(id).toString().split(',');
        if(saved.size()==2) {
            bool validX=false,validY=false;
            const int x=saved[0].toInt(&validX),y=saved[1].toInt(&validY);
            if(validX&&validY&&fits(x,y)) {column=x;row=y;}
        }
        if(column<0) for(int y=0;y<occupied.size()&&column<0;++y) for(int x=0;x<gridColumns&&column<0;++x)
            if(fits(x,y)){column=x;row=y;}
        if(column<0) continue;
        for(int j=0;j<span.height();++j) for(int i=0;i<span.width();++i) occupied[row+j][column+i]=true;
        const bool round = span == QSize(1,1);
        const qreal offsetX=round?(cellWidth-roundSize)/2:0, offsetY=round?(tileHeight-roundSize)/2:0;
        const QRectF rect(controlGeometry().detailInset+column*(cellWidth+gap)+offsetX,top+row*(tileHeight+gap)+offsetY,
            round?roundSize:span.width()*(cellWidth+gap)-gap,round?roundSize:span.height()*(tileHeight+gap)-gap);
        bottom=qMax(bottom,rect.bottom());
        int object=m_tileObjects.value(id,-1);
        if(object<0)object=addGlassObject({},{});
        m_tileObjects.insert(id,object);
        m_tiles.append({id,titleFor(id),rect,object,QPoint(column,row),span});
        removed.remove(id);
    }
    for (const auto &id : std::as_const(removed))
        setGlassObjectVisible(m_tileObjects.value(id), false);
    QFont face=font();face.setPixelSize(qRound(ShellAppearance::number("control.editorTextSize")));face.setWeight(QFont::DemiBold);
    const QFontMetricsF metrics(face);
    const qreal padding=ShellAppearance::number("control.editorPadding");
    const qreal width=metrics.horizontalAdvance(QStringLiteral("编辑控制"))+2*padding;
    const qreal height=qMax(metrics.height()+4*controlGeometry().referenceUnit,24*controlGeometry().referenceUnit);
    const qreal editorGap=m_tiles.isEmpty()?0:ShellAppearance::number("control.editorGap");
    m_editorRect=QRectF((controlGeometry().canvasWidth-width)/2,bottom+editorGap,width,height);
    m_rootHeight=m_editorRect.bottom()+padding;
    if(!m_detail.isEmpty()){updateDetailSource();}
    if(isVisible()){const QRect area=anchoredGeometry();setFixedSize(area.size());move(area.topLeft());}
    auto *preferences = ShellPreferences::instance();
    auto sizes = preferences->value("shell/controls/sizes").toMap();
    bool migrated = false;
    for (const auto &id : defaultControls()) {
        if (!sizes.contains(id)) continue;
        const auto normalized = savedSpan(id);
        const QString value = QStringLiteral("%1x%2").arg(normalized.width()).arg(normalized.height());
        if (sizes.value(id).toString() != value) { sizes.insert(id, value); migrated = true; }
    }
    if (migrated) preferences->setValue("shell/controls/sizes", sizes);
    m_building=false;
    m_gridSources = previousRects; m_gridTargets.clear();
    m_gridInitialVelocities = m_gridVelocities;
    bool moving = false;
    qreal seconds = 0;
    for (const auto &tile : m_tiles) {
        m_gridTargets.insert(tile.id, tile.rect);
        if (!previousRects.contains(tile.id)) continue;
        const auto source = previousRects.value(tile.id), velocity = m_gridInitialVelocities.value(tile.id);
        moving |= source != tile.rect || velocity != QRectF();
        seconds = qMax(seconds, ControlMotion::settlingSecondsRect(source, velocity, tile.rect));
    }
    if (moving && m_editing && isVisible()) {
        for (auto &tile : m_tiles) tile.rect = previousRects.value(tile.id, tile.rect);
        m_gridAnimation.setDuration(qMax(1, qRound(seconds * 1000)));
        m_gridAnimation.setStartValue(0.); m_gridAnimation.setEndValue(seconds); m_gridAnimation.start();
    } else m_gridVelocities.clear();
    setProperty("controlTileCount",m_tiles.size());
}

QRect ControlCenter::anchoredGeometry() {
    auto *target = m_targetScreen ? m_targetScreen.data() : QGuiApplication::primaryScreen();
    if (!target)
        return geometry();

    const int gap = qRound(ShellAppearance::number("control.anchorGap"));
    const int margin = qRound(ShellAppearance::number("control.screenMargin"));
    const QRect area = target->availableGeometry();
    const int idealTop = m_anchor.isEmpty() ? target->geometry().top() + MenuBarWindow::preferredHeight() + gap
                                           : m_anchor.bottom() + 1 + gap;
    const int top = qBound(area.top(), idealTop, area.bottom());
    const int availableHeight = qMax(1, area.bottom() + 1 - top - margin);
    const int availableWidth = qMax(1, area.width() - 2 * margin);

    const qreal preferredScale = ShellAppearance::number("control.preferredWidth") / controlGeometry().canvasWidth
        * ShellPreferences::instance()->scale(ShellPreferences::controlCenterScaleKey);
    const DetailMetrics metrics{font()};
    const qreal minimumCanvasHeight = metrics.slider().bottom() + metrics.headerHeight() + 4 * metrics.padding;
    m_scale = qMin(preferredScale, qMin(availableHeight / qMax(minimumCanvasHeight, m_rootHeight),
                                        availableWidth / controlGeometry().canvasWidth));
    const qreal limit = qMin(availableHeight / m_scale - controlGeometry().detailTop - controlGeometry().detailInset, controlGeometry().fullDetailHeight);
    if (!qFuzzyCompare(m_detailHeightLimit, limit)) {
        m_detailHeightLimit = limit;
        if (!m_detail.isEmpty() && !m_destination.isEmpty()) {
            m_heightAnimation.stop();
            m_heightVelocity = 0;
            m_destination.setHeight(detailHeight(m_detail));
        }
    }
    const qreal canvasHeight = qMax(m_rootHeight, controlGeometry().detailTop + limit + controlGeometry().detailInset);
    const QSize size(qMax(1, qRound(controlGeometry().canvasWidth * m_scale)),
                     qMax(1, qRound(canvasHeight * m_scale)));
    const int maxX = area.right() + 1 - margin - size.width();
    const int directX = m_anchor.right() + 1 - size.width() + qRound(controlGeometry().detailInset * m_scale);
    const int x = m_anchorItem.isEmpty() || m_anchor.isEmpty()
        ? maxX : qBound(area.left() + margin, directX, maxX);
    return QRect(QPoint(x, top), size);
}
void ControlCenter::updateAnchorFromBar() {
    m_anchor = m_bar->anchorFor(m_anchorItem.isEmpty() ? QStringLiteral("control") : m_anchorItem);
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
bool ControlCenter::hasPopupFocus() const {
    return isActiveWindow() || (m_editing && m_gallery && (m_gallery->isActiveWindow() || m_gallery->isDragging()));
}
bool ControlCenter::detailTransitionRunning() const {
    return !m_detail.isEmpty() && m_animation.state() != QAbstractAnimation::Stopped;
}
QRegion ControlCenter::popupInkFootprint() const {
    QRegion footprint;
    if (detailTransitionRunning()) {
        for (const auto &tile : m_tiles)
            footprint |= QRectF(tile.rect.topLeft() * m_scale, tile.rect.size() * m_scale).toAlignedRect();
    }
    return footprint;
}
bool ControlCenter::isOutsidePressExempt(const QPoint &point) const {
    return (m_gallery && m_gallery->isVisible() && m_gallery->geometry().contains(point)) ||
           (m_bar && m_bar->opensControlAt(point));
}
void ControlCenter::open(const QString &control, const QRect &anchor, QScreen *target) {
    const bool opening = !isVisible();
    const QString requestedAnchor = control == "control" ? QString() : control;
    const bool reversing = !opening && m_dismissing && m_anchorItem == requestedAnchor;
    const bool switchingDetail = !opening && !m_dismissing && control != "control";
    m_dismissing = false;
    m_anchorItem = requestedAnchor;
    if (m_bar) {
        m_bar->setControlPanelOpen(true, control);
        m_anchor = m_bar->anchorFor(control);
        m_targetScreen = m_bar->targetScreen();
    } else {
        m_anchor = anchor;
        m_targetScreen = target;
    }
    if (reversing) {
        present(anchoredGeometry(), false);
        if (!m_detail.isEmpty() && m_progress != m_springTarget)
            animateDetail(m_springTarget);
        updateShapes();
        synchronizeDetailHeight();
        animateVisibility(true);
        return;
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
    m_detail = control == "control" || !availableControls().contains(control) ? QString() : control;
    m_otherWifiExpanded = false;
    m_progress = m_detail.isEmpty() ? 0 : 1;
    m_springTarget = m_progress; m_springVelocity = m_heightVelocity = 0;
    m_detailScroll = 0;
    m_hits.clear();
    m_hover = m_keyboard = -1;
    if (!m_detail.isEmpty())
        m_destination = QRectF(controlGeometry().detailPanelInset, controlGeometry().detailTop, controlGeometry().detailPanelWidth, detailHeight(m_detail));
    buildTiles();
    const QRect geometry = anchoredGeometry();
    if (opening)
        setWindowOpacity(0);
    present(geometry, opening);
    m_system->setDetailsVisible(true, m_detail,
        m_targetScreen ? m_targetScreen->name() : QStringLiteral(""));
    finishSharedTransition();
    animateVisibility(true);
    if (control == "edit") startEditing();
}
void ControlCenter::dismiss() {
    if (!isVisible() || m_dismissing)
        return;
    finishEditing();
    m_dismissing = true;
    m_animation.stop();
    m_heightAnimation.stop();
    m_hits.clear();
    m_volume->hide();
    m_brightness->hide();
    update();
    animateVisibility(false);
}
void ControlCenter::animateVisibility(bool show) {
    const qreal start = windowOpacity();
    const qreal end = show ? 1. : 0.;
    const int duration = ShellMotion::duration(show ? "motion.controlShowMs" : "motion.controlHideMs",
                                               qAbs(end - start));
    m_visibilityAnimation.begin(this, end, duration,
        ShellMotion::curve(show ? "controlShow" : "controlHide"));
}
qreal ControlCenter::detailHeight(const QString &id) {
    if (id == "edit") return m_rootHeight;
    return qMin(m_detailHeightLimit, layoutDetail(nullptr, id));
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
    if (id == "edit") { startEditing(); return; }
    if (!availableControls().contains(id)) return;
    if (m_gridAnimation.state() == QAbstractAnimation::Running) m_gridAnimation.setCurrentTime(m_gridAnimation.duration());
    if (m_dismissing || (m_detail == id && m_progress >= 1 &&
                        m_animation.state() == QAbstractAnimation::Stopped))
        return;
    if (m_detail != id) {
        const bool retargeting = detailTransitionRunning() && m_progress > 0 && m_progress < .999;
        const QRectF previousShape = m_current;
        m_sharedShapeRetargetProgress = 0.;
        m_animation.stop();
        m_heightAnimation.stop();
        m_heightVelocity = 0;
        if (!retargeting)
            m_springVelocity = 0;
        const bool replacingDetail = !m_detail.isEmpty() && m_progress >= .999;
        if (replacingDetail) m_progress = 1;
        m_detail = id;
        m_detailScroll = 0;
        m_otherWifiExpanded = false;
        updateDetailSource();
        const qreal height = replacingDetail ? previousShape.height() : detailHeight(id);
        m_destination = QRectF(controlGeometry().detailPanelInset, controlGeometry().detailTop,
                               controlGeometry().detailPanelWidth, height);
        if (retargeting) {
            sampleSharedShape();
            m_sharedShapeOffset = QRectF(previousShape.topLeft() - m_current.topLeft(),
                                         previousShape.size() - m_current.size());
            m_sharedShapeRetargetProgress = m_progress;
            m_current = previousShape;
        }
    }
    m_system->setDetailsVisible(true, id);
    setProperty("controlDetail", m_detail);
    animateDetail(1);
    synchronizeDetailHeight();
}
void ControlCenter::back() {
    if (m_editing) { finishEditing(); return; }
    if (m_detail.isEmpty() || m_dismissing)
        return;
    m_heightAnimation.stop();
    m_heightVelocity = 0;
    m_system->setDetailsVisible(true);
    animateDetail(0);
}
void ControlCenter::animateDetail(qreal end) {
    if (m_animation.state() == QAbstractAnimation::Running && m_springTarget == end) return;
    m_animation.stop();
    if (end > 0 && m_progress == 0)
        m_rootTransitionHits = m_hits;
    m_hits.clear(); m_hover = m_keyboard = -1;
    const char *metric = end > m_progress ? "motion.controlExpandMs" : "motion.controlReturnMs";
    const qreal timingScale = ShellAppearance::number(metric) / (end > m_progress ? 270. : 230.);
    m_springResponse = ControlMotion::detailResponse * qMax(.01, timingScale);
    m_springStart = m_progress;
    m_springInitialVelocity = m_springVelocity;
    m_springTarget = end;
    if (qFuzzyCompare(m_springStart, end) || timingScale <= 0) {
        m_progress = end; m_springVelocity = 0; finishSharedTransition(); return;
    }
    const qreal seconds = ControlMotion::settlingSeconds(m_springStart, m_springInitialVelocity, end, m_springResponse);
    m_volume->hide(); m_brightness->hide();
    {
        const QSignalBlocker blocker(&m_animation);
        m_animation.setDuration(qMax(1, qRound(seconds * 1000)));
        m_animation.setStartValue(0.); m_animation.setEndValue(seconds); m_animation.setCurrentTime(0);
    }
    m_animation.start();
    synchronizeInputRegion();
}
void ControlCenter::finishSharedTransition() {
    m_sharedShapeRetargetProgress = 0.;
    if (m_progress <= .001) {
        m_detail.clear();
        if (m_bar && !m_anchorItem.isEmpty()) {
            m_anchorItem.clear();
            m_bar->setControlPanelOpen(true);
            updateAnchorFromBar();
        }
    }
    setProperty("sharedElementProgress", m_progress);
    setProperty("controlDetail", m_detail);
    setDesktopCaptureEnabled(true);
    updateShapes();
    synchronizeDetailHeight();
    update();
    if (m_detail.isEmpty())
        m_rootTransitionHits.clear();
}
void ControlCenter::synchronizeDetailHeight() {
    if (!isVisible() || m_dismissing || m_detail.isEmpty()
        || (m_animation.state() == QAbstractAnimation::Running && m_springTarget == 0))
        return;
    const qreal target = detailHeight(m_detail);
    if (m_heightAnimation.state() == QAbstractAnimation::Running && qFuzzyCompare(m_heightTarget, target)) return;
    if (qFuzzyCompare(m_destination.height(), target)) { m_heightAnimation.stop(); m_heightVelocity = 0; return; }
    m_heightStart = m_destination.height();
    m_heightInitialVelocity = m_heightVelocity; m_heightTarget = target;
    const qreal timingScale = ShellAppearance::number("motion.controlHeightMs") / 160.;
    m_heightResponse = ControlMotion::detailResponse * qMax(.01, timingScale);
    m_heightAnimation.stop();
    if (timingScale <= 0) {
        m_destination.setHeight(target); m_heightVelocity = 0; updateShapes(); return;
    }
    const qreal seconds = ControlMotion::settlingSeconds(m_heightStart, m_heightInitialVelocity, target, m_heightResponse);
    {
        const QSignalBlocker blocker(&m_heightAnimation);
        m_heightAnimation.setDuration(qMax(1, qRound(seconds * 1000)));
        m_heightAnimation.setStartValue(0.); m_heightAnimation.setEndValue(seconds); m_heightAnimation.setCurrentTime(0);
    }
    m_heightAnimation.start();
}
void ControlCenter::sampleSharedShape() {
    if (m_detail.isEmpty()) {
        m_current = editorButtonRect();
        return;
    }
    m_current = QRectF(m_source.topLeft() + (m_destination.topLeft() - m_source.topLeft()) * m_progress,
                       m_source.size() + (m_destination.size() - m_source.size()) * m_progress);
    const qreal anchor = m_sharedShapeRetargetProgress;
    if (anchor > 0.) {
        // Preserve the presented rectangle at the switch, then let both endpoints settle in their own geometry.
        const qreal blend = m_progress < anchor ? m_progress / anchor : (1. - m_progress) / (1. - anchor);
        const qreal weight = blend * blend * (3. - 2. * blend);
        m_current = QRectF(m_current.topLeft() + m_sharedShapeOffset.topLeft() * weight,
                           m_current.size() + m_sharedShapeOffset.size() * weight);
    }
}

void ControlCenter::scheduleMotionFrame() {
    sampleSharedShape();
    if (m_motionFramePending)
        return;
    m_motionFramePending = true;
    update();
}

void ControlCenter::updateShapes() {
    m_motionFramePending = false;
    const bool expanded = !m_detail.isEmpty();
    // Editing leaves only the live tiles and their handles, as in the native gallery.
    setControlCenterCompositionEnabled(true);
    setGlassObjectContinuousCorners(0, true);
    setGlassObjectVisible(0, expanded || m_editProgress < 1);
    setGlassObjectOpacity(0, expanded ? 1.f : float(1 - m_editProgress));
    setTopmostGlassObject(expanded ? 0 : -1);
    for (const auto &t : m_tiles) {
        setGlassObjectVisible(t.object, !expanded || (t.id != m_detail && m_progress < 1));
        setGlassObjectOpacity(t.object, expanded ? float(1-m_progress) : 1.f);
        setGlassObjectContinuousCorners(t.object, true);
        setGlassObjectGeometry(t.object, t.rect.topLeft() * m_scale, t.rect.size() * m_scale);
        setGlassObjectCornerRadius(t.object, float(qMin(t.rect.width(), ShellAppearance::number("control.tileHeight")) * m_scale / 2));
    }
    sampleSharedShape();
    setGlassObjectGeometry(0, m_current.topLeft() * m_scale, m_current.size() * m_scale);
    const qreal radius = expanded
        ? m_sourceRadius + (controlGeometry().detailRadius - m_sourceRadius) * m_progress
        : m_current.height() / 2;
    setGlassObjectCornerRadius(0, float(radius * m_scale));
    // The shared-element foreground draws these controls until the native sliders return.
    if (m_animation.state() != QAbstractAnimation::Running)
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
    const auto volumeWrite = m_system->pendingSliderValue(SystemControls::Command::Volume);
    const auto brightnessWrite = m_system->pendingSliderValue(SystemControls::Command::Brightness, state.brightnessId);
    synchronize(m_volume, state.audioAvailable, volumeWrite.isValid() ? volumeWrite.toInt() : state.muted ? 0 : state.volume);
    synchronize(m_brightness, state.brightnessAvailable, brightnessWrite.isValid() ? brightnessWrite.toInt() : state.brightness);
    QRectF volume, brightness;
    if (m_detail.isEmpty()) {
        for (const auto &t : m_tiles)
            if (t.id == "sound" && t.rect.width() >= 100)
                volume = CompactSliderLayout(t.rect, font(), CompactSliderLayout::Trailing::Title).track;
            else if (t.id == "display" && t.rect.width() >= 100)
                brightness = CompactSliderLayout(t.rect, font(), CompactSliderLayout::Trailing::Track).track;
    } else if (m_progress > .999) {
        if (m_detail == "sound")
            volume = DetailMetrics{font()}.slider("sound");
        if (m_detail == "display")
            brightness = DetailMetrics{font()}.slider("display");
    }
    auto position = [&](QSlider *slider, QRectF rect) {
        slider->setAttribute(Qt::WA_TransparentForMouseEvents, m_editing);
        if (!rect.isEmpty()) {
            setControlSliderAppearance(slider, m_detail.isEmpty());
            const QRect bounds((rect.topLeft() * m_scale).toPoint(), (rect.size() * m_scale).toSize());
            if (slider->geometry() != bounds)
                slider->setGeometry(bounds);
        }
        slider->setVisible(isVisible() && !m_dismissing && !rect.isEmpty() &&
                           m_animation.state() != QAbstractAnimation::Running);
    };
    position(m_volume, volume);
    position(m_brightness, brightness);
}
void ControlCenter::paintTile(QPainter &p, const Tile &tile, bool preview) {
    const auto &state = m_system->snapshot();
    const QRectF r = tile.rect;
    const QString id = tile.id;
    const bool active = (id == "wifi" && state.wifiOn) || (id == "bluetooth" && state.bluetoothOn) ||
        (id == "focus" && ShellPreferences::instance()->value("shell/focus").toBool()) ||
        (id == "dark" && ShellPreferences::instance()->dark()) ||
        (id == "energyMode" && state.energySaverActive) || (id == "mute" && state.muted) ||
        (id == "airplay" && ShellPreferences::instance()->value("shell/dock/autoHide").toBool()) ||
        (id == "stage" && ShellPreferences::instance()->value("shell/stage/enabled").toBool());
    const QColor glyphInk = active
        ? (id == "wifi" || id == "bluetooth" || id == "focus"
            ? ShellPreferences::instance()->accent() : QColor(18, 23, 28)) : ink();
    if (r.width() < 100) {
        if (active) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(248, 253, 255));
            p.drawEllipse(r);
        }
        const qreal iconInset = r.height() * .26;
        glyph(p, r.adjusted(iconInset, iconInset, -iconInset, -iconInset),
              id == "airplay" && active ? QStringLiteral("dock-hide") : id == "sound" ? volumeIcon(state)
                : id == "display" ? QStringLiteral("sun-max") : id,
              glyphInk);
        return;
    }
    if (id == "sound" || id == "display" || id == "keyboard") {
        using Trailing = CompactSliderLayout::Trailing;
        const CompactSliderLayout layout(r, font(), id == "display" ? Trailing::Track
                                                     : id == "sound" ? Trailing::Title : Trailing::None);
        if (preview) {
            const qreal value = qBound(0, id == "sound" ? state.volume : state.brightness, 100) / 100.;
            const QRectF track(layout.track.left(), layout.track.center().y()-2, layout.track.width(), 4);
            p.setPen(Qt::NoPen);p.setBrush(QColor(195,222,233,50));p.drawRoundedRect(track,2,2);
            QRectF fill=track;fill.setWidth(track.width()*value);
            p.setBrush(QColor(248,253,255));p.drawRoundedRect(fill,qMin(2.,fill.width()/2),qMin(2.,fill.width()/2));
        }
        label(p, layout.title, tile.title, 14, true);
        const QString icon = id == "sound" ? volumeIcon(state)
            : id == "display" ? QStringLiteral("sun-min") : QStringLiteral("keyboard-light");
        glyph(p, layout.leadingIcon, icon, id == "keyboard" ? mutedInk() : ink());
        if (id == "display") {
            glyph(p, layout.trailingIcon, "sun-max");
        } else if (id == "sound") {
            glyph(p, layout.trailingIcon, "airplay-audio");
            if (m_detail.isEmpty() && m_progress == 0 && !m_editing) {
                const qreal hitPadding = layout.leadingIcon.width() / 4;
                addHit(layout.leadingIcon.adjusted(-hitPadding, -hitPadding, hitPadding, hitPadding),
                       "muteSound", state.muted ? QStringLiteral("取消静音") : QStringLiteral("静音"),
                       [this] { m_system->request(SystemControls::Command::Mute, !m_system->snapshot().muted); },
                       state.audioAvailable);
            }
        } else {
            const qreal thickness = qMax(2., layout.track.height() * .18);
            QRectF track(layout.track.left(), layout.track.center().y() - thickness / 2,
                         layout.track.width(), thickness);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(195, 222, 233, 50));
            p.drawRoundedRect(track, thickness / 2, thickness / 2);
        }
        return;
    }
    if (id == "media") {
        const auto &media = SystemMediaSession::instance()->snapshot();
        if (r.width() > r.height() * 1.35) {
            const qreal pad = r.height() * .16;
            const qreal artSize = r.height() - 2 * pad;
            const QRectF art(r.left() + pad, r.top() + pad, artSize, artSize);
            if (!media.artwork.isNull()) p.drawImage(art, media.artwork); else glyph(p, art.adjusted(8,8,-8,-8), "media");
            const qreal button = qMin(30., r.height() * .4);
            const QRectF play(r.right() - pad - button, r.center().y() - button/2, button, button);
            const qreal left = art.right() + pad;
            const qreal width = qMax(0., play.left() - left - pad/2);
            QFont face=font();face.setPixelSize(14);
            const QFontMetricsF metrics(face);
            label(p,QRectF(left,r.center().y()-metrics.height(),width,metrics.height()),
                  metrics.elidedText(media.available?media.title:QStringLiteral("无播放内容"),Qt::ElideRight,width),14,true);
            label(p,QRectF(left,r.center().y(),width,metrics.height()),metrics.elidedText(media.artist,Qt::ElideRight,width),12,false,mutedInk());
            glyph(p,play,media.playing?"media-pause":"media-play",media.canToggle?ink():mutedInk());
            if(m_progress==0&&!m_editing)addHit(play,"mediaToggle",QStringLiteral("播放或暂停"),[]{SystemMediaSession::instance()->sendCommand(SystemMediaSession::Command::TogglePlayback);},media.canToggle);
            return;
        }
        const qreal inset = r.width() * .095;
        const qreal artSize = qMin(r.width() * .29, r.height() * .32);
        const QRectF art(r.left() + inset, r.top() + inset, artSize, artSize);
        if (!media.artwork.isNull()) {
            p.save();
            QPainterPath clip;
            clip.addRoundedRect(art, artSize * .25, artSize * .25);
            p.setClipPath(clip, Qt::IntersectClip);
            p.drawImage(art, media.artwork);
            p.restore();
        } else {
            glyph(p, art, "music", mutedInk());
        }
        const auto caption = [&](qreal top, const QString &text, int size, bool bold, const QColor &color) {
            QFont face = font();
            face.setPixelSize(size);
            face.setWeight(bold ? QFont::DemiBold : QFont::Normal);
            const QFontMetricsF metrics(face);
            const qreal width = qMax(0., r.width() - 2 * inset);
            label(p, QRectF(art.left(), top, width, metrics.height()),
                  metrics.elidedText(text, Qt::ElideRight, width), size, bold, color);
            return top + metrics.height();
        };
        const qreal subtitleY = caption(art.bottom() + inset * .65,
            media.available ? media.title : QStringLiteral("无播放内容"), 14, true, ink());
        const qreal captionBottom = caption(subtitleY, media.artist, 12, false, mutedInk());
        const qreal buttonSize = qMin(r.width() * .20, qMax(0., r.bottom() - captionBottom - inset / 2));
        const qreal buttonY = r.bottom() - inset / 2 - buttonSize;
        const QRectF prev(r.left() + inset, buttonY, buttonSize, buttonSize),
            play(r.center().x() - buttonSize / 2, buttonY, buttonSize, buttonSize),
            next(r.right() - inset - buttonSize, buttonY, buttonSize, buttonSize);
        glyph(p, prev, "media-prev", media.canPrevious ? ink() : mutedInk());
        glyph(p, play, media.playing ? "media-pause" : "media-play", media.canToggle ? ink() : mutedInk());
        glyph(p, next, "media-next", media.canNext ? ink() : mutedInk());
        if (m_progress == 0 && !m_editing) {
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
    const qreal cellHeight = ShellAppearance::number("control.tileHeight");
    const bool square = r.height() > cellHeight * 1.4;
    const qreal diameter = qMin(r.height(), cellHeight) * .55;
    const qreal inset = qMin(r.height(), cellHeight) * .21;
    const QRectF circle(r.left() + inset, square ? r.top() + inset : r.center().y() - diameter / 2, diameter, diameter);
    if (id != "voice") {
        p.setPen(Qt::NoPen);
        p.setBrush(active ? QColor(248, 253, 255) : QColor(235, 248, 255, 34));
        p.drawEllipse(circle);
    }
    const qreal iconInset = diameter * (id == "voice" ? .1 : .19);
    const QRectF icon = circle.adjusted(iconInset, iconInset, -iconInset, -iconInset);
    if (id == "battery")
        batteryGlyph(p, icon, state.hasBattery ? state.battery : -1);
    else
        glyph(p, icon, id == "airplay" && active ? QStringLiteral("dock-hide") : id, glyphInk);
    QString status;
    if (id == "wifi")
        status = state.wifiStatus();
    else if (id == "bluetooth")
        status = state.bluetoothAvailable
                     ? (state.bluetoothOn ? QStringLiteral("打开") : QStringLiteral("关闭"))
                     : QStringLiteral("不可用");
    else if (id == "focus" && active)
        status = QStringLiteral("勿扰模式");
    else if (id == "battery") {
        status = state.batteryPercentage();
        if (status.isEmpty())
            status = state.batteryPresenceKnown && !state.hasBattery
                ? QStringLiteral("无电池") : QStringLiteral("电量未知");
    } else if (id == "energyMode")
        status = energyModeStatus(state);
    else if (id == "nearby")
        status = QStringLiteral("不可用");
    const qreal textLeft = square ? r.left() + inset : circle.right() + inset * .67;
    const qreal textWidth = qMax(0., r.right() - (square ? inset : inset * .67) - textLeft);
    if (textWidth <= 0)
        return;
    const int titleSize = qRound(ShellAppearance::number("control.tileTitleFont"));
    const int captionSize = qRound(ShellAppearance::number("control.tileCaptionFont"));
    QFont titleFont = font();
    titleFont.setPixelSize(titleSize);
    titleFont.setWeight(QFont::DemiBold);
    const QFontMetricsF titleMetrics(titleFont);
    QFont captionFont = font();
    captionFont.setPixelSize(captionSize);
    captionFont.setWeight(QFont::Normal);
    const QFontMetricsF captionMetrics(captionFont);
    QStringList captions;
    if (!status.isEmpty()) {
        if (id == "wifi" && captionMetrics.horizontalAdvance(status) > textWidth) {
            QTextLayout layout(status, captionFont);
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            layout.setTextOption(option);
            layout.beginLayout();
            auto line = layout.createLine();
            if (line.isValid()) {
                line.setLineWidth(textWidth);
                const int length = line.textLength();
                captions << status.left(length).trimmed();
                status = status.mid(length).trimmed();
            }
            layout.endLayout();
        }
        if (!status.isEmpty())
            captions << captionMetrics.elidedText(status, Qt::ElideRight, textWidth);
    }
    const qreal captionStride = captionMetrics.lineSpacing();
    const qreal textHeight = titleMetrics.height() + captions.size() * captionStride;
    const qreal top = square ? qMax(circle.bottom(), r.bottom() - inset - textHeight)
                             : r.center().y() - textHeight / 2;
    const QRectF titleRect(textLeft, top, textWidth, titleMetrics.height());
    label(p, titleRect, titleMetrics.elidedText(tile.title, Qt::ElideRight, textWidth), titleSize, true);
    for (qsizetype line = 0; line < captions.size(); ++line)
        label(p, QRectF(textLeft, titleRect.bottom() + line * captionStride, textWidth, captionStride),
              captions.at(line), captionSize, false, mutedInk());
}
void ControlCenter::paintTransitionTile(QPainter &p, const Tile &tile) {
    paintTile(p, tile);
    if ((tile.id != "sound" && tile.id != "display") || tile.rect.width() < 100) return;
    const CompactSliderLayout layout(tile.rect, font(), tile.id == "sound"
        ? CompactSliderLayout::Trailing::Title : CompactSliderLayout::Trailing::Track);
    paintTransitionSlider(p, tile.id == "sound" ? m_volume : m_brightness, layout.track, true);
}
void ControlCenter::paintTransitionSlider(QPainter &p, QSlider *slider, const QRectF &rect, bool compact) {
    p.save(); p.scale(1/m_scale, 1/m_scale);
    static_cast<ControlCenterSlider *>(slider)->paintIdentity(p,
        QRect((rect.topLeft()*m_scale).toPoint(), (rect.size()*m_scale).toSize()), compact);
    p.restore();
}
void ControlCenter::paintOverlay(QPainter &p) {
    p.save();
    p.scale(m_scale, m_scale);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    m_paintHoverId = m_hits.value(m_hover).id;
    m_paintFocusId = m_hits.value(m_keyboard).id;
    m_hits.clear();
    if (m_detail.isEmpty()) {
        for (const auto &t : m_tiles) {
            if (!m_editing) addHit(t.rect, "detail:" + t.id, t.title, [this, id = t.id] { activateControl(id); });
            if (m_dismissing)
                paintTransitionTile(p, t);
            else
                paintTile(p, t);
            if (!m_editing && (t.id == "wifi" || t.id == "bluetooth" || t.id == "focus" || t.id == "dark"))
                addHit(QRectF(t.rect.x() + 10, t.rect.y() + 9, 51, 50), "toggle:" + t.id, t.title,
                       [this, id = t.id] { requestToggle(id); });
        }
        if (m_editProgress > 0 || m_editing) {
            p.save();
            p.setOpacity(m_editProgress);
            paintEditorHandles(p);
            p.restore();
        }
        if (m_editProgress < 1) {
            const QRectF edit = editorButtonRect();
            p.save();
            p.setOpacity(1 - m_editProgress);
            label(p, edit, QStringLiteral("编辑控制"),
                          qRound(ShellAppearance::number("control.editorTextSize")),
                          true, mutedInk(), Qt::AlignCenter);
            p.restore();
            if (!m_editing)
                addHit(edit, "editControls", QStringLiteral("编辑控制"), [this] { openDetail("edit"); });
        }
    } else {
        QPainterPath sharedClip;
        const qreal radius = m_sourceRadius + (controlGeometry().detailRadius - m_sourceRadius) * m_progress;
        sharedClip.addRoundedRect(m_current, radius, radius);
        if (m_progress < 1) {
            p.save();
            QPainterPath rootClip;
            rootClip.addRect(QRectF(0, 0, width() / m_scale, height() / m_scale));
            rootClip.addPath(sharedClip);
            p.setClipPath(rootClip, Qt::IntersectClip);
            p.setOpacity(1 - m_progress);
            for (const auto &tile : m_tiles) {
                if (tile.id == m_detail) continue;
                // Identity foreground only. Its glass is drawn once by the live GL object.
                paintTransitionTile(p, tile);
            }
            if (m_source != editorButtonRect())
                button(p, editorButtonRect(), QStringLiteral("编辑控制"));
            p.restore();
        }
        p.save();
        p.setClipPath(sharedClip, Qt::IntersectClip);
        p.setOpacity(m_progress);
        paintDetail(p);
        if (m_detail == "sound" || m_detail == "display") {
            auto *slider = m_detail == "sound" ? m_volume : m_brightness;
            if (!slider->isVisible())
                paintTransitionSlider(p, slider, DetailMetrics{font()}.slider(m_detail), false);
        }
        p.restore();
        if (m_progress < 1) {
            p.save();
            p.setClipPath(sharedClip, Qt::IntersectClip);
            p.setOpacity(1 - m_progress);
            p.translate(m_current.topLeft() - m_source.topLeft());
            if (m_source == editorButtonRect())
                label(p, m_source, QStringLiteral("编辑控制"),
                      qRound(ShellAppearance::number("control.editorTextSize")),
                      true, mutedInk(), Qt::AlignCenter);
            for (const auto &t : m_tiles)
                if (t.id == m_detail)
                    paintTransitionTile(p, t);
            p.restore();
        }
    }
    if (m_dismissing || (m_animation.state() != QAbstractAnimation::Stopped && (m_progress < .85 || m_springTarget == 0)))
        m_hits.clear();
    if (!m_detail.isEmpty()) {
        for (auto &hit : m_hits)
            hit.rect = hit.rect.intersected(m_current);
        m_hits.removeIf([](const auto &hit) { return hit.rect.isEmpty(); });
    }
    m_keyboard = -1;
    for (int i = 0; i < m_hits.size(); ++i) {
        if (!m_paintFocusId.isEmpty() && m_hits.at(i).id == m_paintFocusId) {
            m_keyboard = i;
            break;
        }
    }
    if (m_scale != 1)
        for (auto &hit : m_hits) {
            hit.rect = QRectF(hit.rect.topLeft() * m_scale, hit.rect.size() * m_scale);
        }
    m_hover = underMouse() ? hitAt(mapFromGlobal(QCursor::pos())) : -1;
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
    layoutDetail(&p, m_detail);
}

qreal ControlCenter::layoutDetail(QPainter *p, const QString &id) {
    const auto &state = m_system->snapshot();
    const DetailMetrics metrics{font()};
    const qreal u = metrics.unit;
    const QRectF body = metrics.body();
    const int textSize = metrics.textSize();
    const bool radio = id == "wifi" || id == "bluetooth" || id == "nearby";
    const bool slider = id == "sound" || id == "display" || id == "keyboard";
    const bool media = id == "media";
    const QString settingsId = id == "mirror" ? QStringLiteral("display") : id;
    const bool hasSettings = id == "wifi" || id == "bluetooth" || slider || id == "battery" || id == "focus" || id == "mirror";
    const QString settingsTitle = id == "keyboard" ? QStringLiteral("键盘设置…")
        : settingsId == "display" ? QStringLiteral("显示器设置…")
        : titleFor(settingsId) + QStringLiteral("设置…");
    const qreal footerHeight = !hasSettings ? 0 : id == "display" ? 46 * u
        : id == "mirror" ? 29 * u : id == "sound" ? 37.5 * u
        : id == "keyboard" ? 38 * u : 40 * u;
    qreal contentTop = metrics.panel.top() + (id == "display" ? 74 : id == "sound" ? 72
                                            : id == "keyboard" ? 64 : 48) * u;
    if (id == "battery") contentTop = metrics.panel.top() + 39.5 * u;
    if (media) contentTop = metrics.panel.top() + 14 * u;
    if (id == "nearby") contentTop = metrics.panel.top() + metrics.headerHeight() + 20 * u;
    const qreal contentBottom = qMax(contentTop, m_destination.bottom() - footerHeight);
    const QRectF viewport(body.left() - 5 * u, contentTop, body.width() + 10 * u, contentBottom - contentTop);
    qreal y = contentTop;
    const auto line = [&](qreal top) {
        if (!p) return;
        QColor color = mutedInk(); color.setAlpha(55);
        p->setPen(QPen(color, .5 * u));
        p->drawLine(QPointF(body.left(), top), QPointF(body.right(), top));
    };
    const auto registerHit = [&](const QRectF &rect, const QString &key, const QString &name,
                                 std::function<void()> action, bool enabled = true) {
        if (!p || !action || m_progress <= .85 || m_dismissing) return;
        const QRectF hit = rect.intersected(viewport);
        if (!hit.isEmpty()) addHit(hit, key, name, std::move(action), enabled);
    };
    const auto hovered = [&](const QString &key) {
        return !key.isEmpty() && (m_paintHoverId == key || m_paintFocusId == key);
    };
    const auto hoverRow = [&](const QRectF &rect, const QString &key) {
        if (!p || !hovered(key)) return;
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(235, 248, 255, 23));
        p->drawRoundedRect(rect.adjusted(-5 * u, 0, 5 * u, 0), 10 * u, 10 * u);
    };
    const auto textRow = [&](const QString &text, const QString &key = {},
                              std::function<void()> action = {}, bool secondary = false,
                              const QString &trailing = {}, bool enabled = true) {
        const qreal right = trailing.isEmpty() ? 0 : 20 * u;
        const qreal height = qMax(22 * u, metrics.textHeight(text, textSize, body.width() - right) + 4 * u);
        const QRectF rect(body.left(), y - m_detailScroll, body.width(), height);
        y += height;
        if (p && rect.intersects(viewport)) {
            hoverRow(rect, key);
            label(*p, rect.adjusted(0, 0, -right, 0), text, textSize, false,
                  secondary || !enabled ? mutedInk() : ink(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap);
            if (!trailing.isEmpty())
                glyph(*p, QRectF(rect.right() - 14 * u, rect.center().y() - 7 * u, 14 * u, 14 * u), trailing, mutedInk());
        }
        registerHit(rect, key.isEmpty() ? text : key, text, std::move(action), enabled);
    };
    const auto section = [&](const QString &text) {
        const qreal height = qMax(20.5 * u, metrics.textHeight(text, qRound(12 * u), body.width()) + 5 * u);
        if (p) label(*p, QRectF(body.left(), y - m_detailScroll, body.width(), height), text,
                      qRound(12 * u), true, mutedInk());
        y += height;
    };
    const auto deviceRow = [&](const QString &name, const QString &icon, bool selected,
                               const QString &key, std::function<void()> action = {}, int battery = -1,
                               bool secured = false, bool dimmed = false, bool enabled = true) {
        // A single native row stays compact; long names elide rather than moving the battery.
        const qreal rowHeight = qMax(32 * u, metrics.textHeight(QStringLiteral("设备"), textSize, body.width()) + 10 * u);
        const qreal badge = qMin(26 * u, rowHeight - 6 * u);
        const QRectF rect(body.left(), y - m_detailScroll, body.width(), rowHeight);
        y += rowHeight;
        if (p && rect.intersects(viewport)) {
            hoverRow(rect, key);
            const QColor foreground = dimmed || !enabled ? mutedInk() : ink();
            const QRectF circle(rect.left(), rect.center().y() - badge / 2, badge, badge);
            p->setPen(Qt::NoPen);
            p->setBrush(selected ? QColor(248, 253, 255) : QColor(235, 248, 255, dimmed ? 22 : 38));
            p->drawEllipse(circle);
            const qreal inset = badge * .17;
            glyph(*p, circle.adjusted(inset, inset, -inset, -inset), icon,
                  selected ? ShellPreferences::instance()->accent() : foreground);
            qreal right = rect.right();
            if (battery >= 0 && battery <= 100) {
                const qreal width = 20 * u;
                batteryGlyph(*p, QRectF(right - width, rect.top(), width, rowHeight), battery, mutedInk());
                right -= width + 4 * u;
                const QString percentage = QString::number(battery) + '%';
                QFont face = font(); face.setPixelSize(textSize);
                const qreal length = QFontMetricsF(face).horizontalAdvance(percentage);
                label(*p, QRectF(right - length, rect.top(), length, rowHeight), percentage, textSize, false, mutedInk());
                right -= length + 4 * u;
            } else if (secured) {
                const qreal size = 12 * u;
                glyph(*p, QRectF(right - size, rect.center().y() - size / 2, size, size), "lock", mutedInk());
                right -= size + 4 * u;
            }
            const qreal left = circle.right() + 8 * u;
            const qreal width = qMax(0., right - left);
            QFont face = font(); face.setPixelSize(textSize);
            label(*p, QRectF(left, rect.top(), width, rowHeight),
                  QFontMetricsF(face).elidedText(name, Qt::ElideRight, width), textSize, false, foreground);
        }
        const QString accessibleName = battery >= 0 && battery <= 100
            ? QStringLiteral("%1 %2%").arg(name).arg(battery) : name;
        registerHit(rect, key, accessibleName, std::move(action), enabled);
    };
    if (p) {
        // Expanded native modules use a quiet small header, without a visible back chevron.
        const QRectF header(body.left(), metrics.panel.top() + 9 * u, body.width(), metrics.headerHeight());
        QString title = titleFor(id);
        if (id == "keyboard") title = QStringLiteral("键盘亮度");
        if (!media) label(*p, header, title, textSize, true);
        if (m_progress > .99)
            addHit(QRectF(metrics.panel.left() + 4 * u, metrics.panel.top() + 4 * u,
                          qMax(96 * u, header.width() * .55), header.height() + 12 * u),
                   "headerBack", QStringLiteral("返回控制中心"), [this] { back(); });
        if (radio) {
            const bool on = id == "wifi" ? state.wifiOn : id == "bluetooth" ? state.bluetoothOn : false;
            const bool available = id == "wifi" ? state.wifiAvailable : id == "bluetooth" ? state.bluetoothAvailable : false;
            const QRectF toggle(body.right() - 54 * u, header.top(), 54 * u, 24 * u);
            p->setPen(Qt::NoPen);
            p->setBrush(on ? ShellPreferences::instance()->accent() : QColor(160, 190, 201, 80));
            p->drawRoundedRect(toggle, 12 * u, 12 * u);
            const qreal thumbWidth = 32 * u;
            const QRectF thumb(on ? toggle.right() - thumbWidth - 2 * u : toggle.left() + 2 * u,
                               toggle.top() + 2 * u, thumbWidth, 20 * u);
            p->setBrush(QColor(248, 253, 255));
            p->drawRoundedRect(thumb, 10 * u, 10 * u);
            if (on) {
                p->setPen(QPen(Qt::white, 1.2 * u, Qt::SolidLine, Qt::RoundCap));
                const qreal x = toggle.left() + 11 * u;
                p->drawLine(QPointF(x, toggle.center().y() - 3 * u), QPointF(x, toggle.center().y() + 3 * u));
            }
            if (m_progress > .99) addHit(toggle, "radioToggle", title, [this, id] { requestToggle(id); }, available);
        } else if (id == "battery") {
            QString level = state.batteryPercentage();
            if (state.batteryPresenceKnown && !state.hasBattery) level = QStringLiteral("无电池");
            label(*p, header, level, textSize, false, mutedInk(), Qt::AlignRight | Qt::AlignVCenter);
        }
        if (id == "wifi" || id == "bluetooth") line(contentTop - 6 * u);
        if (slider) {
            const QRectF track = metrics.slider(id);
            const QString leading = id == "display" ? QStringLiteral("sun-min")
                : id == "keyboard" ? QStringLiteral("light-min") : QStringLiteral("sound-min");
            const QString trailing = id == "display" ? QStringLiteral("sun-max")
                : id == "keyboard" ? QStringLiteral("light-max") : QStringLiteral("sound-max");
            const QRectF low(body.left(), track.top(), 18 * u, track.height());
            const QRectF high(body.right() - 22 * u, track.top(), 22 * u, track.height());
            glyph(*p, low, leading, id == "keyboard" ? mutedInk() : ink());
            glyph(*p, high, trailing, id == "keyboard" ? mutedInk() : ink());
            if (m_progress > .99 && id != "keyboard") {
                const bool available = id == "display" ? state.brightnessAvailable : state.audioAvailable;
                const auto step = [this, id](int delta) {
                    if (id == "display") m_system->requestBrightness(qBound(0, m_system->snapshot().brightness + delta, 100),
                                                                     m_system->snapshot().brightnessId);
                    else m_system->request(SystemControls::Command::Volume,
                                           qBound(0, m_system->snapshot().volume + delta, 100));
                };
                addHit(low, "sliderDecrease", id == "display" ? QStringLiteral("调低亮度") : QStringLiteral("调低音量"), [step] { step(-6); }, available);
                addHit(high, "sliderIncrease", id == "display" ? QStringLiteral("调高亮度") : QStringLiteral("调高音量"), [step] { step(6); }, available);
            } else if (id == "keyboard") {
                const qreal width = track.height() * .35;
                QRectF groove(track.left(), track.center().y() - width / 2, track.width(), width);
                p->setPen(Qt::NoPen); p->setBrush(QColor(195, 222, 233, 50));
                p->drawRoundedRect(groove, width / 2, width / 2);
            }
        }
        p->save();
        p->setClipRect(viewport, Qt::IntersectClip);
    }
    if (id == "wifi") {
        if (state.wifiOn) {
            const auto known = [](const DesktopNetwork &n) { return n.connected || !n.profile.isEmpty(); };
            const bool nameOnly = state.wifiConnected && !state.wifiName.isEmpty()
                && std::none_of(state.networks.cbegin(), state.networks.cend(), [](const auto &n) { return n.connected; });
            if (nameOnly || std::any_of(state.networks.cbegin(), state.networks.cend(), known)) section(QStringLiteral("已知网络"));
            const auto drawNetwork = [&](const DesktopNetwork &n) {
                deviceRow(n.name, "wifi", n.connected, n.name, [this, n] {
                    if (n.connected) m_system->request(SystemControls::Command::DisconnectWifi);
                    else if (!n.profile.isEmpty()) m_system->request(SystemControls::Command::ConnectWifi, n.profile);
                    else SystemControls::openSettings("wifi");
                }, -1, n.secure, !n.observed && !n.connected);
            };
            if (nameOnly) drawNetwork({state.wifiName, {}, 100, false, true});
            for (const auto &n : state.networks) if (known(n)) drawNetwork(n);
            if (p) line(y - m_detailScroll + 4 * u);
            y += 8 * u;
            if (!state.wifiScanLimited) textRow(QStringLiteral("其他网络"), "otherNetworks", [this] {
                m_otherWifiExpanded = !m_otherWifiExpanded;
                synchronizeDetailHeight(); update();
            }, true, m_otherWifiExpanded ? QStringLiteral("chevron-down") : QStringLiteral("chevron-right"));
            if (m_otherWifiExpanded)
                for (const auto &n : state.networks) if (!known(n)) drawNetwork(n);
        }
        if (!state.networkError.isEmpty()) textRow(state.networkError, {}, {}, true);
    } else if (id == "bluetooth") {
        if (state.bluetoothOn) {
            static const QHash<int, QString> icons{{1, "mouse"}, {2, "keyboard"}, {3, "headphones"}, {5, "device-computer"}};
            for (const auto &device : state.devices) {
                const QString icon = device.name.contains("AirPods", Qt::CaseInsensitive)
                    ? QStringLiteral("airpods") : icons.value(device.iconKind, QStringLiteral("bluetooth"));
                const QString operation = m_system->bluetoothOperation(device.id);
                const QString caption = !operation.isEmpty()
                    ? device.name + (operation == "connect" ? QStringLiteral("  正在连接…") : QStringLiteral("  正在断开…"))
                    : device.connecting ? device.name + QStringLiteral("  正在连接…") : device.name;
                deviceRow(caption, icon, device.connected, "bluetoothDevice:" + device.id,
                          [this, id = device.id] { activateBluetoothDevice(id); }, device.connected ? device.battery : -1, false, !device.connected, operation.isEmpty());
            }
        }
        if (!state.bluetoothError.isEmpty()) textRow(state.bluetoothError, {}, {}, true);
    } else if (id == "sound") {
        section(QStringLiteral("输出"));
        for (const auto &output : state.outputs) {
            const bool headphones = output.name.contains("Head", Qt::CaseInsensitive) || output.name.contains(QStringLiteral("耳机"));
            deviceRow(output.name, headphones ? QStringLiteral("headphones") : QStringLiteral("laptop"), output.current,
                      output.name, [this, endpoint = output.id] { m_system->request(SystemControls::Command::AudioOutput, endpoint); });
        }
        if (!state.audioError.isEmpty()) textRow(state.audioError, {}, {}, true);
    } else if (id == "display") {
        const qreal gap = 14 * u;
        const QStringList names{QStringLiteral("深色模式"), QStringLiteral("夜间模式")};
        const QStringList icons{QStringLiteral("dark"), QStringLiteral("night")};
        // Match the native columns for the two display actions available on Windows.
        const qreal cellWidth = qMax(0., (body.width() + 10 * u - 2 * gap) / 3);
        const qreal diameter = 36 * u;
        const int captionSize = qRound(12 * u);
        const qreal captionHeight = qMax(14.5 * u, metrics.textHeight(QStringLiteral("打开"), captionSize, cellWidth));
        qreal cellHeight = diameter + 4 * u + captionHeight * 2;
        for (const auto &name : names)
            cellHeight = qMax(cellHeight, diameter + 4 * u + qMax(captionHeight, metrics.textHeight(name, captionSize, cellWidth)) + captionHeight);
        for (int i = 0; i < names.size(); ++i) {
            const bool darkMode = i == 0;
            const bool active = darkMode && ShellPreferences::instance()->dark();
            const QRectF cell(body.left() - 5 * u + i * (cellWidth + gap), y - m_detailScroll, cellWidth, cellHeight);
            if (p && cell.intersects(viewport)) {
                const QRectF badge(cell.center().x() - diameter / 2, cell.top(), diameter, diameter);
                p->setPen(Qt::NoPen); p->setBrush(active ? QColor(248, 253, 255) : QColor(235, 248, 255, 35));
                p->drawEllipse(badge);
                glyph(*p, badge.adjusted(8 * u, 8 * u, -8 * u, -8 * u), icons[i], active ? QColor(18, 23, 28) : ink());
                const qreal nameHeight = qMax(captionHeight, metrics.textHeight(names[i], captionSize, cellWidth));
                label(*p, QRectF(cell.left(), badge.bottom() + 4 * u, cellWidth, nameHeight), names[i], captionSize, false,
                      ink(), Qt::AlignCenter | Qt::TextWordWrap);
                label(*p, QRectF(cell.left(), badge.bottom() + 4 * u + nameHeight, cellWidth, captionHeight),
                      darkMode ? (active ? QStringLiteral("打开") : QStringLiteral("关闭")) : QStringLiteral("设置…"),
                      captionSize, false, mutedInk(), Qt::AlignCenter);
            }
            registerHit(cell, "displayOption:" + icons[i], names[i], [this, darkMode] {
                if (darkMode)
                    requestToggle("dark");
                else
                    SystemControls::openSettings("night");
            });
        }
        y += cellHeight;
        if (!state.brightnessAvailable && !state.displayError.isEmpty()) textRow(state.displayError, {}, {}, true);
    } else if (id == "focus") {
        const bool active = ShellPreferences::instance()->value("shell/focus").toBool();
        deviceRow(QStringLiteral("勿扰模式"), "focus", active, "focusDoNotDisturb", [this] { requestToggle("focus"); });

    } else if (id == "battery" || id == "energyMode") {
        if (id == "battery") {
            if (state.acPowerKnown && state.hasBattery)
                textRow(state.acPower ? QStringLiteral("电源：电源适配器") : QStringLiteral("电源：电池"), {}, {}, true);
            if (state.hasBattery && state.acPower)
                textRow(state.charging ? QStringLiteral("正在充电") : state.battery == 100 ? QStringLiteral("已充满电")
                                                                                       : QStringLiteral("电池没有在充电"), {}, {}, true);
            if (state.hasBattery && !state.acPower && state.remainingMinutes >= 0)
                textRow(QStringLiteral("预计剩余 %1 分钟").arg(state.remainingMinutes), {}, {}, true);
        }
        if (id == "energyMode" || showEnergyModeInBatteryDetail(state)) {
            if (p) line(y - m_detailScroll + 6 * u);
            y += 14 * u;
            section(QStringLiteral("能耗模式"));
            deviceRow(QStringLiteral("低电量"), "battery", state.energySaverActive, "energyModeSettings",
                      [] { SystemControls::openSettings("power"); });
        }
    } else if (id == "nearby") {
        // AirDrop has no interoperable Windows transport. Do not show a working radio or fictional peers.
        // Its disabled header is the complete off-state surface on macOS.
    } else if (media) {
        const qreal artSize = body.width() * .4;
        const qreal gap = 14 * u;
        const QRectF art(body.left(), y - m_detailScroll, artSize, artSize);
        const QRectF info(art.right() + gap, art.top(), qMax(0., body.right() - art.right() - gap), artSize);
        const auto &current = SystemMediaSession::instance()->snapshot();
        if (p) {
            if (!current.artwork.isNull()) {
                p->save(); QPainterPath clip; clip.addRoundedRect(art, 6 * u, 6 * u);
                p->setClipPath(clip, Qt::IntersectClip); p->drawImage(art, current.artwork); p->restore();
            } else glyph(*p, art.adjusted(artSize / 4, artSize / 4, -artSize / 4, -artSize / 4), "music");
            QFont face = font(); face.setPixelSize(textSize); face.setWeight(QFont::DemiBold);
            const qreal height = QFontMetricsF(face).height();
            label(*p, QRectF(info.left(), info.top(), info.width(), height),
                  QFontMetricsF(face).elidedText(current.available ? current.title : QStringLiteral("无播放内容"), Qt::ElideRight, info.width()), textSize, true);
            face.setWeight(QFont::Normal);
            label(*p, QRectF(info.left(), info.top() + height, info.width(), height),
                  QFontMetricsF(face).elidedText(current.artist, Qt::ElideRight, info.width()), textSize, false, mutedInk());
        }
        const QStringList symbols{"media-prev", current.playing ? "media-pause" : "media-play", "media-next"};
        const QStringList names{QStringLiteral("上一首"), current.playing ? QStringLiteral("暂停") : QStringLiteral("播放"), QStringLiteral("下一首")};
        for (int i = 0; i < symbols.size(); ++i) {
            const qreal size = 26 * u;
            const QRectF control(info.left() + i * (info.width() - size) / 2,
                                 info.top() + 48 * u, size, size);
            const bool enabled = i == 0 ? current.canPrevious : i == 1 ? current.canToggle : current.canNext;
            if (p) glyph(*p, control, symbols[i], enabled ? ink() : mutedInk());
            registerHit(control, "mediaCommand" + QString::number(i), names[i], [i] {
                SystemMediaSession::instance()->sendCommand(i == 0 ? SystemMediaSession::Command::Previous
                    : i == 1 ? SystemMediaSession::Command::TogglePlayback : SystemMediaSession::Command::Next);
            }, enabled);
        }
        if (p && current.available && current.durationMs > 0) {
            const qreal progress = qBound(0., qreal(current.positionMs) / current.durationMs, 1.);
            const QRectF track(info.left(), info.bottom() - 23 * u, info.width(), 4 * u);
            p->setPen(Qt::NoPen); p->setBrush(QColor(195, 222, 233, 50)); p->drawRoundedRect(track, 2 * u, 2 * u);
            p->setBrush(ShellPreferences::instance()->accent());
            p->drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * progress, track.height())), 2 * u, 2 * u);
            const auto time = [](qint64 value) { return QStringLiteral("%1:%2").arg(value / 60000, 2, 10, QChar('0')).arg(value / 1000 % 60, 2, 10, QChar('0')); };
            const QRectF labels(info.left(), track.bottom() + 2 * u, info.width(), 13 * u);
            label(*p, labels, time(current.positionMs), qRound(11 * u), false, mutedInk());
            label(*p, labels, QStringLiteral("−") + time(qMax(qint64(0), current.durationMs - current.positionMs)), qRound(11 * u), false, mutedInk(), Qt::AlignRight | Qt::AlignVCenter);
        }
        y += artSize + 14 * u;
    } else if (id == "voice") {
        textRow(QStringLiteral("打开语音备忘录…"), "voiceOpen", [] { QDesktopServices::openUrl(QUrl("ms-callrecording:")); });
    } else if (id == "dark") {
        const QStringList names{QStringLiteral("浅色"), QStringLiteral("深色"), QStringLiteral("自动")};
        const int mode = ShellPreferences::instance()->value("shell/theme", 2).toInt();
        for (int i = 0; i < names.size(); ++i)
            deviceRow(names[i], "dark", mode == i, names[i], [i] { ShellPreferences::instance()->setValue("shell/theme", i); });
    }
    if (!state.error.isEmpty()) textRow(state.error, {}, {}, true);
    if (p) {
        p->restore();
        m_detailScrollMaximum = qMax(0, qCeil(y - contentBottom));
        const int next = qBound(0, m_detailScroll, m_detailScrollMaximum);
        if (next != m_detailScroll) { m_detailScroll = next; update(); }
        if (hasSettings) {
            const qreal footerTop = m_destination.bottom() - footerHeight;
            line(footerTop + 6 * u);
            const QRectF footer(body.left(), footerTop + 12 * u, body.width(), qMax(22 * u, footerHeight - 20 * u));
            label(*p, footer, settingsTitle, textSize);
            if (m_progress > .99) addHit(footer, "nativeSettings", settingsTitle, [settingsId] { SystemControls::openSettings(settingsId); });
        }
    }
    return y - metrics.panel.top() + (hasSettings ? footerHeight : 0);
}

void ControlCenter::activateBluetoothDevice(const QString &id) {
    if (!m_system->bluetoothOperation(id).isEmpty()) return;
    const auto &devices = m_system->snapshot().devices;
    const auto device = std::find_if(devices.cbegin(), devices.cend(), [&id](const auto &value) { return value.id == id; });
    if (device == devices.cend()) return;
    m_system->request(device->connected || device->connecting ? SystemControls::Command::DisconnectBluetooth
                                                            : SystemControls::Command::ConnectBluetooth, id);
    update();
}
void ControlCenter::activateControl(const QString &id) {
    if (id == "screenshot") { hide(); m_action("screenshot"); }
    else if (id == "stage") m_action("toggleStage");
    else if (id == "airplay") {
        auto *prefs = ShellPreferences::instance();
        prefs->setValue("shell/dock/autoHide", !prefs->value("shell/dock/autoHide").toBool());
    } else if (id == "dark") requestToggle(id);
    else if (id == "mute" && m_system->snapshot().audioAvailable)
        m_system->request(SystemControls::Command::Mute, !m_system->snapshot().muted);
    else if (id == "lock") SystemControls::lockScreen();
    else if (id == "settings") SystemControls::openSettings("windows");
    else if (id == "input") SystemControls::openSettings("input");
    else if (id == "desktop") { hide(); m_action("showDesktop"); }
    else if (id == "notifications") { hide(); m_action("notifications"); }
    else openDetail(id);
}
void ControlCenter::startEditing() {
    if (m_editing) { if(m_gallery) {m_gallery->show();m_gallery->raise();} return; }
    m_animation.stop();m_heightAnimation.stop();m_detail.clear();m_progress=0;
    m_editing=true;m_editItem.clear();m_editDragging=m_editResizing=false;
    if(m_bar) {m_anchorItem.clear();m_bar->setControlPanelOpen(true);updateAnchorFromBar();}
    if(!m_gallery) m_gallery=new ControlGallery(this,[this](const QString &id){addControl(id);},[this]{
            if (!isActiveWindow() && m_gallery && !m_gallery->isActiveWindow()) dismiss();
            else finishEditing();
        },
        [this](QPainter &p,const QRectF &rect,const QString &id){
            p.save();p.translate(rect.topLeft());p.scale(1/controlGeometry().referenceUnit,1/controlGeometry().referenceUnit);
            paintTile(p,{id,titleFor(id),QRectF(QPointF(),rect.size()*controlGeometry().referenceUnit),-1},true);p.restore();
        });
    updateGallery();
    animateEditing(true);
    auto *target=m_targetScreen?m_targetScreen.data():QGuiApplication::primaryScreen();
    if(target)m_gallery->open(target->availableGeometry(),geometry());
    setProperty("controlEditing",true);
}
void ControlCenter::finishEditing() {
    if(!m_editing) return;
    if (m_gridAnimation.state() == QAbstractAnimation::Running) m_gridAnimation.setCurrentTime(m_gridAnimation.duration());
    m_editing=false;m_editDragging=m_editResizing=false;m_editItem.clear();m_dropCell=QPoint(-1,-1);
    if (m_gallery) {
        if (isVisible()) m_gallery->closeEditor();
        else m_gallery->hide();
    }
    setProperty("controlEditing", false);
    animateEditing(false);
}
void ControlCenter::animateEditing(bool editing) {
    m_editAnimation.stop();
    const qreal end = editing ? 1. : 0.;
    const int duration = isVisible() ? ShellMotion::duration(
        editing ? "motion.controlEditEnterMs" : "motion.controlEditExitMs", qAbs(end - m_editProgress)) : 0;
    if (!duration) {
        m_editProgress = end;
        updateShapes();
        update();
        return;
    }
    {
        const QSignalBlocker blocker(&m_editAnimation);
        m_editAnimation.setDuration(duration);
        m_editAnimation.setStartValue(m_editProgress);
        m_editAnimation.setEndValue(end);
        m_editAnimation.setCurrentTime(0);
    }
    m_editAnimation.start();
    updateSliders();
}

void ControlCenter::updateGallery() {
    if(!m_gallery)return;
    QVector<ControlGalleryItem> catalog;
    for(const auto &id:availableControls()) catalog.append({id,titleFor(id),categoryFor(id),id,initialSpan(id)});
    m_gallery->setCatalog(std::move(catalog));
}
QPoint ControlCenter::gridCell(const QPointF &position, bool nearest) const {
    const qreal gap=ShellAppearance::number("control.tileGap");
    const qreal width=(controlGeometry().canvasWidth-2*controlGeometry().detailInset+gap)/gridColumns-gap;
    const qreal top=ShellAppearance::number("control.gridTop");
    const auto snap = [nearest](qreal value) { return nearest ? qRound(value) : qFloor(value); };
    return QPoint(qBound(0,snap((position.x()-controlGeometry().detailInset)/(width+gap)),gridColumns-1),
                  qBound(0,snap((position.y()-top)/(ShellAppearance::number("control.tileHeight")+gap)),31));
}
QRectF ControlCenter::gridRect(const QPoint &cell,const QSize &span) const {
    const qreal gap=ShellAppearance::number("control.tileGap");
    const qreal width=(controlGeometry().canvasWidth-2*controlGeometry().detailInset+gap)/gridColumns-gap;
    const qreal height=ShellAppearance::number("control.tileHeight");
    return QRectF(controlGeometry().detailInset+cell.x()*(width+gap),ShellAppearance::number("control.gridTop")+cell.y()*(height+gap),
                  span.width()*(width+gap)-gap,span.height()*(height+gap)-gap);
}
void ControlCenter::addControl(const QString &id,const QPoint &cell) {
    if(!availableControls().contains(id))return;
    setControlVisible(id,true);
    if(cell.x()>=0)moveControl(id,cell);
    buildTiles();updateShapes();update();
}
void ControlCenter::moveControl(const QString &id,const QPoint &cell) {
    if(!availableControls().contains(id))return;
    const QSize span=savedSpan(id);
    const QPoint target(qBound(0,cell.x(),gridColumns-span.width()),qBound(0,cell.y(),31));
    auto *prefs=ShellPreferences::instance();
    auto positions=prefs->value("shell/controls/positions").toMap();
    for(const auto &tile:m_tiles)
        if(tile.id!=id&&QRect(tile.cell,tile.span).intersects(QRect(target,span)))positions.remove(tile.id);
    positions.insert(id,QStringLiteral("%1,%2").arg(target.x()).arg(target.y()));
    auto order=controlOrder();order.removeAll(id);order.prepend(id);
    prefs->setValue("shell/controls/positions",positions);prefs->setValue("shell/controls/order",order);
    buildTiles();updateShapes();update();
}
void ControlCenter::resizeControl(const QString &id,const QSize &requested) {
    if(!availableControls().contains(id))return;
    const QSize span = ControlLayout::normalizedSize(id, requested);
    const auto found=std::find_if(m_tiles.cbegin(),m_tiles.cend(),[&id](const Tile &tile){return tile.id==id;});
    const QPoint originalCell=found!=m_tiles.cend()?found->cell:QPoint(-1,-1);
    auto *prefs=ShellPreferences::instance();auto sizes=prefs->value("shell/controls/sizes").toMap();
    sizes.insert(id,QStringLiteral("%1x%2").arg(span.width()).arg(span.height()));
    prefs->setValue("shell/controls/sizes",sizes);
    if(originalCell.x()>=0)moveControl(id,originalCell);
    buildTiles();updateShapes();update();
}
void ControlCenter::paintEditorHandles(QPainter &p) {
    const qreal size=20*controlGeometry().referenceUnit;
    for(const auto &tile:m_tiles) {
        const QRectF remove(tile.rect.left()-2*controlGeometry().referenceUnit,tile.rect.top()-2*controlGeometry().referenceUnit,size,size);
        p.setPen(QPen(QColor(225,240,250,40),.5));p.setBrush(darkModeEnabled()?QColor(35,51,58):QColor(226,236,243));
        p.drawEllipse(remove);glyph(p,remove.adjusted(5,5,-5,-5),"minus");
        if (m_editing) addHit(remove,"remove:"+tile.id,QStringLiteral("移除%1").arg(tile.title),[this,id=tile.id]{setControlVisible(id,false);buildTiles();updateShapes();update();});
        const QRectF resize(tile.rect.right()-size,tile.rect.bottom()-size,size,size);
        glyph(p,resize.adjusted(3,3,-3,-3),"expand");
        if (m_editing) addHit(resize,"resize:"+tile.id,QStringLiteral("调整%1大小").arg(tile.title),[this,id=tile.id]{
            resizeControl(id, ControlLayout::nextSize(id, savedSpan(id)));
        });
    }
    if(m_dropCell.x()>=0) {
        const QSize span=m_editResizing?m_resizeSpan:(!m_editItem.isEmpty()?savedSpan(m_editItem):QSize(1,1));
        const QRectF target=gridRect(QPoint(qMin(m_dropCell.x(),gridColumns-span.width()),m_dropCell.y()),span);
        QColor fill=ShellPreferences::instance()->accent();fill.setAlpha(45);
        p.setBrush(fill);p.setPen(QPen(ShellPreferences::instance()->accent(),1.5));p.drawRoundedRect(target,16*controlGeometry().referenceUnit,16*controlGeometry().referenceUnit);
    }
}
void ControlCenter::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_transitionPress = detailTransitionRunning() && !m_current.contains(event->position() / m_scale);
        m_transitionPressHit = {};
        if (m_transitionPress) {
            cancelPressedHit();
            if (!m_dismissing) {
                const auto hit = std::find_if(m_rootTransitionHits.crbegin(), m_rootTransitionHits.crend(),
                    [event](const Hit &item) { return item.rect.contains(event->position()); });
                if (hit != m_rootTransitionHits.crend() && hit->enabled)
                    m_transitionPressHit = *hit;
            }
            event->accept();
            return;
        }
    }
    m_editItem.clear();m_editDragging=m_editResizing=false;m_dropCell=QPoint(-1,-1);
    if (m_editing) m_gridAnimation.stop();
    if(m_editing&&event->button()==Qt::LeftButton) {
        const QPointF position=event->position()/m_scale;
        const int hit=hitAt(event->position());
        if(hit>=0&&m_hits[hit].id.startsWith("remove:")){ShellSurface::mousePressEvent(event);return;}
        for(const auto &tile:m_tiles) if(tile.rect.contains(position)) {
            m_editItem=tile.id;m_editPress=position;m_resizeSpan=tile.span;
            m_editResizing=hit>=0&&m_hits[hit].id.startsWith("resize:");break;
        }
    }
    ShellSurface::mousePressEvent(event);
}
void ControlCenter::mouseMoveEvent(QMouseEvent *event) {
    if(m_editing&&!m_editItem.isEmpty()&&(event->buttons()&Qt::LeftButton)) {
        const QPointF position=event->position()/m_scale;
        if(QLineF(m_editPress,position).length()*m_scale>=QApplication::startDragDistance())m_editDragging=true;
        if(m_editDragging) {
            const auto found=std::find_if(m_tiles.cbegin(),m_tiles.cend(),[this](const Tile &tile){return tile.id==m_editItem;});
            if(found==m_tiles.cend()){m_editItem.clear();return;}
            if(m_editResizing) {
                const QPoint cell=gridCell(position);
                const QSizeF desired(qMax(1,cell.x()-found->cell.x()+1), qMax(1,cell.y()-found->cell.y()+1));
                m_resizeSpan = ControlLayout::closestSize(m_editItem, desired);
                m_dropCell=found->cell;
            } else m_dropCell=gridCell(position-(m_editPress-found->rect.topLeft()), true);
            update();event->accept();return;
        }
    }
    ShellSurface::mouseMoveEvent(event);
}
void ControlCenter::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && std::exchange(m_transitionPress, false)) {
        const auto hit = std::exchange(m_transitionPressHit, {});
        event->accept();
        if (hit.activate && hit.rect.contains(event->position()) && !m_dismissing
            && !m_current.contains(event->position() / m_scale))
            hit.activate();
        return;
    }
    if(m_editing&&m_editDragging&&!m_editItem.isEmpty()&&event->button()==Qt::LeftButton) {
        const QString id=m_editItem;const QPoint cell=m_dropCell;const QSize span=m_resizeSpan;const bool resize=m_editResizing;
        m_editItem.clear();m_editDragging=m_editResizing=false;m_dropCell=QPoint(-1,-1);
        if(resize)resizeControl(id,span);else moveControl(id,cell);
        event->accept();return;
    }
    m_editItem.clear();m_editDragging=m_editResizing=false;m_dropCell=QPoint(-1,-1);
    ShellSurface::mouseReleaseEvent(event);
}
void ControlCenter::dragEnterEvent(QDragEnterEvent *event) {
    const QString id=QString::fromUtf8(event->mimeData()->data("application/x-macdows-control"));
    if(m_editing&&availableControls().contains(id))event->acceptProposedAction();
}
void ControlCenter::dragMoveEvent(QDragMoveEvent *event) {
    const QString id=QString::fromUtf8(event->mimeData()->data("application/x-macdows-control"));
    if(!m_editing||!availableControls().contains(id))return;
    m_editItem=id;m_dropCell=gridCell(event->position()/m_scale);update();event->acceptProposedAction();
}
void ControlCenter::dragLeaveEvent(QDragLeaveEvent *event) {
    m_editItem.clear(); m_dropCell = QPoint(-1,-1); update(); event->accept();
}

void ControlCenter::dropEvent(QDropEvent *event) {
    const QString id=QString::fromUtf8(event->mimeData()->data("application/x-macdows-control"));
    if(!m_editing||!availableControls().contains(id))return;
    const QPoint cell=gridCell(event->position()/m_scale);
    m_dropCell=QPoint(-1,-1);m_editItem.clear();addControl(id,cell);event->acceptProposedAction();
}

void ControlCenter::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    updateShapes();
}
void ControlCenter::hideEvent(QHideEvent *e) {
    m_rootTransitionHits.clear();
    m_transitionPress = false;
    m_transitionPressHit = {};
    finishEditing();
    m_editAnimation.stop();
    m_editProgress = 0;
    if (m_gallery) m_gallery->hide();
    m_visibilityAnimation.stop();
    m_dismissing = false;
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
    if (m_editing && e->key() == Qt::Key_Escape) { finishEditing(); return; }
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
    if (m_detail.isEmpty()) {
        const QPointF position = e->pos() / m_scale;
        const auto found = std::find_if(m_tiles.cbegin(), m_tiles.cend(), [&position](const Tile &tile) { return tile.rect.contains(position); });
        if (found != m_tiles.cend()) {
            const QString id = found->id;
            const auto sizes = ControlLayout::supportedSizes(id);
            menu->addSection(QStringLiteral("大小"));
            const QStringList names{QStringLiteral("小"), QStringLiteral("中"), QStringLiteral("大")};
            for (int i = 0; i < names.size(); ++i) {
                auto *action = menu->addAction(names[i]);
                action->setEnabled(i < sizes.size()); action->setCheckable(true);
                action->setChecked(i < sizes.size() && savedSpan(id) == sizes[i]);
                if (i < sizes.size()) connect(action, &QAction::triggered, menu, [this, id, span = sizes[i]] { resizeControl(id, span); });
            }
            menu->addSeparator();
            connect(menu->addAction(QStringLiteral("移除")), &QAction::triggered, menu, [this, id] {
                setControlVisible(id, false); buildTiles(); updateShapes(); update();
            });
            menu->addSeparator();
        }
    }
    connect(menu->addAction(QStringLiteral("编辑控制…")), &QAction::triggered, menu,
            [this] { openDetail("edit"); });
    menu->popupContext(e);
}
