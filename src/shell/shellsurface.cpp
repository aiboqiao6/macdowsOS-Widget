#include "shellsurface.h"
#include "rendering/text/textpaintdevice.h"
#include "platform/visualaccessibility.h"
#include "shellappearance.h"
#include <QStyleHints>
#include "app/appsettings.h"
#include "shell/settings/shellpreferences.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QSet>
#include <QScreen>
#include <QTimer>
#include <QWindow>
#include <QToolTip>
#include <QtMath>
#include <utility>

ShellSurface::ShellSurface(const QString &name, bool interactive)
    : LiquidGlassWidget(nullptr), m_interactive(interactive) {
    setObjectName(name);
    setWindowTitle(QStringLiteral("macdowsOS Desktop"));
    setAccessibleName(name);
    setDesktopLayerEnabled(false);
    setPanelWindow();
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                   (interactive ? Qt::WindowFlags{} : Qt::WindowDoesNotAcceptFocus));
    setAttribute(Qt::WA_ShowWithoutActivating, !interactive);
    setFocusPolicy(interactive ? Qt::StrongFocus : Qt::NoFocus);
    setGlassRadius(ShellAppearance::number("surface.radius"));
    setMouseTracking(true);
    setLiquidGlassSurface(LiquidGlassStyle::Surface::ContextMenu);
    synchronizeMaterial();
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("material/") || key.startsWith("appearance/") ||
                    key == "performance/renderScale" || key == "shell/theme" ||
                    key == "shell/accent" || key == "shell/wallpaperTint")
                    synchronizeMaterial();
            });
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this] { synchronizeMaterial(); });
    qApp->installEventFilter(this);
}
void ShellSurface::synchronizeMaterial() {
    auto *prefs = ShellPreferences::instance();
    reloadMaterialFromSettings(prefs->dark(), true);
    setLiveBackdropEnabled(prefs->value("appearance/liveBackdrop", true).toBool(), false);
    setRenderScale(AppSettings().value("performance/renderScale", .6).toFloat());
    setImageAntialiasingEnabled(AppSettings().value("appearance/imageAntialiasing", true).toBool());

    update();
}
void ShellSurface::present(const QRect &area, bool requestFocus) {
    ++m_presentationGeneration;
    setFixedSize(area.size());
    move(area.topLeft());
    if (isVisible() && !requestFocus)
        return;
    synchronizeMaterial();
    captureOpeningBackdrop();
    show();
    synchronizeInputRegion();
    raise();
    if (m_interactive) {
        activateWindow();
        setFocus(Qt::PopupFocusReason);
    }
}
void ShellSurface::enableShapeInput() {
    m_shapeInput = true;
    connect(this, &QtGlassFlowScene::frameComposing, this, &ShellSurface::synchronizeInputRegion);
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (!m_footprintAwaitingSwap)
            return;
        m_footprintAwaitingSwap = false;
        m_footprintSettle.start(qCeil(displayFrameInterval(screen()).count() * 2. / 1.e6));
    });
    m_footprintSettle.setSingleShot(true);
    m_footprintSettle.setTimerType(Qt::PreciseTimer);
    connect(&m_footprintSettle, &QTimer::timeout, this, [this] {
        if (isVisible() && windowHandle() && effectiveWinId() == m_footprintWindow)
            windowHandle()->setMask(m_frameFootprint);
    });
}
void ShellSurface::synchronizeInputRegion() {
    if (!m_shapeInput || !isVisible() || !windowHandle())
        return;
    const QRegion footprint = (glassFootprint() | popupInkFootprint()).intersected(rect());
    const auto nativeId = effectiveWinId();
    if (nativeId != m_footprintWindow) {
        m_footprintSettle.stop();
        m_footprintAwaitingSwap = false;
        m_footprintWindow = nativeId;
        m_frameFootprint = footprint;
        windowHandle()->setMask(footprint);
        return;
    }
    if (footprint == m_frameFootprint)
        return;
    m_frameFootprint = footprint;
    const QRegion cover = (windowHandle()->mask() | footprint).intersected(rect());
    if (windowHandle()->mask() != cover)
        windowHandle()->setMask(cover);
    // DWM can still be sampling the previous frame when Qt starts composition.
    // Leave those pixels visible until the new footprint has settled.
    m_footprintSettle.stop();
    m_footprintAwaitingSwap = cover != footprint;
}
bool ShellSurface::containsPopupPress(const QPoint &point) const {
    if (m_shapeInput)
        return (glassFootprint() | popupInkFootprint()).contains(mapFromGlobal(point));
    return geometry().contains(point);
}
void ShellSurface::setSurfaceRect(const QRectF &rect, qreal radius) {
    m_surfaceRect = rect;
    setGlassObjectGeometry(0, rect.topLeft(), rect.size());
    setGlassObjectCornerRadius(0, float(radius));
}
QColor ShellSurface::ink() const {
    const auto &access=VisualAccessibility::instance()->state();
    return centerCompositionEnabled() && materialStyle() == LiquidGlassStyle::Style::LiquidGlass && access.highContrastTheme ? access.ink : ShellAppearance::color("ink", darkModeEnabled());
}
QColor ShellSurface::mutedInk() const {
    const auto &access=VisualAccessibility::instance()->state();
    return centerCompositionEnabled() && materialStyle() == LiquidGlassStyle::Style::LiquidGlass && access.increasedContrast ? ink() : ShellAppearance::color("mutedInk", darkModeEnabled());
}
void ShellSurface::label(QPainter &p, const QRectF &rect, const QString &text, int pixels,
                         bool bold, const QColor &color, int flags) const {
    QFont f = font();
    f.setPixelSize(pixels);
    f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    p.setFont(f);
    p.setPen(color.isValid() ? color : ink());
    AppText::drawText(p, rect, flags, text);
}
void ShellSurface::batteryGlyph(QPainter &p, const QRectF &rect, int level,
                               const QColor &color) const {
    const int bucket = level < 0 ? 0 : qBound(0, (level + 12) / 25 * 25, 100);
    drawReferenceIcon(p, rect, QStringLiteral("battery-level-%1").arg(bucket), color.isValid() ? color : ink());
}

bool ShellSurface::drawReferenceIcon(QPainter &p, const QRectF &box, const QString &id, const QColor &ink) const {
    static const QSet<QString> referenceIcons{"system", "media", "display", "battery-charging",
                                             "wifi", "search", "control"};
    static const QSet<QString> nativeSymbols{"energyMode", "battery-level-0", "battery-level-25", "battery-level-50", "battery-level-75", "battery-level-100", "all-controls", "utilities", "battery-full", "settings", "notifications", "desktop", "input", "mute", "bluetooth", "wifi", "focus", "battery-charging", "headphones",
        "airpods", "keyboard", "mouse", "device-computer", "lock", "close", "nearby",
        "airplay", "mirror", "stage", "music", "dark", "voice", "screenshot",
        "sun-min", "sun-max", "keyboard-light", "sound-muted", "sound-low", "sound-high",
        "media-prev", "media-play", "media-pause", "media-next", "airplay", "airplay-audio", "back", "check", "dock-hide", "laptop", "light-max", "light-min", "music", "night", "reduce-interruptions", "sound-max", "sound-min", "speaker", "stage", "true-tone"};
    const bool native = nativeSymbols.contains(id);
    if (!native && !referenceIcons.contains(id))
        return false;
    const QString key = QStringLiteral("shell-reference-%1-%2").arg(id, ink.name(QColor::HexArgb));
    QPixmap glyph;
    if (!QPixmapCache::find(key, &glyph)) {
        const QString pattern = native ? QStringLiteral(":/desktop/status/%1.png") : QStringLiteral(":/desktop/bar-%1.png");
        glyph.load(pattern.arg(id));
        if (glyph.isNull())
            return false;
        QPainter tint(&glyph);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tint.fillRect(glyph.rect(), ink);
        tint.end();
        QPixmapCache::insert(key, glyph);
    }
    const QSizeF size = QSizeF(glyph.size()).scaled(box.size(), Qt::KeepAspectRatio);
    p.drawPixmap(QRectF(box.center() - QPointF(size.width(), size.height()) / 2, size),
                 glyph, glyph.rect());
    return true;
}

void ShellSurface::glyph(QPainter &p, const QRectF &rect, const QString &id,
                         const QColor &color) const {
    if (drawReferenceIcon(p, rect, id, color.isValid() ? color : ink()))
        return;
    if (id == "battery") {
        batteryGlyph(p, rect, -1, color);
        return;
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor c = color.isValid() ? color : ink();
    p.setPen(QPen(c, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.translate(rect.center());
    const qreal scale = qMin(rect.width(), rect.height()) / 24.;
    p.scale(scale, scale);
    if (id == "search") {
        p.drawEllipse(QPointF(-2, -2), 6, 6);
        p.drawLine(QPointF(3, 3), QPointF(9, 9));
    } else if (id == "wifi") {
        for (int i = 0; i < 3; ++i) {
            const int r = 4 + i * 4;
            p.drawArc(QRectF(-r, -r, r * 2, r * 2), 45 * 16, 90 * 16);
        }
        p.setBrush(c);
        p.drawEllipse(QPointF(0, 6), 1, 1);
    } else if (id == "bluetooth") {
        p.drawLine(QPointF(0, -10), QPointF(0, 10));
        QPainterPath path;
        path.moveTo(-5, -5);
        path.lineTo(5, 5);
        path.lineTo(0, 10);
        path.moveTo(-5, 5);
        path.lineTo(5, -5);
        path.lineTo(0, -10);
        p.drawPath(path);
    } else if (id == "control") {
        for (int y : {-5, 5}) {
            p.drawRoundedRect(QRectF(-10, y - 3, 20, 6), 3, 3);
            p.setBrush(c);
            p.drawEllipse(QPointF(y < 0 ? -5 : 5, y), 2, 2);
            p.setBrush(Qt::NoBrush);
        }
    } else if (id == "sound") {
        QPolygonF poly{{-9, -3}, {-5, -3}, {0, -8}, {0, 8}, {-5, 3}, {-9, 3}};
        p.drawPolygon(poly);
        p.drawArc(QRectF(-4, -7, 14, 14), -65 * 16, 130 * 16);
    } else if (id == "display") {
        p.drawRoundedRect(QRectF(-10, -8, 20, 14), 2, 2);
        p.drawLine(QPointF(0, 6), QPointF(0, 10));
        p.drawLine(QPointF(-5, 10), QPointF(5, 10));
    } else if (id == "energyMode") {
        QPainterPath leaf;
        leaf.moveTo(-6, 5);
        leaf.cubicTo(-12, -4, -2, -9, 9, -9);
        leaf.cubicTo(9, 1, 2, 11, -6, 5);
        p.drawPath(leaf);
        p.drawLine(QPointF(-9, 9), QPointF(3, -3));
    } else if (id == "focus") {
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        QPainterPath moon;
        moon.addEllipse(QRectF(-9, -9, 18, 18));
        QPainterPath cut;
        cut.addEllipse(QRectF(-2, -12, 17, 17));
        p.drawPath(moon.subtracted(cut));
    } else if (id == "lock") {
        p.drawRoundedRect(QRectF(-5, -1, 10, 8), 2, 2);
        p.drawArc(QRectF(-3, -6, 6, 8), 0, 180 * 16);
    } else if (id == "check") {
        p.drawPolyline(QPolygonF{{-6, 0}, {-2, 4}, {6, -5}});
    } else if (id == "minus") {
        p.drawLine(QPointF(-6, 0), QPointF(6, 0));
    } else if (id == "expand") {
        p.drawPolyline(QPolygonF{{1, -7}, {7, -7}, {7, -1}});
        p.drawPolyline(QPolygonF{{-1, 7}, {-7, 7}, {-7, 1}});
        p.drawLine(QPointF(-7, 7), QPointF(7, -7));
    } else if (id == "close") {
        p.drawLine(QPointF(-5, -5), QPointF(5, 5));
        p.drawLine(QPointF(-5, 5), QPointF(5, -5));
    } else if (id == "back") {
        p.drawPolyline(QPolygonF{{3, -7}, {-4, 0}, {3, 7}});
    } else if (id == "media") {
        p.setBrush(c);
        p.drawPolygon(QPolygonF{{-6, -9}, {9, 0}, {-6, 9}});
    } else if (id == "mirror") {
        p.drawRoundedRect(QRectF(-10, -8, 16, 12), 2, 2);
        p.drawRoundedRect(QRectF(-5, -3, 16, 12), 2, 2);
    } else if (id == "nearby") {
        p.drawEllipse(QPointF(0, -1), 4, 4);
        p.drawEllipse(QPointF(0, -1), 8, 8);
        p.drawPolyline(QPolygonF{{-5, 10}, {0, 4}, {5, 10}});
    } else if (id == "folder") {
        p.drawPolyline(QPolygonF{
            {-10, -5}, {-10, -8}, {-2, -8}, {1, -5}, {10, -5}, {10, 8}, {-10, 8}, {-10, -5}});
        p.drawLine(QPointF(-10, -3), QPointF(10, -3));
    } else if (id == "document") {
        p.drawPolyline(QPolygonF{{-6,-9}, {2,-9}, {7,-4}, {7,9}, {-6,9}, {-6,-9}});
        p.drawPolyline(QPolygonF{{2,-9}, {2,-4}, {7,-4}});
        p.drawLine(QPointF(-3, 1), QPointF(4, 1));
        p.drawLine(QPointF(-3, 5), QPointF(3, 5));
    } else if (id == "dark") {
        p.drawEllipse(QPointF(0, 0), 9, 9);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPie(QRectF(-9, -9, 18, 18), 90 * 16, 180 * 16);
    } else if (id == "screenshot") {
        p.drawRoundedRect(QRectF(-10, -8, 20, 16), 2, 2);
        p.drawLine(QPointF(-4, -8), QPointF(-4, 8));
        p.drawLine(QPointF(-10, -2), QPointF(10, -2));
    } else if (id == "stage") {
        p.drawRoundedRect(QRectF(-3, -8, 14, 16), 2, 2);
        p.drawRect(QRectF(-11, -8, 4, 4));
        p.drawRect(QRectF(-11, -2, 4, 4));
        p.drawRect(QRectF(-11, 4, 4, 4));
    } else if (id == "airplay") {
        p.drawPolyline(QPolygonF{{-10, 3}, {-10, -8}, {10, -8}, {10, 3}});
        p.drawPolygon(QPolygonF{{0, 1}, {7, 9}, {-7, 9}});
    } else if (id == "music" || id == "voice") {
        if (id == "music") {
            p.drawPolyline(QPolygonF{{-4, 6}, {-4, -7}, {7, -10}, {7, 3}});
            p.setBrush(c);
            p.drawEllipse(QPointF(-7, 7), 3, 2);
            p.drawEllipse(QPointF(4, 4), 3, 2);
        } else
            for (int i = -2; i <= 2; ++i)
                p.drawLine(QPointF(i * 4, -(10 - qAbs(i) * 3)), QPointF(i * 4, 10 - qAbs(i) * 3));
    } else if (id == "headphones" || id == "airpods") {
        p.drawArc(QRectF(-9, -9, 18, 18), 0, 180 * 16);
        for (const int x : {-9, 5})
            p.drawRoundedRect(QRectF(x, -1, 4, 9), 2, 2);
    } else if (id == "mouse") {
        p.drawRoundedRect(QRectF(-5, -10, 10, 20), 5, 5);
        p.drawLine(QPointF(0, -7), QPointF(0, -3));
    } else if (id == "device-computer" || id == "keyboard") {
        if (id == "device-computer") {
            p.drawRoundedRect(QRectF(-10, -8, 20, 14), 2, 2);
            p.drawLine(QPointF(0, 6), QPointF(0, 10));
            p.drawLine(QPointF(-5, 10), QPointF(5, 10));
            p.restore();
            return;
        }
        p.drawRoundedRect(QRectF(-11, -6, 22, 13), 2, 2);
        for (int x = -7; x <= 7; x += 4) {
            p.drawPoint(QPointF(x, -2));
            p.drawPoint(QPointF(x, 1));
        }
        p.drawLine(QPointF(-5, 4), QPointF(5, 4));
    } else if (id == "copy") {
        p.drawRoundedRect(QRectF(-8, -9, 12, 16), 2, 2);
        p.drawRoundedRect(QRectF(-3, -5, 12, 16), 2, 2);
    } else if (id == "settings") {
        p.drawEllipse(QPointF(0, 0), 6, 6);
        p.drawEllipse(QPointF(0, 0), 2, 2);
        for (int i = 0; i < 8; ++i) {
            p.save();
            p.rotate(i * 45);
            p.drawLine(QPointF(0, -6), QPointF(0, -10));
            p.restore();
        }
    } else if (id == "overview") {
        for (int y : {-7, 3})
            for (int x : {-9, 2})
                p.drawRoundedRect(QRectF(x, y, 8, 7), 1.5, 1.5);
    } else if (id == "user") {
        p.drawEllipse(QPointF(0, -4), 4, 4);
        p.drawArc(QRectF(-9, 1, 18, 13), 0, 180 * 16);
    } else if (id == "input") {
        p.drawRoundedRect(QRectF(-10, -6, 20, 13), 2, 2);
        for (int x = -6; x <= 6; x += 4)
            for (int y : {-2, 2})
                p.drawPoint(QPointF(x, y));
    } else if (id == "desktop") {
        p.drawRoundedRect(QRectF(-9, -7, 18, 14), 3, 3);
        p.drawLine(QPointF(-3, -7), QPointF(-3, 7));
    } else if (id == "check") {
        p.drawPolyline(QPolygonF{{-7, 0}, {-2, 5}, {8, -7}});
    } else {
        p.drawEllipse(QPointF(0, 0), 8, 8);
        p.drawLine(QPointF(0, -4), QPointF(0, 1));
        p.drawPoint(QPointF(0, 5));
    }
    p.restore();
}
void ShellSurface::button(QPainter &p, const QRectF &rect, const QString &title, bool selected) {
    p.setPen(QPen(QColor(255, 255, 255, 28), 1));
    p.setBrush(selected ? ShellPreferences::instance()->accent() : QColor(230, 245, 255, 22));
    p.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
    label(p, rect, title, 13, true, {}, Qt::AlignCenter);
}
void ShellSurface::addHit(QRectF rect, QString id, QString text, std::function<void()> action,
                          bool enabled) {
    m_hits.append({rect, std::move(id), std::move(text), std::move(action), enabled});
}
int ShellSurface::hitAt(const QPointF &point) const {
    for (int i = m_hits.size() - 1; i >= 0; --i)
        if (m_hits[i].rect.contains(point))
            return i;
    return -1;
}
void ShellSurface::mousePressEvent(QMouseEvent *e) {
    const int hit = hitAt(e->position());
    m_pressedId = hit >= 0 ? m_hits[hit].id : QString{};
    e->accept();
}
void ShellSurface::setHoveredHit(int index) {
    const auto *hit = index >= 0 && index < m_hits.size() ? &m_hits[index] : nullptr;
    const Qt::CursorShape shape = hit && hit->enabled ? Qt::PointingHandCursor : Qt::ArrowCursor;
    const QString label = hit ? hit->label : QString{};
    if (index == m_hover && shape == cursor().shape() && label == toolTip())
        return;

    m_hover = index;
    setCursor(shape);
    setToolTip(label);
    update();
}
void ShellSurface::mouseMoveEvent(QMouseEvent *e) {
    setHoveredHit(hitAt(e->position()));
    e->accept();
}
void ShellSurface::mouseReleaseEvent(QMouseEvent *e) {
    const int hit = hitAt(e->position());
    const QString pressed = std::exchange(m_pressedId, {});
    e->accept();
    if (e->button() == Qt::LeftButton && hit >= 0 && !pressed.isEmpty()
        && m_hits[hit].id == pressed && m_hits[hit].enabled) {
        const auto action = m_hits[hit].activate;
        if (action)
            action();
    }
}
void ShellSurface::leaveEvent(QEvent *) {
    setHoveredHit(-1);
}
void ShellSurface::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape) {
        dismiss();
        return;
    }
    if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up || e->key() == Qt::Key_Right ||
        e->key() == Qt::Key_Down || e->key() == Qt::Key_Tab) {
        if (!m_hits.isEmpty())
            m_keyboard =
                (m_keyboard +
                 ((e->key() == Qt::Key_Left || e->key() == Qt::Key_Up) ? m_hits.size() - 1 : 1)) %
                m_hits.size();
        update();
        return;
    }
    if ((e->key() == Qt::Key_Enter || e->key() == Qt::Key_Return || e->key() == Qt::Key_Space) &&
        m_keyboard >= 0 && m_keyboard < m_hits.size()) {
        const auto hit = m_hits[m_keyboard];
        if (hit.enabled && hit.activate)
            hit.activate();
        return;
    }
    LiquidGlassWidget::keyPressEvent(e);
}
void ShellSurface::resizeEvent(QResizeEvent *e) {
    LiquidGlassWidget::resizeEvent(e);
    setSurfaceRect(rect().adjusted(1, 1, -1, -1));
}
void ShellSurface::showEvent(QShowEvent *e) {
    synchronizeMaterial();
    LiquidGlassWidget::showEvent(e);
    m_footprintSettle.stop();
    m_footprintAwaitingSwap = false;
    m_frameFootprint = {};
    m_footprintWindow = 0;
    if (m_shapeInput && windowHandle() && !windowHandle()->mask().isEmpty())
        windowHandle()->setMask({});
}
bool ShellSurface::event(QEvent *e) {
    if (m_dismissOutside && e->type() == QEvent::WindowDeactivate && isVisible()) {
        const auto generation = m_presentationGeneration;
        QTimer::singleShot(0, this, [this, generation] {
            // Activation arrives asynchronously. A dismissal queued by an older
            // presentation must not close a panel that has since been reopened.
            if (generation == m_presentationGeneration && m_dismissOutside && isVisible() &&
                !hasPopupFocus() && !QApplication::activePopupWidget())
                dismiss();
        });
    }
    return LiquidGlassWidget::event(e);
}
bool ShellSurface::eventFilter(QObject *target, QEvent *e) {
    if (m_dismissOutside && isVisible() && e->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(e);
        const QPoint point = mouse->globalPosition().toPoint();
        const auto *widget = qobject_cast<QWidget *>(target);
        const bool targetsWindow = target == windowHandle() || (widget && widget->window() == this);
        const bool insideWindow = targetsWindow && rect().contains(mapFromGlobal(point));
        if (!insideWindow && !containsPopupPress(point) && !isOutsidePressExempt(point)) {
            if (widget && widget->window()->windowType() == Qt::Popup)
                return false;
            dismiss();
        }
    }
    return LiquidGlassWidget::eventFilter(target, e);
}


