#include "windowoverview.h"
#include "shell/search/applicationcatalog.h"
#include "shell/shellicons.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellmotion.h"
#include "ui/menus/liquidglassmenu.h"
#include "rendering/nativewindows.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHideEvent>
#include <QMouseEvent>
#include <QCursor>
#include <algorithm>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSignalBlocker>
#include <QtMath>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif
// Windows composites DWM thumbnails over the strip's client surface. Draw badges in an owned window.
class WindowOverview::StageBadgeLayer final : public QWidget {
public:
    struct Badge {
        QRectF rect;
        QImage icon;
        bool operator==(const Badge &other) const {
            return rect == other.rect && (icon.cacheKey() == other.icon.cacheKey() || icon == other.icon);
        }
    };

    explicit StageBadgeLayer(QWidget *strip, bool fixedCanvas = false)
        : QWidget(strip, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                            | Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput
                            | Qt::WindowDoesNotAcceptFocus), m_fixedCanvas(fixedCanvas) {
        setObjectName(QStringLiteral("desktopStageBadges"));
        setProperty("windowTransitionsExcluded", true);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

    ~StageBadgeLayer() override { NativeWindows::unregisterGlassWindow(m_nativeId); }

    void present(QList<Badge> badges, const QRect &clip, const QPainterPath &drop = {}, qreal progress = 0.) {
        QRectF bounds = drop.boundingRect().intersected(clip);
        for (const auto &badge : std::as_const(badges))
            bounds = bounds.united(badge.rect.intersected(clip));
        if (clip.isEmpty() || (bounds.isEmpty() && (!m_fixedCanvas || !isVisible()))) {
            hide();
            return;
        }
        const QRect local = m_fixedCanvas ? clip : bounds.toAlignedRect();
        const QRect global(parentWidget()->mapToGlobal(local.topLeft()), local.size());
        for (auto &badge : badges)
            badge.rect.translate(-local.topLeft());
        const bool changed = m_badges != badges || m_drop != drop || m_dropProgress != progress;
        if (changed) {
            m_badges = std::move(badges);
            m_drop = drop;
            m_dropProgress = progress;
        }
        if (geometry() != global)
            setGeometry(global);
        const WId id = winId();
        if (m_nativeId != id) {
            NativeWindows::unregisterGlassWindow(m_nativeId);
            m_nativeId = id;
            NativeWindows::registerGlassWindow(id);
        }
        if (!isVisible())
            show();
        if (changed)
            update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!m_drop.isEmpty()) {
            painter.setRenderHint(QPainter::Antialiasing);
            QColor accent = ShellPreferences::instance()->accent();
            accent.setAlphaF(.18 * m_dropProgress);
            painter.fillPath(m_drop, accent);
            accent.setAlphaF(.85 * m_dropProgress);
            painter.strokePath(m_drop, QPen(accent, 2., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        }
        for (const auto &badge : m_badges)
            painter.drawImage(badge.rect, badge.icon);
    }

private:
    QList<Badge> m_badges;
    QPainterPath m_drop;
    qreal m_dropProgress = 0.;
    WId m_nativeId = 0;
    bool m_fixedCanvas = false;
};

WindowOverview::WindowOverview(WindowModel *model, bool stage,
                               std::function<void(const QString &)> action)
    : ShellSurface(stage ? "desktopStageStrip" : "desktopWindowOverview", !stage), m_model(model),
      m_action(std::move(action)), m_stage(stage) {
    setAccessibleName(stage ? QStringLiteral("台前调度") : QStringLiteral("调度中心"));
    setDismissOnOutside(!stage);
    if (stage) {
        setGlassObjectVisible(0, false);
        setDesktopCaptureEnabled(false);
        setProperty("windowTransitionsExcluded", true);
        enableShapeInput();
        connect(this, &QtGlassFlowScene::frameComposing, this, [this] {
            if (m_stagePresentationPending)
                commitStagePresentation();
        });
        m_stageBadges = std::make_unique<StageBadgeLayer>(this, true);
        m_stageDropAnimation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_stageDropAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_stageDropProgress = value.toReal();
            if (isVisible())
                updateStageBadges();
        });
        m_stageDragReturn.setStartValue(0.);
        m_stageDragReturn.setEndValue(1.);
        m_stageDragReturn.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_stageDragReturn, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            const QRect destination = stageDragLandingBounds();
            if (!m_stageDrag || destination.isEmpty()) {
                finishStageDrag();
                return;
            }
            const qreal progress = value.toReal();
            const auto interpolate = [progress](const QPoint &from, const QPoint &to) {
                return (QPointF(from) + QPointF(to - from) * progress).toPoint();
            };
            m_stageDrag->setGeometry(QRect(interpolate(m_stageDragReturnFrom.topLeft(), destination.topLeft()),
                                           interpolate(m_stageDragReturnFrom.bottomRight(), destination.bottomRight())));
            updateStageDragBadge();
        });
        connect(&m_stageDragReturn, &QVariantAnimation::finished, this, &WindowOverview::finishStageDrag);
        m_stageProjectionAnimation.setStartValue(0.);
        m_stageProjectionAnimation.setEndValue(qreal(DesktopWindowMotion::stageSpringSettlingMs));
        m_stageProjectionAnimation.setDuration(DesktopWindowMotion::stageSpringSettlingMs);
        connect(&m_stageProjectionAnimation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &elapsed) {
                    m_stageProjection = DesktopWindowMotion::stageSpringSample(
                        elapsed.toReal(), m_stageProjectionStart.position, m_stageFlattened ? 1. : 0.,
                        m_stageProjectionStart.velocity);
                    updateStagePresentation(true);
                });
        m_stageVisibility.setStartValue(0.);
        m_stageVisibility.setEndValue(qreal(DesktopWindowMotion::stageSpringSettlingMs));
        m_stageVisibility.setDuration(DesktopWindowMotion::stageSpringSettlingMs);
        connect(&m_stageVisibility, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &elapsed) {
                    const auto sample = DesktopWindowMotion::stageSpringSample(
                        elapsed.toReal(), m_stageVisibilityStart.position,
                        m_stageRequested ? 1. : 0., m_stageVisibilityStart.velocity);
                    m_stageProgress = sample.position;
                    m_stageVelocity = sample.velocity;
                    updateStagePresentation(true);
                });
        connect(&m_stageVisibility, &QVariantAnimation::finished, this, [this] {
            if (m_stageRequested) {
                if (m_stagePresentationPending)
                    updateStagePresentation();
                setHoveredHit(hitAt(mapFromGlobal(QCursor::pos())));
                retargetStageFeedback();
            } else {
                hide();
            }
        });
        m_stageFeedback.setStartValue(0.);
        m_stageFeedback.setEndValue(qreal(DesktopWindowMotion::stageSpringSettlingMs));
        m_stageFeedback.setDuration(DesktopWindowMotion::stageSpringSettlingMs);
        connect(&m_stageFeedback, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &value) {
                    for (auto &entry : m_entries) {
                        const auto sample = DesktopWindowMotion::stageSpringSample(
                            value.toReal(), entry.scaleFrom, entry.scaleTo, entry.scaleFromVelocity);
                        entry.scale = sample.position;
                        entry.scaleVelocity = sample.velocity;
                    }
                    updateStagePresentation(true);
                });
        m_stageRows.setStartValue(0.);
        m_stageRows.setEndValue(1.);
        m_stageRows.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_stageRows, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            const qreal remaining = 1. - value.toReal();
            for (auto &entry : m_entries)
                entry.rowOffset = entry.rowFrom * remaining;
            updateStagePresentation(true);
        });
        m_stageEdge.setInterval(50);
        m_stageEdge.setTimerType(Qt::PreciseTimer);
        connect(&m_stageEdge, &QTimer::timeout, this, &WindowOverview::updateStageVisibility);
        connect(model, &WindowModel::stageWorkspaceChanged, this, [this] {
            m_stageRestoreSource = 0;
            m_stageSelection.invalidate();
            m_stageEdgeEnter.invalidate();
            m_stageCycleClock.invalidate();
            hide();
            updateStageVisibility();
        });
        m_stageExitHandoff.setInterval(16);
        connect(&m_stageExitHandoff, &QTimer::timeout, this, [this] {
            if (m_stageExitSources != DesktopWindowMotion::stageMotionPreviewSources()) {
                updateStageThumbnails();
                update();
            }
        });
    }
    connect(model, &WindowModel::changed, this, [this] {
        if (isVisible() && (!m_stage || (m_stageScreen && m_model->stageEnabled())))
            synchronize();
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (m_stage && key == ShellPreferences::stageScaleKey && isVisible() && m_stageScreen) {
                    m_stageBounds = stageBounds(m_stageScreen);
                    setFixedSize(m_stageBounds.size());
                    move(m_stageBounds.topLeft());
                }
                if (!m_stage && key == ShellPreferences::overviewScaleKey && isVisible() && m_overviewScreen) {
                    const QRect bounds = overviewGeometry(m_overviewScreen);
                    setFixedSize(bounds.size());
                    move(bounds.topLeft());
                }
                if (key.startsWith("shell/overview/") || key.startsWith("shell/stage/") ||
                    key == "shell/iconStyle" || key == "shell/accent") {
                    if (isVisible() && (!m_stage || m_stageScreen))
                        synchronize();
                }
            });
}
namespace {
QSize stageWindowLayoutSize(const DesktopWindow &window) {
    return (window.minimized && !window.lastVisibleBounds.isEmpty()
        ? window.lastVisibleBounds : window.bounds).size();
}

constexpr int stageEdgeInset = 16;
constexpr int stageTileGap = 30;
constexpr int stageMinimumRows = 4;
constexpr int stageMaximumRows = 6;
constexpr qreal stageMaximumTileHeight = 160;
constexpr qreal stageAbsoluteMinimumTileHeight = 20;
constexpr qreal stagePreferredMinimumItemHeight = 96;
constexpr int stageDockInset = 120;
constexpr int stageMaximumPileDepth = 3;
constexpr int stageEdgeEnterDelayMs = 150;
constexpr int stageClickCycleTimeoutMs = 1250;
constexpr qreal stagePerspectiveWidthRatio = .68;
constexpr int stageOcclusionWidth = 30;
constexpr qreal stageCornerRadius = 8;
constexpr qreal stageContinuousCornerExtent = 1.528664947;
constexpr qreal stageInteractionDistance = 16;
constexpr qreal stagePileSpacing = 16;
constexpr qreal stageStackDepthStep = .1;
constexpr qreal stagePileRotation = 75;

qreal stageCornerExtent(const QRectF &frame) {
    return qMin(stageCornerRadius * stageContinuousCornerExtent, .4 * qMin(frame.width(), frame.height()));
}

qreal stageCornerInset(qreal distance, qreal extent) {
    if (extent <= 0 || distance >= extent)
        return 0;
    if (distance <= 0)
        return extent;
    const qreal x = 1 - distance / extent;
    // Solve the equal-radius QuartzCore contour for the height of this column.
    qreal inside = 0., outside = 1.;
    for (int step = 0; step < 12; ++step) {
        const qreal y = (inside + outside) / 2;
        const qreal length = qSqrt(x * x + y * y);
        const qreal t = qMin(x, y) / qMax(x, y);
        const qreal polynomial = (((-.926054 * t + 3.156010) * t - 3.641220) * t + 1.268030) * t + .268531;
        const qreal contour = 1 / (1 - t * t * qMin(length, 1.) * polynomial);
        if (length > contour)
            outside = y;
        else
            inside = y;
    }
    return extent * (1 - (inside + outside) / 2);
}

QPainterPath stagePreviewContour(const QRectF &frame) {
    const qreal extent = stageCornerExtent(frame);
    const QTransform mirrorX(-1, 0, 0, 1, frame.left() + frame.right(), 0);
    const QTransform mirrorY(1, 0, 0, -1, 0, frame.top() + frame.bottom());
    constexpr int samples = 16;
    std::array<QPointF, samples + 1> corner;
    for (int i = 0; i <= samples; ++i) {
        const qreal x = extent * i / samples;
        corner[i] = frame.topLeft() + QPointF(x, stageCornerInset(x, extent));
    }
    QPainterPath contour(corner.front());
    for (const auto &point : corner)
        contour.lineTo(point);
    for (auto it = corner.crbegin(); it != corner.crend(); ++it)
        contour.lineTo(mirrorX.map(*it));
    for (const auto &point : corner)
        contour.lineTo(mirrorY.map(mirrorX.map(point)));
    for (auto it = corner.crbegin(); it != corner.crend(); ++it)
        contour.lineTo(mirrorY.map(*it));
    contour.closeSubpath();
    return contour;
}

bool atStageEdge(const QRect &display, QPoint pointer, bool right) {
    return display.contains(pointer)
           && (right ? pointer.x() >= display.right() - 2 : pointer.x() <= display.left() + 2);
}

void unregisterPreview(quintptr &handle) {
#ifdef Q_OS_WIN
    if (handle)
        DwmUnregisterThumbnail(reinterpret_cast<HTHUMBNAIL>(handle));
#endif
    handle = 0;
}

class StageDragPreview final : public QWidget {
public:
    StageDragPreview(const DesktopWindow &window, QRect bounds)
        : QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                            | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
          m_icon(window.icon) {
        setAttribute(Qt::WA_ShowWithoutActivating);
        setProperty("windowTransitionsExcluded", true);
        setGeometry(bounds);
        show();
#ifdef Q_OS_WIN
        if (SUCCEEDED(DwmRegisterThumbnail(reinterpret_cast<HWND>(winId()),
                                          reinterpret_cast<HWND>(window.id), &m_thumbnail)))
            updateThumbnail();
#endif
    }
    ~StageDragPreview() override {
#ifdef Q_OS_WIN
        if (m_thumbnail)
            DwmUnregisterThumbnail(m_thumbnail);
#endif
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        const auto shape = stagePreviewContour(QRectF(rect()));
        setMask(QRegion(shape.toFillPolygon().toPolygon()));
#ifdef Q_OS_WIN
        if (m_thumbnail)
            updateThumbnail();
#endif
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(40, 40, 44));
        if (!m_icon.isNull())
            painter.drawImage(QRectF(rect().center() - QPoint(14, 14), QSize(28, 28)), m_icon);
    }

private:
    QImage m_icon;
#ifdef Q_OS_WIN
    void updateThumbnail() {
        const qreal scale = devicePixelRatioF();
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
        properties.fVisible = TRUE;
        properties.opacity = 255;
        properties.rcDestination = {0, 0, qRound(width() * scale), qRound(height() * scale)};
        DwmUpdateThumbnailProperties(m_thumbnail, &properties);
    }

    HTHUMBNAIL m_thumbnail = nullptr;
#endif
};

}

void WindowOverview::StagePreview::release() {
    for (auto &slice : slices) {
        unregisterPreview(slice.thumbnail);
        slice = {};
    }
    sourceSize = {};
}

WindowOverview::~WindowOverview() { releaseThumbnails(); }
void WindowOverview::releaseThumbnails() {
    for (auto &entry : m_entries) {
        unregisterPreview(entry.thumbnail);
        entry.front.release();
        for (auto &preview : entry.behind)
            preview.release();
    }
}
void WindowOverview::setStageScreen(QScreen *screen) {
    if (m_stageScreen != screen) {
        m_stageEdgeEnter.invalidate();
        m_stageRevealedAtEdge = false;
    }
    m_stageScreen = screen;
    if (!screen) {
        m_stageEdge.stop();
        animateStageVisibility(false);
        return;
    }
    updateStageVisibility();
    m_stageEdge.start();
}

void WindowOverview::toggleStageDesktop() {
    if (!m_stageScreen)
        return;
    const auto display = stageDisplay();
    if (isVisible() && m_model->stageDesktopVisible(display)) {
        const auto selected = m_model->stageSelection(display);
        const auto entry = std::find_if(m_entries.cbegin(), m_entries.cend(), [selected](const Entry &item) {
            return item.front.id == selected ||
                std::any_of(item.behind.cbegin(), item.behind.cend(),
                            [selected](const StagePreview &preview) { return preview.id == selected; });
        });
        if (entry != m_entries.cend() && activateStageWindow(selected, *entry)) {
            m_stageCycleClock.invalidate();
            return;
        }
    }
    m_model->toggleStageDesktop(display, stageExitTargets(0));
}

QString WindowOverview::stageDisplay() const {
    return WindowModel::stageDisplay(m_stageScreen);
}

bool WindowOverview::stageDockIsOn(QScreen *screen) const {
    const auto *prefs = ShellPreferences::instance();
    if (!prefs->value("shell/dock/enabled", true).toBool())
        return false;
    if (m_stageDock)
        return m_stageDock->screen() == screen;
    const auto preferred = prefs->value("shell/display").toString();
    return preferred.isEmpty() ? screen == QGuiApplication::primaryScreen() : preferred == screen->name();
}

bool WindowOverview::stageUsesRightEdge(QScreen *screen) const {
    return stageDockIsOn(screen) && ShellPreferences::instance()->value("shell/dock/position").toInt() == 1;
}

void WindowOverview::updateStageDropPreview(quintptr id, QPoint pointer) {
    if (id && (!m_stageScreen || !m_model->stageEnabled() || !stageBounds(m_stageScreen).contains(pointer)))
        id = 0;
    const auto *window = id ? m_model->stageDropCandidate(id, stageDisplay()) : nullptr;
    if (id && (!window || window->fullscreen))
        id = 0;
    if (id == m_stageDropWindow)
        return;

    m_stageDropWindow = id;
    if (id) {
        const auto incoming = *window;
        if (!m_stageRequested)
            open(m_stageScreen);
        const auto rows = stageRowLayout(height());
        const int count = qMin(rows.capacity, int(stageVisibleGroups().size()) + 1);
        Entry slot{incoming};
        setStageEntryGeometry(slot, rows, 0, count, 0);
        StagePreview preview;
        preview.layoutSize = stageWindowLayoutSize(incoming);
        const auto layout = stagePreviewLayout(slot, preview, 0, true);
        m_stageDropFrame = layout.projection.mapRect(layout.frame);
    }
    const qreal target = id ? 1. : 0.;
    m_stageDropAnimation.stop();
    const int duration = ShellMotion::duration("motion.windowOpenMs", qAbs(target - m_stageDropProgress));
    if (!duration) {
        m_stageDropProgress = target;
        if (isVisible())
            updateStageBadges();
        return;
    }
    {
        const QSignalBlocker configuring(&m_stageDropAnimation);
        m_stageDropAnimation.setDuration(duration);
        m_stageDropAnimation.setStartValue(m_stageDropProgress);
        m_stageDropAnimation.setEndValue(target);
        m_stageDropAnimation.setCurrentTime(0);
    }
    m_stageDropAnimation.start();
}

QPainterPath WindowOverview::stageDropOutline() const {
    if (m_stageDropProgress <= 0 || m_stageDropFrame.isEmpty())
        return {};
    const qreal remaining = 1. - m_stageDropProgress;
    const QSizeF size = m_stageDropFrame.size() * (1. - remaining * .22);
    const QPointF center = m_stageDropFrame.center()
        + QPointF(stageOffset() + (m_stageRight ? -18. : 18.) * remaining, 0.);
    return stagePreviewContour(QRectF(center - QPointF(size.width() / 2, size.height() / 2), size));
}

bool WindowOverview::acceptStageDrop(quintptr id, QPoint pointer, int horizontalMovement, const QRect &originalBounds) {
    if (!m_stageScreen || !m_model->stageEnabled() || !stageBounds(m_stageScreen).contains(pointer))
        return false;
    Q_UNUSED(horizontalMovement);
    if (!m_model->sendToStageStrip(id, stageDisplay(), originalBounds))
        return false;
    m_stageDropAnimation.stop();
    m_stageDropWindow = 0;
    m_stageDropProgress = 0.;
    if (isVisible())
        updateStageBadges();
    return true;
}

DesktopWindowMotion::StagePreviewSlices WindowOverview::stageStripTarget(quintptr id, quintptr selected) {
    if (!m_stageScreen || m_model->stageFullscreen(stageDisplay()))
        return {};
    if (!m_stageRequested) {
        if (!m_model->stageEnabled() || !ShellPreferences::instance()->value("shell/stage/recent", true).toBool())
            return {};
        open(m_stageScreen);
    }
    const auto groups = stageVisibleGroups(selected);
    const auto rows = stageRowLayout(height());
    const int minimizedCount = std::count_if(groups.cbegin(), groups.cend(), [this](const auto &group) {
        return m_model->stageWindowMinimized(group.first());
    });
    for (int index = 0; index < groups.size(); ++index) {
        const auto &group = groups[index];
        const int layers = qMin<int>(group.size(), stageMaximumPileDepth);
        for (int member = 0; member < group.size(); ++member) {
            if (group[member].id != id)
                continue;
            const int depth = qMin(member, layers - 1);
            Entry entry{group.first()};
            entry.behind.resize(layers - 1);
            setStageEntryGeometry(entry, rows, index, groups.size(), minimizedCount);
            StagePreview preview;
            preview.layoutSize = stageWindowLayoutSize(group[member]);
            return stageMotionSlices(stagePreviewSlices(stagePreviewLayout(entry, preview, depth, true),
                                                       preview.layoutSize, QTransform{}));
        }
    }
    return {};
}

void WindowOverview::updateStageVisibility() {
    updateStageVisibilityAt(QCursor::pos());
}

bool WindowOverview::stageMouseAtEdge(QRect display, const QList<QRect> &neighbors,
                                      QPoint pointer, bool right) {
    if (pointer.y() < display.top() || pointer.y() > display.bottom())
        return false;
    const int distance = right ? display.right() - pointer.x() : pointer.x() - display.left();
    if (distance == 0)
        return true;
    if (distance < -2 || distance > 4)
        return false;
    // A seam spans seven logical pixels, extending two pixels into the neighbor.
    return std::any_of(neighbors.cbegin(), neighbors.cend(), [&](const QRect &neighbor) {
        const bool touches = right ? neighbor.left() == display.right() + 1
                                   : neighbor.right() + 1 == display.left();
        return touches && pointer.y() >= neighbor.top() && pointer.y() <= neighbor.bottom();
    });
}

void WindowOverview::updateStageVisibilityAt(QPoint pointer) {
    if (m_stageRestoreSource && !DesktopWindowMotion::stageRestorePreviewVisible(m_stageRestoreSource)) {
        m_stageRestoreSource = 0;
        m_stageSelection.invalidate();
        updateStageThumbnails();
    }
    if (!m_stageScreen) {
        m_stageEdge.stop();
        animateStageVisibility(false);
        return;
    }
    if (m_model->stageFullscreen(stageDisplay())) {
        m_stageEdgeEnter.invalidate();
        hide();
        return;
    }
    const QRect display = m_stageScreen->geometry();
    const bool right = stageUsesRightEdge(m_stageScreen);
    const auto siblings = m_stageScreen->virtualSiblings();
    QList<QRect> neighbors;
    for (const auto *screen : siblings) {
        if (screen != m_stageScreen)
            neighbors.append(screen->geometry());
    }
    const bool atEdge = stageMouseAtEdge(display, neighbors, pointer, right);
    const QWidget *popup = QApplication::activePopupWidget();
    const bool ownPopup = popup && isAncestorOf(popup);
    const QRect strip = stageBounds(m_stageScreen);
    const bool interacting = isVisible() && (m_pressedStageWindow || m_stageDrag
                                            || m_stageDropWindow || m_stageDropProgress > 0
                                            || !m_stageExitSources.isEmpty() || ownPopup);
    const bool pinned = ShellPreferences::instance()->value("shell/stage/recent", true).toBool();
    if (atEdge) {
        if (!m_stageEdgeEnter.isValid())
            m_stageEdgeEnter.start();
    } else {
        m_stageEdgeEnter.invalidate();
    }
    const bool edgeDwellCompleted = atEdge && m_stageEdgeEnter.elapsed() >= stageEdgeEnterDelayMs;
    const QRect edgeHoldArea(strip.left(), display.top(), strip.width(), display.height());
    const bool occluded = stageOccluded(m_stageScreen, strip);
    const bool keptVisible = pinned && !occluded && !m_model->stageWallpaperVisible(stageDisplay());
    m_stageRevealedAtEdge = !keptVisible &&
        (edgeDwellCompleted || (m_stageRevealedAtEdge && edgeHoldArea.contains(pointer)));
    if (m_stageRevealedAtEdge || interacting || keptVisible) {
        setStageFlattened(!m_stageDropWindow && !keptVisible && occluded);
        if (!m_stageRequested || strip != m_stageBounds || right != m_stageRight)
            open(m_stageScreen);
    } else {
        animateStageVisibility(false);
    }
}

QRect WindowOverview::stageBounds(QScreen *target) const {
    const QRect area = target->availableGeometry();
    const auto *prefs = ShellPreferences::instance();
    const bool bottomDock = stageDockIsOn(target) && prefs->value("shell/dock/position").toInt() == 0;
    const int height = qMax(1, area.height() - (bottomDock ? stageDockInset : 0));
    const auto rows = stageRowLayout(height);
    const int pileAllowance = 2 * stageEdgeInset + (stageMaximumPileDepth - 1) * stagePileSpacing;
    const int width = qMin(area.width(), qCeil(qMax(96., rows.height) + pileAllowance));
    const int x = stageUsesRightEdge(target) ? area.right() - width + 1 : area.left();
    return QRect(x, area.top(), width, height);
}

bool WindowOverview::stageOccluded(QScreen *target, const QRect &strip) const {
#ifdef Q_OS_WIN
    const auto *native = target->nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!native || !GetMonitorInfoW(native->handle(), &monitor))
        return false;
    const auto displayKey = stageDisplay();
    if (m_model->stageDesktopVisible(displayKey))
        return false;
    const auto group = m_model->stageGroup(m_model->stageSelection(displayKey));
    const qreal dpr = target->devicePixelRatio();
    const QPoint origin = target->geometry().topLeft();
    const QRect nativeStrip(monitor.rcMonitor.left + qRound((strip.left() - origin.x()) * dpr),
                            monitor.rcMonitor.top + qRound((strip.top() - origin.y()) * dpr),
                            qRound(strip.width() * dpr), qRound(strip.height() * dpr));
    QRect projectedStrip = nativeStrip;
    const int width = qRound(nativeStrip.width() * stagePerspectiveWidthRatio);
    if (stageUsesRightEdge(target))
        projectedStrip.setLeft(nativeStrip.right() - width + 1);
    else
        projectedStrip.setWidth(width);
    const int minimumOverlap = qRound(stageOcclusionWidth * dpr);
    for (const auto &window : m_model->windows())
        if (!window.minimized && group.contains(window.id)
            && projectedStrip.intersected(window.visibleFrame.isEmpty() ? window.bounds : window.visibleFrame).width()
                >= minimumOverlap)
            return true;
#else
    Q_UNUSED(target);
    Q_UNUSED(strip);
#endif
    return false;
}

void WindowOverview::setStageFlattened(bool flattened) {
    if (m_stageFlattened == flattened)
        return;
    m_stageFlattened = flattened;
    m_stageProjectionAnimation.stop();
    if (!isVisible() || ShellMotion::duration("motion.windowOpenMs") == 0) {
        m_stageProjection = {flattened ? 1. : 0., 0.};
        if (isVisible())
            updateStagePresentation();
        return;
    }
    m_stageProjectionStart = m_stageProjection;
    m_stageProjectionAnimation.start();
}

qreal WindowOverview::stageOffset() const {
    if (m_stageProgress == 1.)
        return 0.;
    qreal travel = 0.;
    for (const auto &entry : m_entries) {
        const qreal inset = m_stageRight ? width() - entry.tile.right() : entry.tile.left();
        // Include the full hit area even when a pressed tile contracts.
        travel = qMax(travel, inset + entry.tile.width() * qMax(1., entry.scale));
    }
    return (m_stageProgress - 1.) * (m_stageRight ? -travel : travel);
}

void WindowOverview::animateStageVisibility(bool visible) {
    if (m_stageRequested == visible)
        return;
    m_stageRequested = visible;
    m_stageVisibility.stop();
    const qreal destination = visible ? 1. : 0.;
    const bool motionEnabled = ShellMotion::duration(visible ? "motion.windowOpenMs" : "motion.windowCloseMs") > 0;
    if (!motionEnabled || (m_stageProgress == destination && m_stageVelocity == 0.)) {
        m_stageProgress = destination;
        m_stageVelocity = 0.;
        updateStagePresentation();
        if (!visible)
            hide();
        return;
    }

    // Retarget the position spring using its current displacement and velocity.
    m_stageVisibilityStart = {m_stageProgress, m_stageVelocity};
    m_stageVisibility.start();
}

QRect WindowOverview::overviewGeometry(QScreen *target) {
    const QRect area = target->availableGeometry();
    const qreal scale = ShellPreferences::instance()->scale(ShellPreferences::overviewScaleKey);
    const int w = qMax(1, qMin(qRound(1120 * scale), area.width() - 64));
    const int h = qMax(1, qMin(qRound(750 * scale), area.height() - 84));
    return QRect(area.center() - QPoint(w / 2, h / 2), QSize(w, h));
}

void WindowOverview::open(QScreen *target, const QString &app) {
    if (!target)
        target = QGuiApplication::primaryScreen();
    if (!target)
        return;
    m_filter = QDir::fromNativeSeparators(
        app == "builtin:settings" ? QCoreApplication::applicationFilePath() : app);
    if (m_stage) {
        m_stageScreen = target;
        m_stageRight = stageUsesRightEdge(target);
        m_stageBounds = stageBounds(target);
        present(m_stageBounds, false);
#ifdef Q_OS_WIN
        SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
#endif
        animateStageVisibility(true);
    } else {
        m_overviewScreen = target;
        present(overviewGeometry(target));
    }
    synchronize();
}
void WindowOverview::synchronize() {
    auto previous = std::exchange(m_entries, {});
    const auto hoveredWindow = m_stage && m_hover >= 0 && m_hover < previous.size()
        ? previous[m_hover].window.id : 0;
    auto list = m_stage ? QVector<DesktopWindow>{} : m_model->windows();
    auto *p = ShellPreferences::instance();
    if (!m_stage && p->value("shell/overview/recent", true).toBool())
        std::stable_sort(list.begin(), list.end(),
                         [](const auto &a, const auto &b) { return a.activated > b.activated; });
    if (!m_stage && p->value("shell/overview/group").toBool())
        std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
            return a.executable.compare(b.executable, Qt::CaseInsensitive) < 0;
        });
    const StageRowLayout stageRows = stageRowLayout(height());
    int minimizedCount = 0;
    if (m_stage) {
        const auto groups = stageVisibleGroups();
        for (const auto &group : groups)
            minimizedCount += m_model->stageWindowMinimized(group.first());
        for (const auto &group : groups) {
            const auto &w = group.first();
            auto existing = std::find_if(previous.begin(), previous.end(),
                                         [&w](const auto &entry) {
                                             return entry.window.id == w.id && entry.window.process == w.process;
                                         });
            Entry entry{w};
            entry.front.id = w.id;
            entry.front.process = w.process;
            for (qsizetype layer = 1; layer < qMin<qsizetype>(stageMaximumPileDepth, group.size()); ++layer)
                entry.behind.append(StagePreview{group[layer].id, group[layer].process});

            QSet<QString> applications;
            for (const auto &member : group) {
                const QString app = (member.userModelId.isEmpty() ? member.executable : member.userModelId)
                    .toCaseFolded();
                if (applications.contains(app))
                    continue;
                applications.insert(app);
                entry.appIcons.append(ShellIcons::stageWindowIcon(member.executable, member.icon));
                if (entry.appIcons.size() == stageMaximumPileDepth)
                    break;
            }
            if (existing != previous.end()) {
                entry.scale = existing->scale;
                entry.scaleFrom = existing->scaleFrom;
                entry.scaleTo = existing->scaleTo;
                entry.scaleVelocity = existing->scaleVelocity;
                entry.scaleFromVelocity = existing->scaleFromVelocity;
            }
            const bool samePile = existing != previous.end() && existing->behind.size() >= entry.behind.size()
                && std::equal(entry.behind.cbegin(), entry.behind.cend(), existing->behind.cbegin(),
                              [](const auto &a, const auto &b) {
                                  return a.id == b.id && a.process == b.process;
                              });
            if (samePile) {
                std::swap(entry.front, existing->front);
                for (qsizetype layer = 0; layer < entry.behind.size(); ++layer)
                    std::swap(entry.behind[layer], existing->behind[layer]);
            }
            const QSize frontSize = stageWindowLayoutSize(w);
            entry.front.sourceSizeDirty |= entry.front.layoutSize != frontSize;
            entry.front.layoutSize = frontSize;
            entry.front.icon = w.icon;
            for (qsizetype layer = 0; layer < entry.behind.size(); ++layer) {
                auto &part = entry.behind[layer];
                const QSize layoutSize = stageWindowLayoutSize(group[layer + 1]);
                part.sourceSizeDirty |= part.layoutSize != layoutSize;
                part.layoutSize = layoutSize;
                part.icon = group[layer + 1].icon;
            }
            m_entries.append(std::move(entry));
        }
    }
    for (const auto &w : list) {
        if (!m_filter.isEmpty() && QDir::fromNativeSeparators(w.executable).compare(m_filter, Qt::CaseInsensitive) != 0)
            continue;
        if (!p->value("shell/overview/allDisplays", true).toBool()) {
#ifdef Q_OS_WIN
            if (MonitorFromWindow(reinterpret_cast<HWND>(w.id), MONITOR_DEFAULTTONEAREST) !=
                MonitorFromWindow(reinterpret_cast<HWND>(winId()), MONITOR_DEFAULTTONEAREST))
                continue;
#endif
        }
        quintptr thumbnail = 0;
        for (auto &entry : previous)
            if (entry.window.id == w.id) {
                thumbnail = std::exchange(entry.thumbnail, 0);
                break;
            }
        m_entries.append({w, {}, {}, thumbnail});
        if (m_entries.size() >= 30)
            break;
    }
    const int count = m_entries.size();
    const int columns =
        m_stage ? 1 : qMax(1, qMin(5, qCeil(qSqrt(count * width() / qreal(qMax(1, height()))))));
    const int rows = qMax(1, (count + columns - 1) / columns);
    constexpr qreal top = 65;
    const qreal cellW = (width() - 32.) / columns;
    const qreal cellH = qMin((height() - top - 24.) / rows, 240.);
    m_hits.clear();
    if (m_stage)
        m_hover = -1;
    const int reflowDuration = m_stageRequested ? ShellMotion::duration("motion.windowOpenMs", .6) : 0;
    bool retargetRows = false;
    for (int i = 0; i < count; ++i) {
        auto &e = m_entries[i];
        if (m_stage) {
            setStageEntryGeometry(e, stageRows, i, count, minimizedCount);
            if (reflowDuration) {
                const auto old = std::find_if(previous.cbegin(), previous.cend(), [&e](const Entry &entry) {
                    return entry.window.id == e.window.id && entry.window.process == e.window.process;
                });
                if (old != previous.cend()) {
                    const qreal delta = old->tile.top() - e.tile.top();
                    retargetRows |= !qFuzzyIsNull(delta);
                    e.rowOffset = old->rowOffset + delta;
                    e.rowFrom = old->rowFrom;
                }
            }
        } else {
            e.tile = QRectF(16 + (i % columns) * cellW, top + (i / columns) * cellH,
                           cellW - 10, cellH - 10);
            e.preview = e.tile.adjusted(8, 8, -8, -33);
        }
        addHit(e.tile, "window:" + QString::number(e.window.id), e.window.title,
               [this, id = e.window.id] { activateEntry(id); });
    }
    if (!m_stage)
        addHit(QRectF(width() - 48, 18, 30, 30), "closeOverview", QStringLiteral("关闭调度中心"),
               [this] { hide(); });
    setProperty("overviewWindowCount", m_entries.size());
    if (m_stage) {
        if (retargetRows) {
            m_stageRows.stop();
            for (auto &entry : m_entries)
                entry.rowFrom = entry.rowOffset;
            {
                const QSignalBlocker configuring(&m_stageRows);
                m_stageRows.setDuration(reflowDuration);
                m_stageRows.setCurrentTime(0);
            }
            m_stageRows.start();
        } else if (!reflowDuration) {
            m_stageRows.stop();
        }
        updateStagePresentation();
        const int hit = hitAt(mapFromGlobal(QCursor::pos()));
        // A replacement in the same row should not inherit hover from the window that left.
        if (hit >= 0 && hit < m_entries.size() && m_entries[hit].window.id == hoveredWindow)
            setHoveredHit(hit);
        retargetStageFeedback();
    } else {
        updateThumbnails();
        update();
    }
    // Configure replacement DWM thumbnails before dropping the old surfaces.
    for (auto &entry : previous) {
        unregisterPreview(entry.thumbnail);
        entry.front.release();
        for (auto &preview : entry.behind)
            preview.release();
    }
}

QTransform WindowOverview::stageTileTransform(const Entry &entry) const {
    const QPointF pivot(m_stageRight ? entry.tile.right() : entry.tile.left(), entry.tile.center().y());
    QTransform transform;
    transform.translate(stageOffset() + pivot.x(), pivot.y() + entry.rowOffset);
    transform.scale(entry.scale, entry.scale);
    transform.translate(-pivot.x(), -pivot.y());
    return transform;
}

bool WindowOverview::stageSelectionLocked() const {
    return m_stageSelection.isValid() && m_stageSelection.elapsed() < DesktopWindowMotion::stageSwitchInputBlockMs();
}

void WindowOverview::activateEntry(quintptr id) {
    if (!m_stage) {
        hide();
        m_model->activate(id);
        return;
    }
    const auto entry = std::find_if(m_entries.cbegin(), m_entries.cend(),
                                    [id](const auto &item) { return item.window.id == id; });
    if (entry == m_entries.cend() || DesktopWindowMotion::stageRestorePreviewVisible(id))
        return;
    auto cycle = m_model->stageWindowCycle(id);
    quintptr selected = id;
    const bool continuingCycle = cycle.size() > 1 && m_stageCycleClock.isValid()
        && m_stageCycleClock.elapsed() < stageClickCycleTimeoutMs
        && cycle.contains(m_lastStageCycleWindow) && m_stageCycle.contains(id);
    if (continuingCycle) {
        m_stageCycle.removeIf([&cycle](quintptr candidate) { return !cycle.contains(candidate); });
        const auto current = m_stageCycle.indexOf(m_lastStageCycleWindow);
        if (current >= 0 && !m_stageCycle.isEmpty())
            selected = m_stageCycle[(current + 1) % m_stageCycle.size()];
    } else {
        m_stageCycle = std::move(cycle);
    }
    const QRect restoreBounds = continuingCycle
        ? m_model->stageCycleBounds(selected, m_lastStageCycleWindow) : QRect{};
    if (activateStageWindow(selected, *entry, restoreBounds)) {
        m_stageCycleClock.restart();
        m_lastStageCycleWindow = selected;
    }
}

bool WindowOverview::activateStageWindow(quintptr selected, const Entry &entry, const QRect &restoreBounds) {
    const StagePreview *preview = &entry.front;
    if (selected != entry.front.id) {
        const auto layer = std::find_if(entry.behind.cbegin(), entry.behind.cend(),
                                        [selected](const auto &part) { return part.id == selected; });
        preview = layer == entry.behind.cend() ? nullptr : &*layer;
    }
    const auto transform = stageTileTransform(entry);
    const auto motionSlices = [&](const StagePreview &part, int depth) {
        auto slices = stageMotionSlices(part.slices);
        if (!part.layoutSize.isEmpty() && std::none_of(slices.cbegin(), slices.cend(),
                [](const auto &slice) { return !slice.destination.isEmpty(); })) {
            slices = stageMotionSlices(stagePreviewSlices(stagePreviewLayout(entry, part, depth),
                                                         part.layoutSize, transform));
        }
        return slices;
    };
    const int depth = !preview || preview == &entry.front ? 0 : int(preview - entry.behind.constData()) + 1;
    const auto slices = preview ? motionSlices(*preview, depth) : DesktopWindowMotion::StagePreviewSlices{};
    QList<QPair<quintptr, DesktopWindowMotion::StagePreviewSlices>> companions;
    if (!slices.isEmpty()) {
        auto remaining = m_model->stageGroup(selected);
        remaining.remove(selected);
        remaining.remove(entry.front.id);
        for (const auto &layer : entry.behind)
            remaining.remove(layer.id);
        for (auto it = m_model->windows().crbegin(); it != m_model->windows().crend(); ++it) {
            if (!remaining.contains(it->id))
                continue;
            StagePreview part;
            part.layoutSize = stageWindowLayoutSize(*it);
            companions.append({it->id, motionSlices(part, int(entry.behind.size()))});
        }
        for (int layer = int(entry.behind.size()) - 1; layer >= 0; --layer)
            if (entry.behind[layer].id != selected)
                companions.append({entry.behind[layer].id, motionSlices(entry.behind[layer], layer + 1)});
        if (entry.front.id != selected)
            companions.append({entry.front.id, motionSlices(entry.front, 0)});
    }
    const auto previousSource = std::exchange(m_stageRestoreSource, selected);
    if (!m_model->activateFromStage(selected, slices, stageExitTargets(selected), restoreBounds, companions)) {
        m_stageRestoreSource = previousSource;
        return false;
    }
    m_stageRestoreSource = DesktopWindowMotion::stageRestorePreviewVisible(selected) ? selected : 0;
    if (m_stageRestoreSource)
        m_stageSelection.start();
    updateStageThumbnails();
    return true;
}

DesktopWindowMotion::StagePreviewSlices WindowOverview::stageMotionSlices(
    const std::array<PreviewSlice, stagePreviewSliceCount> &slices) const {
    QList<DesktopWindowMotion::StagePreviewSlice> preview;
    const qreal dpr = devicePixelRatioF();
    const QPoint origin = mapToGlobal(QPoint());
    for (const auto &slice : slices) {
        const QRectF destination(QPointF(slice.destination.topLeft()) / dpr + origin,
                                 QSizeF(slice.destination.size()) / dpr);
        preview.append({QRectF(slice.source), slice.destination.isEmpty() ? QRectF() : destination});
    }
    return preview;
}

QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> WindowOverview::stageExitTargets(quintptr selected) const {
    const auto display = stageDisplay();
    if (!isVisible() || m_stageProgress <= 0 || m_model->stageDesktopVisible(display))
        return {};
    const auto outgoing = m_model->stageGroup(m_model->stageSelection(display));
    if (outgoing.isEmpty() || outgoing.contains(selected))
        return {};
    const auto groups = stageVisibleGroups(selected);
    const auto rows = stageRowLayout(height());
    const int count = groups.size();
    const int minimizedCount = std::count_if(groups.cbegin(), groups.cend(), [this](const auto &group) {
        return m_model->stageWindowMinimized(group.first());
    });
    const auto motion = QTransform::fromTranslate(stageOffset(), 0);
    QHash<quintptr, DesktopWindowMotion::StagePreviewSlices> targets;
    for (int index = 0; index < count; ++index) {
        const auto &group = groups[index];
        if (std::none_of(group.cbegin(), group.cend(), [&outgoing](const auto &window) {
            return outgoing.contains(window.id);
        }))
            continue;
        Entry entry{group.first()};
        setStageEntryGeometry(entry, rows, index, count, minimizedCount);
        const int layers = qMin<int>(group.size(), stageMaximumPileDepth);
        entry.behind.resize(layers - 1);
        for (int layer = 0; layer < group.size(); ++layer) {
            const auto &window = group[layer];
            const int depth = qMin(layer, layers - 1);
            StagePreview preview;
            preview.layoutSize = stageWindowLayoutSize(window);
            preview.sourceSize = preview.layoutSize;
            const auto layout = stagePreviewLayout(entry, preview, depth);
            if (outgoing.contains(window.id) && !preview.sourceSize.isEmpty())
                targets.insert(window.id, stageMotionSlices(stagePreviewSlices(layout, preview.sourceSize, motion)));
        }
    }
    return targets;
}

void WindowOverview::retargetStageFeedback() {
    bool changed = false;
    for (int i = 0; i < m_entries.size(); ++i) {
        auto &entry = m_entries[i];
        const qreal distance = m_pressedStageWindow == entry.window.id ? -stageInteractionDistance
            : i == m_hover ? stageInteractionDistance : 0.;
        const qreal width = entry.tile.width();
        const qreal target = qMax(width / 2, width + distance) / width;
        changed |= entry.scaleTo != target;
        entry.scaleTo = target;
    }
    if (!changed)
        return;

    m_stageFeedback.stop();
    const bool animate = ShellMotion::duration("motion.windowOpenMs") > 0;
    for (auto &entry : m_entries) {
        entry.scaleFrom = entry.scale;
        entry.scaleFromVelocity = entry.scaleVelocity;
        if (!animate) {
            entry.scale = entry.scaleTo;
            entry.scaleVelocity = 0.;
        }
    }
    if (animate)
        m_stageFeedback.start();
    else
        updateStagePresentation();
}

void WindowOverview::updateStagePresentation(bool deferNativeUpdate) {
    const qreal offset = stageOffset();
    for (int i = 0; i < m_entries.size(); ++i) {
        const auto &entry = m_entries[i];
        const auto transform = stageTileTransform(entry);
        m_hits[i].rect = entry.tile.translated(offset, entry.rowOffset).united(transform.mapRect(entry.tile));
    }
    if (deferNativeUpdate)
        m_stagePresentationPending = true;
    else
        commitStagePresentation();
    update();
}

void WindowOverview::commitStagePresentation() {
    m_stagePresentationPending = false;
    synchronizeInputRegion();
    updateStageThumbnails();
}

WindowOverview::StageRowLayout WindowOverview::stageRowLayout(int availableHeight) {
    const qreal scale = ShellPreferences::instance()->scale(ShellPreferences::stageScaleKey);
    const qreal maximumTileHeight = stageMaximumTileHeight * scale;
    const int rows = qBound(stageMinimumRows,
                            qRound((availableHeight - stageTileGap) / (maximumTileHeight + stageTileGap)),
                            stageMaximumRows);
    const qreal gapRoom = (availableHeight - stageAbsoluteMinimumTileHeight * rows) / (rows + 1);
    const qreal gap = qBound(0., gapRoom, qreal(stageTileGap));
    const qreal height = qMin(maximumTileHeight, (availableHeight - (rows + 1) * gap) / rows);
    return {rows, height, gap};
}

QVector<QVector<DesktopWindow>> WindowOverview::stageVisibleGroups(std::optional<quintptr> incoming) const {
    auto groups = m_model->recentStageGroupsForDisplay(stageDisplay(), incoming);
    const auto rows = stageRowLayout(height());
    if (groups.size() <= rows.capacity)
        return groups;
    const int normal = std::find_if(groups.cbegin(), groups.cend(), [this](const auto &group) {
        return m_model->stageWindowMinimized(group.first());
    }) - groups.cbegin();
    if (normal == 0 || normal == groups.size()) {
        groups.resize(rows.capacity);
        return groups;
    }
    const int minimized = qMin<int>(groups.size() - normal,
                                    qMax(rows.capacity / 2, rows.capacity - normal));
    groups.resize(normal + minimized);
    const int excess = groups.size() - rows.capacity;
    if (excess > 0)
        groups.remove(normal - excess, excess);
    return groups;
}

void WindowOverview::setStageEntryGeometry(Entry &entry, const StageRowLayout &rows,
                                           int index, int count, int minimizedCount) const {
    const qreal pitch = rows.height + rows.gap;
    const qreal occupied = count * pitch - rows.gap;
    const qreal first = minimizedCount == count
        ? height() - occupied - 2 * rows.gap : (height() - occupied) / 2;
    const qreal top = first + index * pitch;
    entry.tile = QRectF(stageEdgeInset, qMax(0., top),
                        qMax(1, width() - 2 * stageEdgeInset), rows.height);
    const qreal insetScale = qMin(1., qMin(entry.tile.width() / 42., entry.tile.height() / 46.));
    entry.preview = entry.tile.adjusted((m_stageRight ? 12 : 0) * insetScale, 9 * insetScale,
                                        -(m_stageRight ? 0 : 12) * insetScale, -14 * insetScale);
}

QRectF WindowOverview::stagePileFrame(const Entry &entry, int depth) const {
    const qreal spacing = qMin(stagePileSpacing, entry.preview.width() / (entry.behind.size() + 2));
    const qreal scale = 1 - stageStackDepthStep * depth;
    const qreal width = (entry.preview.width() - spacing * entry.behind.size()) * scale;
    const qreal height = entry.preview.height() * scale;
    const qreal x = m_stageRight ? entry.preview.right() - spacing * depth - width
                                : entry.preview.left() + spacing * depth;
    return QRectF(x, entry.preview.center().y() - height / 2, width, height);
}

qreal WindowOverview::stagePerspectiveDistance(QSize displaySize) {
    struct Sample { qreal area; qreal distance; };
    constexpr Sample samples[] = {
        {1440. * 900, -1475.},
        {1592. * 982, -1550.},
        {1728. * 1117, -1750.},
        {2560. * 1440, -3000.}
    };
    const qreal area = qreal(displaySize.width()) * displaySize.height();
    if (displaySize.isEmpty() || area <= samples[0].area)
        return samples[0].distance;
    for (int i = 1; i < int(std::size(samples)); ++i) {
        const auto &upper = samples[i];
        if (area <= upper.area) {
            const auto &lower = samples[i - 1];
            const qreal fraction = (area - lower.area) / (upper.area - lower.area);
            return lower.distance + fraction * (upper.distance - lower.distance);
        }
    }
    return samples[std::size(samples) - 1].distance;
}

WindowOverview::StagePreviewLayout WindowOverview::stagePreviewLayout(const QRectF &frame,
                                                                      const QSize &sourceSize,
                                                                      qreal preferredHeight,
                                                                      qreal displayHeight, int depth,
                                                                      qreal perspectiveDistance) {
    if (frame.isEmpty())
        return {};
    QSizeF size = frame.size();
    if (!sourceSize.isEmpty()) {
        const qreal relativeHeight = preferredHeight * sourceSize.height() / displayHeight;
        const qreal scale = ShellPreferences::instance()->scale(ShellPreferences::stageScaleKey);
        const qreal targetHeight = qBound(stagePreferredMinimumItemHeight * scale, relativeHeight,
                                          stageMaximumTileHeight * scale)
                                   * (1 - stageStackDepthStep * depth);
        size = sourceSize;
        size.scale(QSizeF(frame.width(), qMin(frame.height(), targetHeight)), Qt::KeepAspectRatio);
    }
    const QRectF plane(QPointF(-size.width() / 2, -size.height() / 2), size);
    // Fit the yaw to the strip footprint. Dividing out the horizontal foreshortening
    // preserves the layout width while the two sides still have different depths.
    const qreal perspective = perspectiveDistance == 0 ? 0.
        : qTan(qDegreesToRadians(stagePileRotation)) / perspectiveDistance;
    const QTransform camera(1, 0, perspective, 0, 1, 0, 0, 0, 1);
    const QRectF bounds = camera.mapRect(plane);
    const qreal fit = qMin(1., qMin(frame.width() / bounds.width(), frame.height() / bounds.height()));
    const QPointF position = frame.center() - bounds.center() * fit;
    return {plane, camera * QTransform::fromScale(fit, fit)
                   * QTransform::fromTranslate(position.x(), position.y())};
}

WindowOverview::StagePreviewLayout WindowOverview::stagePreviewLayout(const Entry &entry,
                                                                      const StagePreview &preview,
                                                                      int depth, bool settled) const {
    const QSize displaySize = screen()->geometry().size();
    const qreal displayHeight = displaySize.height() * devicePixelRatioF();
    const auto pile = stagePileFrame(entry, depth);
    const qreal flat = settled ? qreal(m_stageFlattened) : qBound(0., m_stageProjection.position, 1.);
    const qreal distance = flat == 1. ? 0. : stagePerspectiveDistance(displaySize) / (1. - flat);
    // The DWM thumbnail can report a different crop while its source is being
    // minimized. Keep the preview and badge anchored to the retained window size.
    const QSize layoutSize = preview.layoutSize.isEmpty() ? preview.sourceSize : preview.layoutSize;
    auto result = stagePreviewLayout(pile, layoutSize, entry.tile.height(),
                                     qMax(1., displayHeight), depth, m_stageRight ? distance : -distance);
    if (!result.frame.isEmpty()) {
        // Match the measured width change between the regular and flattened previews.
        const qreal visibility = settled ? 1. : m_stageProgress;
        const qreal tiltedWidth = qMin(1., stagePerspectiveWidthRatio + .15 * (1. - visibility));
        const qreal widthScale = tiltedWidth + (1. - tiltedWidth) * flat;
        result.projection *= QTransform::fromScale(widthScale, 1.);
        const QRectF bounds = result.projection.mapRect(result.frame);
        const qreal offset = m_stageRight ? pile.right() - bounds.right() : pile.left() - bounds.left();
        result.projection *= QTransform::fromTranslate(offset, 0.);
    }
    return result;
}

std::array<WindowOverview::PreviewSlice, WindowOverview::stagePreviewSliceCount>
WindowOverview::stagePreviewSlices(const StagePreviewLayout &layout, QSize sourceSize, const QTransform &motion) const {
    const QRectF viewport(QPointF(0, 0), size());
    std::array<PreviewSlice, stagePreviewSliceCount> slices{};
    if (layout.frame.isEmpty() || sourceSize.isEmpty())
        return slices;
    const auto transform = layout.projection * motion;
    const qreal dpr = devicePixelRatioF();
    const qreal width = layout.frame.width();
    const qreal extent = stageCornerExtent(layout.frame);
    const qreal sx = sourceSize.width() / width;
    const qreal sy = sourceSize.height() / layout.frame.height();
    constexpr int edgeSlices = 2;
    constexpr int middleSlices = stagePreviewSliceCount - 2 * edgeSlices;
    // Allocate independent slices to the corners so rounding does not depend on window width.
    const auto boundary = [width, extent](int index) {
        if (index <= edgeSlices)
            return extent * index / edgeSlices;
        if (index >= stagePreviewSliceCount - edgeSlices)
            return width - extent * (stagePreviewSliceCount - index) / edgeSlices;
        return extent + (width - 2 * extent) * (index - edgeSlices) / middleSlices;
    };
    for (int i = 0; i < stagePreviewSliceCount; ++i) {
        auto &destination = slices[i].destination;
        auto &source = slices[i].source;
        const qreal planeLeft = boundary(i);
        const qreal planeRight = boundary(i + 1);
        const qreal left = layout.frame.left() + planeLeft;
        const qreal right = layout.frame.left() + planeRight;
        const qreal center = (planeLeft + planeRight) / 2;
        const qreal middle = layout.frame.left() + center;
        const qreal inset = stageCornerInset(qMin(center, width - center), extent);
        const QPointF top = transform.map(QPointF(middle, layout.frame.top() + inset));
        const QPointF bottom = transform.map(QPointF(middle, layout.frame.bottom() - inset));
        const QRectF projected(QPointF(transform.map(QPointF(left, 0)).x(), top.y()),
                               QPointF(transform.map(QPointF(right, 0)).x(), bottom.y()));
        const QRectF visible = projected.intersected(viewport);
        if (!visible.isEmpty()) {
            const int x = qRound(visible.left() * dpr), y = qRound(visible.top() * dpr);
            destination = QRect(x, y, qRound(visible.right() * dpr) - x,
                                qRound(visible.bottom() * dpr) - y);
            const auto sourceX = [&](qreal x) {
                const qreal fraction = (x - projected.left()) / projected.width();
                return qRound((planeLeft + (planeRight - planeLeft) * fraction) * sx);
            };
            const int u = sourceX(visible.left());
            const int v = qRound((inset + (visible.top() - projected.top()) / projected.height()
                                 * (layout.frame.height() - 2 * inset)) * sy);
            const int uEnd = sourceX(visible.right());
            const int vEnd = qRound((inset + (visible.bottom() - projected.top()) / projected.height()
                                    * (layout.frame.height() - 2 * inset)) * sy);
            source = QRect(u, v, uEnd - u, vEnd - v);
            if (source.isEmpty() || destination.isEmpty())
                source = destination = {};
        }
    }
    return slices;
}

void WindowOverview::updateStageThumbnails() {
    const auto exits = DesktopWindowMotion::stageMotionPreviewSources();
    const bool newTransition = !(exits - m_stageExitSources).isEmpty();
    const auto completedExits = m_stageExitSources - exits;
    m_stageExitSources = exits;
    if (completedExits.contains(m_stageRestoreSource)) {
        m_stageRestoreSource = 0;
        m_stageSelection.invalidate();
    }
    if (isVisible() && !m_stageExitSources.isEmpty()) {
        if (!m_stageExitHandoff.isActive())
            m_stageExitHandoff.start(activeDisplayInterval());
    } else {
        m_stageExitHandoff.stop();
    }
    for (auto &entry : m_entries) {
        const auto motion = stageTileTransform(entry);
        for (int depth = int(entry.behind.size()); depth > 0; --depth) {
            auto &preview = entry.behind[depth - 1];
            preview.sourceSizeDirty |= completedExits.contains(preview.id);
            updateStageThumbnail(preview, entry, depth, motion);
        }
        entry.front.sourceSizeDirty |= completedExits.contains(entry.front.id);
        updateStageThumbnail(entry.front, entry, 0, motion);
    }
    updateStageBadges();
    if (newTransition || !completedExits.isEmpty()) {
        if (m_stageBadges->isVisible()) {
            m_stageBadges->raise();
            if (!completedExits.isEmpty()) {
                m_stageBadges->repaint();
                DesktopWindowMotion::releaseLandedStageBadges(completedExits);
            }
        }
        DesktopWindowMotion::raiseStageMotionBadges();
    }
}

bool WindowOverview::stagePreviewInMotion(quintptr id) const {
    return id == m_stageRestoreSource || id == m_draggedStageWindow || m_stageExitSources.contains(id);
}

void WindowOverview::updateStageBadges() {
    QList<StageBadgeLayer::Badge> badges;
    static const QImage fallback(QStringLiteral(":/desktop/application.png"));
    for (const auto &entry : m_entries) {
        const auto front = stagePreviewLayout(entry, entry.front, 0);
        if (front.frame.isEmpty() || stagePreviewInMotion(entry.front.id))
            continue;
        const QRectF bounds = front.projection.mapRect(front.frame);
        const QRectF firstIcon = DesktopWindowMotion::stageBadgeRect(bounds, m_stageRight);
        const qreal spacing = entry.appIcons.size() == 3 ? -22. : -4.;
        const qreal step = (m_stageRight ? -1 : 1) * (firstIcon.width() + spacing);
        const auto motion = stageTileTransform(entry);
        for (qsizetype index = 0; index < entry.appIcons.size(); ++index) {
            const QRectF icon = firstIcon.translated(index * step, 0);
            const auto &image = entry.appIcons[index];
            badges.append({motion.mapRect(icon), image.isNull() ? fallback : image});
        }
    }
    m_stageBadges->present(std::move(badges), isVisible() ? rect() : QRect{},
                           stageDropOutline(), m_stageDropProgress);
}

void WindowOverview::updateStageThumbnail(StagePreview &preview, const Entry &entry, int depth,
                                         const QTransform &motion) {
#ifdef Q_OS_WIN
    const QRectF frame = stagePileFrame(entry, depth);
    if (frame.isEmpty())
        return;
    const QRectF viewport(QPointF(0, 0), size());
    const bool renderPreview = isVisible() && !stagePreviewInMotion(preview.id);
    if (!preview.slices.front().thumbnail) {
        if (!renderPreview || !viewport.intersects(motion.mapRect(frame)))
            return;
        const auto destination = reinterpret_cast<HWND>(winId());
        const auto source = reinterpret_cast<HWND>(preview.id);
        for (auto &slice : preview.slices) {
            HTHUMBNAIL handle = nullptr;
            if (FAILED(DwmRegisterThumbnail(destination, source, &handle))) {
                preview.release();
                return;
            }
            slice.thumbnail = reinterpret_cast<quintptr>(handle);
        }
    }

    if (renderPreview && (preview.sourceSizeDirty || preview.sourceSize.isEmpty())) {
        SIZE native{};
        const auto first = reinterpret_cast<HTHUMBNAIL>(preview.slices.front().thumbnail);
        if (SUCCEEDED(DwmQueryThumbnailSourceSize(first, &native)) && native.cx > 0 && native.cy > 0) {
            preview.sourceSize = QSize(native.cx, native.cy);
            preview.sourceSizeDirty = false;
        }
    }
    const auto slices = renderPreview
        ? stagePreviewSlices(stagePreviewLayout(entry, preview, depth), preview.sourceSize, motion)
        : std::array<PreviewSlice, stagePreviewSliceCount>{};
    for (int i = 0; i < stagePreviewSliceCount; ++i) {
        auto &slice = preview.slices[i];
        const auto &destination = slices[i].destination;
        const auto &source = slices[i].source;
        if (source == slice.source && destination == slice.destination)
            continue;
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_VISIBLE;
        if (!destination.isEmpty()) {
            properties.dwFlags |= DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE |
                                  DWM_TNP_SOURCECLIENTAREAONLY;
            properties.rcSource = {source.x(), source.y(), source.x() + source.width(),
                                   source.y() + source.height()};
            properties.rcDestination = {destination.x(), destination.y(),
                                        destination.x() + destination.width(),
                                        destination.y() + destination.height()};
            properties.fVisible = TRUE;
        }
        if (SUCCEEDED(DwmUpdateThumbnailProperties(reinterpret_cast<HTHUMBNAIL>(slice.thumbnail),
                                                   &properties))) {
            slice.source = source;
            slice.destination = destination;
        }
    }
#endif
}

void WindowOverview::updateThumbnails() {
    if (m_stage) {
        updateStageThumbnails();
        return;
    }
#ifdef Q_OS_WIN
    const auto destination = reinterpret_cast<HWND>(winId());
    const qreal dpr = devicePixelRatioF();
    for (auto &entry : m_entries) {
        if (entry.preview.isEmpty()) {
            unregisterPreview(entry.thumbnail);
            continue;
        }
        if (!entry.thumbnail) {
            HTHUMBNAIL thumbnail = nullptr;
            if (SUCCEEDED(DwmRegisterThumbnail(destination, reinterpret_cast<HWND>(entry.window.id), &thumbnail)))
                entry.thumbnail = reinterpret_cast<quintptr>(thumbnail);
        }
        if (!entry.thumbnail)
            continue;
        const auto thumbnail = reinterpret_cast<HTHUMBNAIL>(entry.thumbnail);
        QRectF rect = entry.preview;
        SIZE native{};
        DwmQueryThumbnailSourceSize(thumbnail, &native);
        if (native.cx > 0 && native.cy > 0) {
            const qreal ratio = qMin(rect.width() / native.cx, rect.height() / native.cy);
            const QSizeF fit(native.cx * ratio, native.cy * ratio);
            rect = QRectF(rect.center() - QPointF(fit.width() / 2, fit.height() / 2), fit);
        }
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_VISIBLE;
        if (isVisible() && rect.intersects(QRectF(this->rect()))) {
            properties.dwFlags |= DWM_TNP_RECTDESTINATION | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
            properties.rcDestination = {qRound(rect.left() * dpr), qRound(rect.top() * dpr),
                                        qRound(rect.right() * dpr), qRound(rect.bottom() * dpr)};
            properties.fVisible = TRUE;
            properties.opacity = 255;
            properties.fSourceClientAreaOnly = TRUE;
        }
        DwmUpdateThumbnailProperties(thumbnail, &properties);
    }
#endif
}
void WindowOverview::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (!m_stage) {
        label(p, QRectF(25, 16, width() - 80, 34),
              m_filter.isEmpty() ? QStringLiteral("调度中心")
              : m_filter.compare(QCoreApplication::applicationFilePath(), Qt::CaseInsensitive) == 0
                  ? QGuiApplication::applicationDisplayName()
                  : QFileInfo(m_filter).completeBaseName(),
              24, true);
        glyph(p, QRectF(width() - 48, 18, 30, 30), "close");
    }
    if (m_entries.isEmpty() && !m_stage)
        label(p, rect(), QStringLiteral("没有可显示的应用窗口"), 20, false, mutedInk(),
              Qt::AlignCenter);
    for (int i = 0; i < m_entries.size(); ++i) {
        const auto &e = m_entries[i];
        if (m_stage) {
            p.save();
            p.setWorldTransform(stageTileTransform(e), true);
            for (int depth = int(e.behind.size()); depth >= 0; --depth) {
                const auto &preview = depth ? e.behind[depth - 1] : e.front;
                if (stagePreviewInMotion(preview.id))
                    continue;
                const auto layout = stagePreviewLayout(e, preview, depth);
                if (layout.frame.isEmpty())
                    continue;
                const QPainterPath silhouette = layout.projection.map(stagePreviewContour(layout.frame));
                // Strip shadows follow the projected window silhouettes, including the windows behind the front one.
                p.save();
                p.translate(0., 2.);
                p.setBrush(Qt::NoBrush);
                for (int width : {8, 6, 4, 2}) {
                    p.setPen(QPen(QColor(0, 0, 0, width > 4 ? 15 : 24), width,
                                  Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    p.drawPath(silhouette);
                }
                p.restore();
                const bool dark = ShellPreferences::instance()->dark();
                p.setPen(QPen(dark ? QColor(255, 255, 255, 40) : QColor(0, 0, 0, 28),
                             1. / devicePixelRatioF()));
                p.setBrush(dark ? QColor(28, 28, 31, 220) : QColor(243, 243, 246, 230));
                p.drawPath(silhouette);
                if (!depth && m_stageDropRow == e.window.id && m_stageDropRow != m_draggedStageWindow) {
                    QColor border = ink();
                    border.setAlpha(100);
                    p.strokePath(silhouette, QPen(border, 1.5));
                }
                if (!preview.slices.front().thumbnail) {
                    static const QImage fallback(QStringLiteral(":/desktop/application.png"));
                    const auto &icon = preview.icon.isNull() ? fallback : preview.icon;
                    const QRectF bounds = silhouette.boundingRect();
                    const qreal extent = qMin(36., qMin(bounds.width(), bounds.height()) * .5);
                    p.drawImage(QRectF(bounds.center() - QPointF(extent / 2, extent / 2),
                                       QSizeF(extent, extent)), icon);
                }
            }
            p.restore();
            continue;
        }
        p.setPen(QColor(230, 249, 255, i == m_hover || i == m_keyboard ? 100 : 30));
        p.setBrush(QColor(195, 225, 240, i == m_hover ? 33 : 17));
        p.drawRoundedRect(e.tile, 12, 12);
        if (!e.thumbnail) {
            QRectF icon(e.preview.center().x() - 22, e.preview.center().y() - 22, 44, 44);
            p.drawImage(icon, e.window.icon.isNull() ? QImage(":/desktop/application.png")
                                                     : e.window.icon);
        }
        QFont f = font();
        f.setPixelSize(m_stage ? 10 : 12);
        const QString text =
            QFontMetrics(f).elidedText(e.window.title, Qt::ElideRight, e.tile.width() - 12);
        label(p, QRectF(e.tile.x() + 6, e.tile.bottom() - 27, e.tile.width() - 12, 22), text,
              m_stage ? 10 : 12, true, {}, Qt::AlignCenter);
    }
}
void WindowOverview::hideEvent(QHideEvent *e) {
    m_stagePresentationPending = false;
    m_stageExitHandoff.stop();
    m_stageExitSources.clear();
    if (m_stageBadges)
        m_stageBadges->hide();
    m_stageProjectionAnimation.stop();
    m_stageProjection = {};
    m_stageFlattened = false;
    m_stageVisibility.stop();
    m_stageFeedback.stop();
    m_stageRows.stop();
    m_stageRequested = false;
    m_stageRevealedAtEdge = false;
    m_stageProgress = 0.;
    m_stageVelocity = 0.;
    m_pressedStageWindow = 0;
    m_stageDropAnimation.stop();
    m_stageDropWindow = 0;
    m_stageDropProgress = 0.;
    m_stageDropFrame = {};
    m_stageDragReturn.stop();
    m_stageDragBadges.reset();
    m_stageDrag.reset();
    m_draggedStageWindow = m_stageDropRow = m_stageDragLanding = 0;
    m_stageCycleClock.invalidate();
    for (auto &entry : m_entries) {
        entry.scale = entry.scaleFrom = entry.scaleTo = 1.;
        entry.scaleVelocity = entry.scaleFromVelocity = 0.;
        entry.rowOffset = entry.rowFrom = 0.;
    }
    releaseThumbnails();
    ShellSurface::hideEvent(e);
}
void WindowOverview::resizeEvent(QResizeEvent *e) {
    ShellSurface::resizeEvent(e);
    if (m_stage)
        setGlassObjectVisible(0, false);
    if (isVisible())
        synchronize();
}
bool WindowOverview::event(QEvent *event) {
    if (m_stage && event->type() == QEvent::UngrabMouse) {
        const auto id = std::exchange(m_pressedStageWindow, 0);
        if (id && m_stageDrag)
            animateStageDragTo(id);
        cancelPressedHit();
        retargetStageFeedback();
    }
    const bool handled = ShellSurface::event(event);
    if (event->type() == QEvent::WinIdChange && isVisible()) {
        releaseThumbnails();
        updateThumbnails();
    }
    return handled;
}
void WindowOverview::mousePressEvent(QMouseEvent *event) {
    if (m_stage && event->button() == Qt::LeftButton) {
        const int index = hitAt(event->position());
        const auto id = index >= 0 && index < m_entries.size() ? m_entries[index].window.id : 0;
        m_stagePress = event->globalPosition().toPoint();
        if (m_stageDragReturn.state() == QAbstractAnimation::Running) {
            if (id && id == m_draggedStageWindow) {
                m_stageDragReturn.stop();
                m_stageDragGrip = m_stagePress - m_stageDrag->pos();
                m_pressedStageWindow = id;
                event->accept();
                return;
            }
            finishStageDrag();
        }
        m_pressedStageWindow = id;
        setHoveredHit(index);
        retargetStageFeedback();
    }
    ShellSurface::mousePressEvent(event);
}

void WindowOverview::mouseMoveEvent(QMouseEvent *event) {
    ShellSurface::mouseMoveEvent(event);
    if (!m_stage)
        return;
    retargetStageFeedback();
    if (!m_pressedStageWindow || !(event->buttons() & Qt::LeftButton))
        return;
    const auto pointer = event->globalPosition().toPoint();
    if (!m_stageDrag && (pointer - m_stagePress).manhattanLength() >= stageInteractionDistance) {
        const auto entry = std::find_if(m_entries.cbegin(), m_entries.cend(), [this](const auto &part) {
            return part.window.id == m_pressedStageWindow;
        });
        if (entry == m_entries.cend())
            return;
        const auto layout = stagePreviewLayout(*entry, entry->front, 0);
        const auto source = stageTileTransform(*entry).mapRect(layout.projection.mapRect(layout.frame));
        const QSize extent = source.isEmpty() ? entry->preview.size().toSize() : source.size().toSize();
        m_stageDragGrip = m_stagePress - mapToGlobal(source.isEmpty() ? entry->preview.topLeft().toPoint()
                                                                   : source.topLeft().toPoint());
        m_stageDrag = std::make_unique<StageDragPreview>(entry->window,
            QRect(pointer - m_stageDragGrip, extent));
        m_stageDragBadges = std::make_unique<StageBadgeLayer>(m_stageDrag.get());
        m_stageDragIcon = entry->appIcons.value(0);
        m_draggedStageWindow = m_pressedStageWindow;
        cancelPressedHit();
        updateStageThumbnails();
    }
    if (m_stageDrag) {
        m_stageDrag->move(pointer - m_stageDragGrip);
        updateStageDragBadge();
        const int index = hitAt(event->position());
        m_stageDropRow = index >= 0 && index < m_entries.size() ? m_entries[index].window.id : 0;
        update();
    }
}

void WindowOverview::leaveEvent(QEvent *event) {
    ShellSurface::leaveEvent(event);
    if (m_stage)
        retargetStageFeedback();
}

void WindowOverview::updateStageDragBadge() {
    static const QImage fallback(QStringLiteral(":/desktop/application.png"));
    const auto bounds = DesktopWindowMotion::stageBadgeRect(m_stageDrag->rect(), m_stageRight);
    m_stageDragBadges->present({{bounds, m_stageDragIcon.isNull() ? fallback : m_stageDragIcon}},
                               bounds.toAlignedRect());
}

void WindowOverview::finishStageDrag() {
    m_stageDragReturn.stop();
    m_stageDragBadges.reset();
    m_stageDrag.reset();
    m_draggedStageWindow = m_stageDropRow = m_stageDragLanding = 0;
    updateStagePresentation();
}

QRect WindowOverview::stageDragLandingBounds() const {
    const auto target = std::find_if(m_entries.cbegin(), m_entries.cend(), [this](const auto &entry) {
        return entry.window.id == m_stageDragLanding
            || std::any_of(entry.behind.cbegin(), entry.behind.cend(),
                           [this](const auto &preview) { return preview.id == m_stageDragLanding; });
    });
    if (target == m_entries.cend())
        return {};
    const auto layer = std::find_if(target->behind.cbegin(), target->behind.cend(),
                                   [this](const auto &preview) { return preview.id == m_draggedStageWindow; });
    const bool behind = layer != target->behind.cend();
    const int depth = behind ? int(layer - target->behind.cbegin()) + 1 : 0;
    const auto layout = stagePreviewLayout(*target, behind ? *layer : target->front, depth);
    const auto bounds = stageTileTransform(*target).mapRect(layout.projection.mapRect(layout.frame));
    return bounds.translated(mapToGlobal(QPoint())).toAlignedRect();
}

void WindowOverview::animateStageDragTo(quintptr landing) {
    const int duration = ShellMotion::duration("motion.windowOpenMs", .6);
    m_stageDragLanding = landing;
    m_stageDropRow = 0;
    if (!duration || stageDragLandingBounds().isEmpty()) {
        finishStageDrag();
        return;
    }
    m_stageDragReturnFrom = m_stageDrag->geometry();
    m_stageDragReturn.stop();
    {
        const QSignalBlocker configuring(&m_stageDragReturn);
        m_stageDragReturn.setDuration(duration);
        m_stageDragReturn.setCurrentTime(0);
    }
    m_stageDragReturn.start();
}

void WindowOverview::mouseReleaseEvent(QMouseEvent *event) {
    const auto id = event->button() == Qt::LeftButton ? std::exchange(m_pressedStageWindow, 0) : 0;
    const QPoint end = event->globalPosition().toPoint();
    if (m_stage) {
        setHoveredHit(hitAt(event->position()));
        retargetStageFeedback();
    }
    const bool outsideTowardDesktop = m_stageRight ? end.x() < geometry().left() : end.x() > geometry().right();
    const int travel = m_stageRight ? m_stagePress.x() - end.x() : end.x() - m_stagePress.x();
    if (id && m_stageDrag) {
        m_stageDrag->move(end - m_stageDragGrip);
        updateStageDragBadge();
        quintptr landing = id;
        const QPoint local = mapFromGlobal(end);
        if (geometry().contains(end) && !m_entries.isEmpty()) {
            const auto target = std::min_element(m_entries.cbegin(), m_entries.cend(), [&](const auto &a, const auto &b) {
                return qAbs(a.tile.center().y() + a.rowOffset - local.y())
                     < qAbs(b.tile.center().y() + b.rowOffset - local.y());
            });
            const auto targetId = target->window.id;
            const qreal center = target->tile.center().y() + target->rowOffset;
            if (targetId != id) {
                if (qAbs(local.y() - center) < target->tile.height() * .28) {
                    if (m_model->mergeStageRows(id, targetId))
                        landing = targetId;
                } else {
                    m_model->moveStageRow(id, targetId, local.y() > center);
                }
            }
        } else if (m_stageScreen && m_stageScreen->availableGeometry().contains(end) && outsideTowardDesktop
                   && travel >= stageInteractionDistance) {
            const auto source = std::find_if(m_entries.cbegin(), m_entries.cend(), [id](const auto &entry) {
                return entry.window.id == id;
            });
            if (source != m_entries.cend()) {
                const DesktopWindowMotion::StagePreviewSlices preview{
                    {QRectF(QPointF(), stageWindowLayoutSize(source->window)), m_stageDrag->geometry()}
                };
                if (m_model->addToStageGroup(id, end, preview))
                    finishStageDrag();
            }
        }
        if (m_stageDrag)
            animateStageDragTo(landing);
        cancelPressedHit();
        event->accept();
        return;
    }
    ShellSurface::mouseReleaseEvent(event);
}

void WindowOverview::contextMenuEvent(QContextMenuEvent *e) {
    if (stageSelectionLocked() || m_stageDrag)
        return;
    const int index = hitAt(e->pos());
    if (index < 0 || index >= m_entries.size())
        return;
    const auto window = m_entries[index].window;
    auto *menu = LiquidGlassMenu::reusable(this, QStringLiteral("context"));
    if (!menu)
        return;
    auto add = [&](QString title, std::function<void()> call) {
        connect(menu->addAction(title), &QAction::triggered, menu, std::move(call));
    };
    add(QStringLiteral("显示窗口"), [this, id = window.id] { activateEntry(id); });
    add(QStringLiteral("最小化"), [this, id = window.id] { m_model->minimize(id); });
    for (const auto &pair : QList<QPair<QString, int>>{{"平铺左半屏", 1},
                                                       {"平铺右半屏", 2},
                                                       {"最大化", 3},
                                                       {"左上角", 4},
                                                       {"右上角", 5},
                                                       {"左下角", 6},
                                                       {"右下角", 7},
                                                       {"还原", 0}})
        add(pair.first,
            [this, id = window.id, layout = pair.second] { m_model->tile(id, layout); });
    if (m_stage) {
        menu->addSeparator();
        add(QStringLiteral("加入当前窗口组"), [this, id = window.id] { m_model->addToStageGroup(id); });
        add(QStringLiteral("移出窗口组"), [this, id = window.id] { m_model->removeFromStageGroup(id); });
    }
    menu->addSeparator();
    add(QStringLiteral("关闭窗口"), [this, id = window.id] { m_model->closeWindow(id); });
    menu->popupContext(e);
}

QRegion WindowOverview::popupInkFootprint() const {
    QRegion footprint;
    if (m_stage) {
        for (const auto &hit : m_hits)
            footprint += hit.rect.adjusted(-11, -5, 11, 8).toAlignedRect();
    } else {
        for (const auto &entry : m_entries)
            footprint += entry.tile.toAlignedRect();
    }
    return footprint;
}

bool WindowOverview::nativeEvent(const QByteArray &kind, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    const auto *msg = static_cast<MSG *>(message);
    if (m_stage && msg->message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &point);
        const QPointF local(point.x / devicePixelRatioF(), point.y / devicePixelRatioF());
        *result = m_stageScreen && hitAt(local) >= 0 ? HTCLIENT : HTTRANSPARENT;
        return true;
    }
#endif
    return ShellSurface::nativeEvent(kind, message, result);
}
