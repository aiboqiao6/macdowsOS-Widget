#include "windowmotion.h"
#include "shell/dock/dockminimizeprotocol.h"
#include "shell/shellmotion.h"
#include "rendering/nativewindows.h"
#include "rendering/renderdiagnostics.h"
#include "rendering/desktopcapture.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QGuiApplication>
#include <QPixmap>
#include <QPointer>
#include <QPolygonF>
#include <QScreen>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif
namespace {
constexpr qreal kPi = 3.14159265358979323846;
constexpr int kGenieTileInset = 4;
constexpr int stageRestoreStyle = 4;
constexpr int stageExitStyle = 5;
constexpr int maximizeStyle = 6;
constexpr int stageRestoreMs = DesktopWindowMotion::stageSpringSettlingMs;
constexpr qreal stageSpringResponse = .38;

int windowMotionDuration(int style) {
    if (style == stageRestoreStyle || style == stageExitStyle)
        return ShellMotion::duration("motion.windowOpenMs") > 0 ? stageRestoreMs : 0;
    if (style == maximizeStyle)
        return ShellMotion::duration("motion.windowOpenMs");
    return ShellMotion::duration(style == DesktopWindowMotion::Genie ? "motion.genieMs" : "motion.minimizeMs");
}

qreal halfCosine(qreal value) {
    return (1.0 - std::cos(kPi * qBound(0.0, value, 1.0))) * 0.5;
}

qreal geniePhaseLength(qreal distance) {
    return std::floor(std::log1p(distance * 0.5));
}

using DesktopWindowMotion::GenieRow;

template<class Sample>
void subdivideGenieRows(QList<GenieRow> &mesh, const GenieRow &start, const GenieRow &end,
                        const Sample &rowAt, int &visited) {
    const qreal span = end.y - start.y;
    if (++visited > 64 || span < 8.0)
        return;

    const GenieRow middle = rowAt((start.y + end.y) * 0.5);
    if (span < 128.0 && qAbs(middle.left - (start.left + end.left) * 0.5) < 0.6
                     && qAbs(middle.right - (start.right + end.right) * 0.5) < 0.6)
        return;

    subdivideGenieRows(mesh, start, middle, rowAt, visited);
    mesh.append(middle);
    subdivideGenieRows(mesh, middle, end, rowAt, visited);
}
}

QList<DesktopWindowMotion::GenieRow> DesktopWindowMotion::genieMesh(
    const QRectF &source, const QRectF &target, qreal progress) {
    if (source.isEmpty() || target.isEmpty())
        return {};
    const auto rectangleRows = [](const QRectF &rect) -> QList<GenieRow> {
        return {{rect.top(), rect.left(), rect.right()}, {rect.bottom(), rect.left(), rect.right()}};
    };
    if (progress <= 0.0)
        return rectangleRows(source);
    if (progress >= 1.0)
        return rectangleRows(target);

    const qreal leftDelta = target.left() - source.left();
    const qreal rightDelta = target.right() - source.right();
    const qreal gap = target.top() - source.bottom();
    const qreal overlap = qMin(gap, 0.0);
    const qreal travel = qMax(gap, 0.0) + source.height();
    const qreal crossDistance = qMax((qAbs(leftDelta) + qAbs(rightDelta)) / 8.0, 2.0 * qAbs(overlap));
    const qreal transverse = geniePhaseLength(crossDistance);
    const qreal longitudinal = geniePhaseLength(travel);
    // The native phase durations share a factor of 50, which cancels in these ratios.
    const qreal intersection = longitudinal *
        std::acos(qBound(-1.0, 1.0 - 2.0 * qMax(gap, 0.0) / travel, 1.0)) / kPi;
    const qreal delay = qMax(0.0, transverse - intersection);
    const qreal time = progress * (longitudinal + delay);
    const qreal crossLength = qMax(transverse, intersection);
    const qreal cross = crossLength > 0.0 ? halfCosine(time / crossLength) : halfCosine(progress);
    const qreal along = longitudinal > 0.0 ? halfCosine((time - delay) / longitudinal) : halfCosine(progress);

    const qreal origin = source.top() + overlap * cross;
    const qreal advance = travel * along;
    const qreal firstY = origin + advance;
    const qreal farEdge = firstY + source.height();
    const qreal curveEnd = along > 0.0 ? qMin(farEdge, target.top()) : farEdge;
    const qreal sampleTravel = qMax(1.0, std::floor(travel));
    const auto rowAt = [&](qreal y) -> GenieRow {
        const qreal amount = cross * halfCosine((y - origin) / sampleTravel);
        return {y, source.left() + amount * leftDelta, source.right() + amount * rightDelta};
    };

    QList<GenieRow> mesh;
    mesh.reserve(16);
    const GenieRow first = rowAt(firstY);
    mesh.append(first);
    if (curveEnd > firstY) {
        const GenieRow last = rowAt(curveEnd);
        int visited = 0;
        subdivideGenieRows(mesh, first, last, rowAt, visited);
        mesh.append(last);
    }
    if (advance > qMax(gap, 0.0)) {
        const qreal lastY = qMin(farEdge, target.bottom());
        if (lastY > mesh.back().y)
            mesh.append({lastY, source.left() + cross * leftDelta, source.right() + cross * rightDelta});
    }

    return mesh.size() > 1 ? mesh : rectangleRows(target);
}

namespace {
#ifdef Q_OS_WIN
struct GenieSource {
    WId id = 0;
    DWORD thread = 0, process = 0;
    QRect bounds;
    QElapsedTimer age;
    QImage pixels;
    bool pending = false;
};

GenieSource &genieSource() {
    static GenieSource source;
    return source;
}

QRectF genieThumbnailStrip(const QList<GenieRow> &mesh, qreal upper, qreal lower) {
    const qreal height = mesh.back().y - mesh.front().y;
    const qreal top = mesh.front().y + upper * height;
    const qreal bottom = mesh.front().y + lower * height;
    const qreal middle = (top + bottom) * 0.5;
    const auto next = std::upper_bound(mesh.cbegin() + 1, mesh.cend() - 1, middle,
        [](qreal y, const GenieRow &row) { return y < row.y; });
    const auto previous = next - 1;
    const qreal fraction = (middle - previous->y) / (next->y - previous->y);
    const qreal left = previous->left + fraction * (next->left - previous->left);
    const qreal right = previous->right + fraction * (next->right - previous->right);
    return QRectF(left, top, right - left, bottom - top);
}

QImage rasterizeGenie(const QImage &image, QList<GenieRow> mesh, qreal scale, QRect &bounds) {
    if (image.isNull() || mesh.size() < 2 || mesh.front().y >= mesh.back().y || scale <= 0)
        return {};
    qreal minLeft = mesh.front().left;
    qreal maxRight = mesh.front().right;
    for (const auto &row : std::as_const(mesh)) {
        minLeft = qMin(minLeft, row.left);
        maxRight = qMax(maxRight, row.right);
    }
    bounds = QRectF(QPointF(minLeft * scale, mesh.front().y * scale),
                    QPointF(maxRight * scale, mesh.back().y * scale)).toAlignedRect();
    if (bounds.isEmpty())
        return {};
    // Supersample the deforming edge while keeping the largest frames within a bounded raster budget.
    const int samples = qint64(bounds.width()) * bounds.height() <= 1200000 ? 2 : 1;
    const QRect pixelBounds(bounds.topLeft() * samples, bounds.size() * samples);
    scale *= samples;
    for (auto &row : mesh) {
        row.y *= scale;
        row.left *= scale;
        row.right *= scale;
    }
    // Sample a single image across the mesh, then apply one subpixel contour.
    // Adjacent scanlines share the source coordinate system.
    QImage raster(pixelBounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (raster.isNull())
        return {};
    raster.fill(Qt::transparent);
    QPainter imagePainter(&raster);
    imagePainter.setRenderHint(QPainter::SmoothPixmapTransform);
    imagePainter.translate(-pixelBounds.topLeft());
    const qreal height = mesh.back().y - mesh.front().y;
    // Prefilter in the compressed direction so thin source detail doesn't
    // flicker between the scanlines as the window approaches the Dock.
    const int filteredHeight = qMax(1, qCeil(height * 2));
    const QImage filtered = image.height() > filteredHeight
        ? image.scaled(image.width(), filteredHeight, Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : image;
    const qreal step = filtered.height() / height;
    qsizetype index = 1;
    for (int y = pixelBounds.top(); y <= pixelBounds.bottom(); ++y) {
        const qreal center = y + .5;
        while (index + 1 < mesh.size() && center > mesh[index].y)
            ++index;
        const auto &a = mesh[index - 1];
        const auto &b = mesh[index];
        const qreal mix = qBound(0., (center - a.y) / (b.y - a.y), 1.);
        const qreal left = a.left + (b.left - a.left) * mix;
        const qreal right = a.right + (b.right - a.right) * mix;
        // Extend the source across the whole scanline edge before applying fractional coverage.
        const qreal span = b.y - a.y;
        const qreal leftEdge = qFloor(left - .5 * qAbs(b.left - a.left) / span);
        const qreal rightEdge = qCeil(right + .5 * qAbs(b.right - a.right) / span);
        const qreal sourceTop = qMax(0., (y - mesh.front().y) * step);
        const qreal sourceBottom = qMin(qreal(filtered.height()), (y + 1 - mesh.front().y) * step);
        if (sourceBottom > sourceTop && rightEdge > leftEdge)
            imagePainter.drawImage(QRectF(leftEdge, y, rightEdge - leftEdge, 1), filtered,
                                   QRectF(0, sourceTop, filtered.width(), sourceBottom - sourceTop));
    }
    QPainterPath outside;
    outside.addRect(pixelBounds);
    QPainterPath contour;
    contour.moveTo(mesh.front().left, mesh.front().y);
    for (const auto &row : std::as_const(mesh))
        contour.lineTo(row.left, row.y);
    for (auto row = mesh.crbegin(); row != mesh.crend(); ++row)
        contour.lineTo(row->right, row->y);
    contour.closeSubpath();
    outside.addPath(contour);
    imagePainter.setRenderHint(QPainter::Antialiasing);
    imagePainter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    imagePainter.fillPath(outside, Qt::black);
    imagePainter.end();
    return samples == 1 ? raster
        : raster.scaled(bounds.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

class StageNativeTransition final : public QTimer {
public:
    enum class Target { Minimized, Restored, Maximized };

    static void begin(HWND window, Target target) {
        auto *transition = active().value(window);
        if (transition && !transition->isCurrent()) {
            delete transition;
            transition = nullptr;
        }
        if (!transition) {
            BOOL previous = FALSE;
            if (FAILED(DwmGetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &previous, sizeof(previous)))) {
                const auto *widget = QWidget::find(reinterpret_cast<WId>(window));
                previous = widget && widget->property("nativeWindowMotionDisabled").toBool();
            }
            const BOOL disabled = TRUE;
            const bool suppressed = SUCCEEDED(DwmSetWindowAttribute(
                window, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled)));
            transition = new StageNativeTransition(window, previous, suppressed);
            active().insert(window, transition);
        }
        transition->m_target = target;
        transition->m_started.restart();
        transition->start();
    }

    static bool pending(HWND window, Target target) {
        const auto *transition = active().value(window);
        return transition && transition->m_target == target && transition->isCurrent();
    }

#ifdef QT_TESTLIB_LIB
    static bool minimizeSuppressed(HWND window) {
        const auto *transition = active().value(window);
        return transition && transition->m_target == Target::Minimized && transition->m_suppressed && transition->isCurrent();
    }
#endif

    ~StageNativeTransition() override { release(); }

private:
    StageNativeTransition(HWND window, BOOL previous, bool suppressed)
        : QTimer(qApp), m_window(window), m_previous(previous), m_suppressed(suppressed) {
        m_thread = GetWindowThreadProcessId(window, &m_process);
        setInterval(16);
        connect(this, &QTimer::timeout, this, [this] {
            const auto elapsed = m_started.elapsed();
            // Cross-thread requests need time to reach the owner and the compositor.
            if (!isCurrent() || elapsed >= 1000
                || (elapsed >= 64 && targetReached())) {
                stop();
                release();
                deleteLater();
            }
        });
    }

    bool targetReached() const {
        if (m_target == Target::Maximized)
            return IsZoomed(m_window);
        return (IsIconic(m_window) != FALSE) == (m_target == Target::Minimized);
    }

    void release() {
        if (active().value(m_window) != this)
            return;
        active().remove(m_window);
        if (m_suppressed && isCurrent())
            DwmSetWindowAttribute(m_window, DWMWA_TRANSITIONS_FORCEDISABLED, &m_previous, sizeof(m_previous));
    }

    bool isCurrent() const {
        DWORD process = 0;
        return m_thread && GetWindowThreadProcessId(m_window, &process) == m_thread && process == m_process;
    }

    static QHash<HWND, StageNativeTransition*> &active() {
        static QHash<HWND, StageNativeTransition*> transitions;
        return transitions;
    }

    HWND m_window;
    BOOL m_previous;
    bool m_suppressed;
    DWORD m_process = 0;
    DWORD m_thread = 0;
    QElapsedTimer m_started;
    Target m_target = Target::Restored;
};

class StageMotionBadge final : public QWidget {
public:
    StageMotionBadge(QWidget *owner, const QImage &icon)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                         | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus
                         | Qt::WindowStaysOnTopHint),
          m_icon(icon.isNull() ? QImage(QStringLiteral(":/desktop/application.png")) : icon) {
        setObjectName(QStringLiteral("desktopStageMotionBadge"));
        setProperty("windowTransitionsExcluded", true);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        m_id = winId();
        NativeWindows::registerGlassWindow(m_id);
    }

    ~StageMotionBadge() override { NativeWindows::unregisterGlassWindow(m_id); }

    void present(const QRect &bounds, qreal opacity) {
        if (geometry() != bounds)
            setGeometry(bounds);
        if (m_opacity != opacity) {
            m_opacity = opacity;
            update();
        }
    }

    void raiseAboveMotionWindows() {
        if (isVisible())
            SetWindowPos(reinterpret_cast<HWND>(m_id), HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

private:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setOpacity(m_opacity);
        painter.drawImage(rect(), m_icon);
    }

    QImage m_icon;
    qreal m_opacity = 1.;
    WId m_id = 0;
};

class MinimizeFrame final : public QWidget {
  public:
    MinimizeFrame(HWND source, QRect from, QRect to, int style, int dockPosition)
        : QWidget(nullptr), m_source(source), m_from(from), m_to(to), m_style(style) {
        m_sourceThread = GetWindowThreadProcessId(m_source, &m_sourceProcess);
        m_restoreHandoff.setInterval(16);
        connect(&m_restoreHandoff, &QTimer::timeout, this, [this] {
            if (!restoreNeedsHandoff())
                deleteLater();
        });
        const int rotation = dockPosition == 1 ? -90 : dockPosition == 2 ? 90 : 0;
        m_towardsDock.rotate(rotation);
        if (style == DesktopWindowMotion::Genie &&
            m_towardsDock.mapRect(QRectF(to)).bottom() <= m_towardsDock.mapRect(QRectF(from)).top())
            m_towardsDock.rotate(180);
        m_fromDock = m_towardsDock.inverted();
        setObjectName("desktopMinimizeFrame");
        setProperty("windowTransitionsExcluded", true);
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                       Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus |
                       Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
        const int inset = qRound(ShellAppearance::number("motion.minimizeFrameInset"));
        QRect overlay = from.united(to);
        if (style == DesktopWindowMotion::Genie) {
            const QRectF source = m_towardsDock.mapRect(QRectF(from));
            const QRectF target = m_towardsDock.mapRect(QRectF(to));
            QRectF bounds = source.united(target);
            // Overlap can briefly move the leading edge back as the funnel narrows.
            bounds.setTop(qMin(bounds.top(), source.top() + qMin(0.0, target.top() - source.bottom())));
            overlay = m_fromDock.mapRect(bounds).toAlignedRect();
        }
        setGeometry(overlay.adjusted(-inset, -inset, inset, inset));
        m_genieFrom = m_towardsDock.mapRect(QRectF(m_from.translated(-geometry().topLeft())));
        m_genieTo = m_towardsDock.mapRect(QRectF(m_to.translated(-geometry().topLeft())));
        m_id = winId();
        NativeWindows::registerGlassWindow(m_id);
        m_animation.setDuration(windowMotionDuration(style));
        m_animation.setStartValue(0.);
        m_animation.setEndValue(1.);
        // Dock passes linear elapsed progress to the Genie geometry, which applies its own easing.
        m_animation.setEasingCurve(style == DesktopWindowMotion::Genie || style == stageRestoreStyle || style == stageExitStyle
            ? QEasingCurve(QEasingCurve::Linear) : ShellMotion::curve("standard"));
        connect(&m_animation, &QVariantAnimation::valueChanged, this,
                [this](const QVariant &v) {
                    const qreal linear = v.toReal();
                    m_progress = linear;
                    if (isStageRestore())
                        m_progress = 1 - DesktopWindowMotion::stageRestoreProgress(1 - linear);
                    else if (isStageExit())
                        m_progress = DesktopWindowMotion::stageRestoreProgress(linear);
                    updateThumbnail(m_progress);
                });
        connect(&m_animation, &QVariantAnimation::finished, this, [this] {
            if (m_restore) {
                const QPointer<MinimizeFrame> self(this);
                restoreNow();
                if (!self)
                    return;
                if (restoreNeedsHandoff()) {
                    m_restoreHandoff.start();
                    QTimer::singleShot(1000, this, &QObject::deleteLater);
                    return;
                }
            }
            if ((isStageExit() || isStageRestore()) && !isRestoring()) {
                // Keep the last compositor frame until the strip can draw its tile and badge.
                m_stageLanded = true;
                const qreal refresh = screen() ? screen()->refreshRate() : 60.;
                QTimer::singleShot(qCeil(2000. / qMax(30., refresh)), this, &QObject::deleteLater);
                return;
            }
            deleteLater();
        });
    }
    ~MinimizeFrame() override {
        for (const auto &thumbnail : m_thumbnails)
            DwmUnregisterThumbnail(thumbnail.handle);
        NativeWindows::unregisterGlassWindow(m_id);
    }
    HWND source() const { return m_source; }
    bool isStageRestore() const { return m_style == stageRestoreStyle; }
    bool isStageExit() const { return m_style == stageExitStyle; }
    bool stagePreviewInFlight() const { return (isStageExit() || isStageRestore()) && !m_stageLanded && isVisible(); }
    bool isMaximizing() const { return m_style == maximizeStyle; }
    bool isRunningForward(int style) const {
        return m_style == style && m_animation.state() == QAbstractAnimation::Running &&
            m_animation.direction() == QAbstractAnimation::Forward;
    }
    void finishRestoreOnCancel() { m_finishRestoreOnCancel = true; }
    bool mustFinishRestoreOnCancel() const { return m_finishRestoreOnCancel; }
    void raiseStageBadge() {
        if (m_stageBadge)
            m_stageBadge->raiseAboveMotionWindows();
    }
    void releaseLandedBadge() {
        if (m_stageLanded && m_stageBadge)
            m_stageBadge->hide();
    }
    void prepareMaximize(std::function<void()> complete) { m_restore = std::move(complete); }
    bool hasPendingStageRestore() const { return (isStageRestore() || isStageExit()) && bool(m_restore); }
    bool stagePreviewExpanding() const {
        return (isStageRestore() || isStageExit()) && isRestoring();
    }

    bool returnToStrip() {
        if (!hasPendingStageRestore() || !sourceIsCurrent()
            || m_animation.state() != QAbstractAnimation::Running)
            return false;
        m_restore = {};
        m_animation.setDirection(QAbstractAnimation::Forward);
        return true;
    }

    bool resumeStageRestore(const std::function<void()> &restore) {
        if ((!isStageRestore() && !isStageExit()) || !sourceIsCurrent()
            || m_animation.state() != QAbstractAnimation::Running)
            return false;
        prepareRestore(restore);
        return true;
    }
    bool isRestoring() const { return m_animation.direction() == QAbstractAnimation::Backward; }

    void prepareRestore(std::function<void()> restore) {
        m_restore = std::move(restore);
        m_animation.setDirection(QAbstractAnimation::Backward);
    }

    bool reverse(const std::function<void()> &restore) {
        if (!sourceIsCurrent() || m_style != DesktopWindowMotion::Genie)
            return false;
        if (m_restoreHandoff.isActive())
            return true;
        if (m_animation.state() != QAbstractAnimation::Running)
            return false;
        prepareRestore(restore);
        return true;
    }

    void restoreNow() {
        if (auto restore = std::exchange(m_restore, {}); restore && sourceIsCurrent())
            restore();
    }

    void setStagePreview(QList<DesktopWindowMotion::StagePreviewSlice> preview, const QImage &icon) {
        m_stagePreview = std::move(preview);
        m_stageBadge = std::make_unique<StageMotionBadge>(this, icon);
    }

    void useGenieImage(QImage image) {
        if (image.isNull() || m_style != DesktopWindowMotion::Genie || !sourceIsCurrent())
            return;
        QTransform rotation(m_towardsDock.m11(), m_towardsDock.m12(), 0,
                            m_towardsDock.m21(), m_towardsDock.m22(), 0, 0, 0, 1);
        m_genieImage = image.transformed(rotation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (const auto &thumbnail : std::as_const(m_thumbnails))
            DwmUnregisterThumbnail(thumbnail.handle);
        m_thumbnails.clear();
        update();
    }

    bool start(bool requestMinimize) {
        m_progress = isRestoring() ? 1.0 : 0.0;
        if (m_genieImage.isNull()) {
            if (!registerThumbnail()) {
                qWarning("Cannot register the minimize animation thumbnail");
                return false;
            }
            if (m_style == DesktopWindowMotion::Genie)
                registerGenieStrips();
        }
        if (isStageRestore() || isStageExit()) {
            SIZE source{};
            if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnails.front().handle, &source))
                || source.cx <= 0 || source.cy <= 0)
                return false;
            m_stageSourceSize = QSize(source.cx, source.cy);
            if (m_stagePreview.size() == 1 && m_stagePreview.first().source.isEmpty())
                m_stagePreview.first().source = QRectF(QPointF(), m_stageSourceSize);
            while (m_thumbnails.size() < m_stagePreview.size())
                if (!registerThumbnail())
                    return false;
        }
        if (!updateThumbnail(m_progress, true)) {
            qWarning("Cannot initialize the minimize animation thumbnail");
            return false;
        }
        show();
        if (m_stageBadge)
            m_stageBadge->show();
        if (requestMinimize) {
            if (isStageExit()) {
                if (!DesktopWindowMotion::setStageWindowMinimized(reinterpret_cast<WId>(m_source), true))
                    return false;
            } else {
                StageNativeTransition::begin(m_source, StageNativeTransition::Target::Minimized);
                if (!ShowWindowAsync(m_source, SW_MINIMIZE))
                    return false;
            }
        }
        m_animation.start();
        return true;
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        if (m_genieImage.isNull())
            return;
        auto mesh = DesktopWindowMotion::genieMesh(m_genieFrom, m_genieTo, m_progress);
        if (mesh.size() < 2)
            return;
        const qreal scale = devicePixelRatioF();
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setTransform(m_fromDock);
        if (mesh.size() == 2 && mesh.front().left == mesh.back().left &&
            mesh.front().right == mesh.back().right) {
            const QRectF destination(QPointF(mesh.front().left, mesh.front().y),
                                     QPointF(mesh.back().right, mesh.back().y));
            const QRectF pixels(destination.topLeft() * scale, destination.size() * scale);
            if (pixels == QRectF(pixels.toAlignedRect())) {
                painter.drawImage(destination, m_genieImage);
                return;
            }
        }

        QRect bounds;
        const QImage raster = rasterizeGenie(m_genieImage, std::move(mesh), scale, bounds);
        if (raster.isNull())
            return;
        painter.drawImage(QRectF(QPointF(bounds.topLeft()) / scale, QSizeF(bounds.size()) / scale), raster);
    }

  private:
    bool restoreNeedsHandoff() {
        if (!sourceIsCurrent())
            return false;
        if (isMaximizing())
            return !IsIconic(m_source) && !IsZoomed(m_source);
        if (!isStageRestore() && !isStageExit())
            return IsIconic(m_source);
        RECT bounds{};
        DWORD cloaked = 0;
        if (IsIconic(m_source) || !IsWindowVisible(m_source)
            || FAILED(DwmGetWindowAttribute(m_source, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))
            || cloaked
            || FAILED(DwmGetWindowAttribute(m_source, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))
            || IsRectEmpty(&bounds) || !MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL)) {
            m_lastPresentedBounds = {};
            return true;
        }
        const bool stable = EqualRect(&m_lastPresentedBounds, &bounds);
        m_lastPresentedBounds = bounds;
        return !stable;
    }

    bool sourceIsCurrent() const {
        DWORD process = 0;
        return m_sourceThread && GetWindowThreadProcessId(m_source, &process) == m_sourceThread &&
               process == m_sourceProcess;
    }

    qreal opacity(qreal progress) const {
        // Genie warps the compositor surface until its final ordering transaction.
        if (isStageRestore() || isStageExit() || isMaximizing() || m_style == DesktopWindowMotion::Genie)
            return 1.;
        return 1 - (m_style == 1 ? progress :
                    qPow(progress, ShellAppearance::number("motion.minimizeOpacityPower")));
    }

    int stripCount(int pixels) const {
        const qreal spacing = qMax(1., ShellAppearance::number("motion.genieStripHeight"));
        return qMax(1, qMin(pixels, qCeil(m_genieFrom.height() / spacing)));
    }

    bool registerThumbnail() {
        HTHUMBNAIL thumbnail = nullptr;
        if (FAILED(DwmRegisterThumbnail(reinterpret_cast<HWND>(m_id), m_source, &thumbnail)))
            return false;
        m_thumbnails.append({thumbnail, {}});
        return true;
    }

    void registerGenieStrips() {
        // DWM keeps each strip bound to the source surface, including after minimization.
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnails.front().handle, &size)) ||
            size.cx <= 0 || size.cy <= 0)
            return;
        m_thumbnailSource = m_towardsDock.mapRect(QRectF(0, 0, size.cx, size.cy));
        const int maxStrips = qMax(1, qRound(ShellAppearance::number("motion.genieThumbnailStrips")));
        const int count = qMin(maxStrips, stripCount(qRound(m_thumbnailSource.height())));
        while (m_thumbnails.size() < count)
            if (!registerThumbnail()) {
                while (m_thumbnails.size() > 1)
                    DwmUnregisterThumbnail(m_thumbnails.takeLast().handle);
                return;
            }
    }

    bool updateThumbnail(qreal progress, bool initializeCrop = false) {
        if (!sourceIsCurrent()) {
            deleteLater();
            return false;
        }
        if (!m_genieImage.isNull()) {
            update();
            return true;
        }
        const qreal scale = devicePixelRatioF();
        const auto nativeRect = [](const QRectF &rect) -> RECT {
            return {qRound(rect.left()), qRound(rect.top()), qRound(rect.right()), qRound(rect.bottom())};
        };
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY |
                             DWM_TNP_SOURCECLIENTAREAONLY;
        properties.opacity = BYTE(qBound(0, qRound(255 * opacity(progress)), 255));

        const int count = int(m_thumbnails.size());
        const auto mesh = m_style == DesktopWindowMotion::Genie
            ? DesktopWindowMotion::genieMesh(m_genieFrom, m_genieTo, progress) : QList<GenieRow>();
        bool updated = true;
        QRectF stageFace;
        for (int row = 0; row < count; ++row) {
            QRectF rect;
            if (isStageRestore() || isStageExit()) {
                const auto slice = DesktopWindowMotion::stageRestoreSlice(
                    m_stagePreview[row], m_stageSourceSize, m_from, row, count, 1 - progress);
                properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY |
                                     DWM_TNP_SOURCECLIENTAREAONLY | DWM_TNP_RECTSOURCE;
                properties.rcSource = nativeRect(slice.source.intersected(QRectF(QPointF(), m_stageSourceSize)));
                stageFace = stageFace.united(slice.destination);
                rect = slice.destination.translated(-geometry().topLeft());
            } else if (mesh.size() > 1) {
                const qreal upper = qreal(row) / count;
                const qreal lower = qreal(row + 1) / count;
                if (count > 1 && initializeCrop) {
                    const qreal height = m_thumbnailSource.height();
                    properties.dwFlags |= DWM_TNP_RECTSOURCE;
                    properties.rcSource = nativeRect(m_fromDock.mapRect(
                        QRectF(m_thumbnailSource.left(), m_thumbnailSource.top() + upper * height,
                               m_thumbnailSource.width(), (lower - upper) * height)));
                }
                rect = m_fromDock.mapRect(genieThumbnailStrip(mesh, upper, lower));
            } else {
                rect = m_from;
                if (m_style != 1)
                    rect = QRectF(m_from.topLeft() + (m_to.topLeft() - m_from.topLeft()) * progress,
                                  m_from.size() + (m_to.size() - m_from.size()) * progress);
                rect.translate(-geometry().topLeft());
            }
            properties.rcDestination = nativeRect(QRectF(rect.topLeft() * scale, rect.size() * scale));
            properties.fVisible = properties.rcDestination.right > properties.rcDestination.left &&
                                  properties.rcDestination.bottom > properties.rcDestination.top;
            if ((isStageRestore() || isStageExit()) &&
                (!properties.fVisible || properties.rcSource.right <= properties.rcSource.left ||
                 properties.rcSource.bottom <= properties.rcSource.top)) {
                properties.dwFlags = DWM_TNP_VISIBLE;
                properties.fVisible = FALSE;
            }
            auto &thumbnail = m_thumbnails[row];
            const auto &last = thumbnail.committed;
            if (last.dwFlags == properties.dwFlags && last.opacity == properties.opacity
                && last.fVisible == properties.fVisible
                && EqualRect(&last.rcDestination, &properties.rcDestination)
                && EqualRect(&last.rcSource, &properties.rcSource))
                continue;
            if (SUCCEEDED(DwmUpdateThumbnailProperties(thumbnail.handle, &properties)))
                thumbnail.committed = properties;
            else
                updated = false;
        }
        if (m_stageBadge && !stageFace.isEmpty()) {
            const bool right = m_to.center().x() > screen()->geometry().center().x();
            const auto badge = DesktopWindowMotion::stageBadgeRect(stageFace, right).toAlignedRect();
            const qreal opacity = qRound(255. * qMin(1., .18 + progress * 1.7)) / 255.;
            m_stageBadge->present(badge, opacity);
        }
        return updated;
    }
    HWND m_source;
    DWORD m_sourceThread = 0, m_sourceProcess = 0;
    std::function<void()> m_restore;
    QTimer m_restoreHandoff;
    RECT m_lastPresentedBounds{};
    struct Thumbnail {
        HTHUMBNAIL handle;
        DWM_THUMBNAIL_PROPERTIES committed;
    };
    QVector<Thumbnail> m_thumbnails;
    QList<DesktopWindowMotion::StagePreviewSlice> m_stagePreview;
    QSize m_stageSourceSize;
    QRectF m_thumbnailSource, m_genieFrom, m_genieTo;
    QImage m_genieImage;
    std::unique_ptr<StageMotionBadge> m_stageBadge;
    WId m_id = 0;
    QRect m_from, m_to;
    int m_style;
    bool m_stageLanded = false;
    bool m_finishRestoreOnCancel = false;
    QVariantAnimation m_animation;
    QTransform m_towardsDock, m_fromDock;
    qreal m_progress = 0;
};
QVector<QPointer<MinimizeFrame>> &frames() {
    static QVector<QPointer<MinimizeFrame>> f;
    return f;
}
class NativeMinimizeTakeover {
public:
    using Handler = std::function<DockMinimizeHook::Result(WId)>;
    ~NativeMinimizeTakeover() { stop(); }

    void update(Handler handler, const QSet<WId> &windows) {
        if (!handler) {
            stop();
            return;
        }
        m_handler = std::move(handler);
        m_observed = windows;
        if (!m_events) {
            m_events = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr,
                                       &onMinimizeEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
            if (m_events)
                s_observer = this;
        }
        if (!m_receiver && !m_hookUnavailable) {
            m_hookUnavailable = !start();
            if (m_hookUnavailable)
                releaseHook();
        }
        if (!m_receiver)
            return;

        for (const auto window : m_windows.keys()) {
            const DWORD thread = GetWindowThreadProcessId(window, nullptr);
            if (!windows.contains(reinterpret_cast<WId>(window)) || !thread ||
                thread != m_windows.value(window) ||
                GetPropW(window, DockMinimizeHook::receiverProperty) != m_receiver)
                detach(window);
        }
        for (WId id : windows) {
            const auto window = reinterpret_cast<HWND>(id);
            const auto previous = static_cast<HWND>(GetPropW(window, DockMinimizeHook::receiverProperty));
            if (m_windows.contains(window) || (previous && IsWindow(previous)))
                continue;
            const DWORD thread = GetWindowThreadProcessId(window, nullptr);
            if (!thread)
                continue;
            if (!m_hooks.contains(thread)) {
                const auto hook = SetWindowsHookExW(WH_CBT, m_procedure, m_module, thread);
                if (!hook) {
                    const DWORD error = GetLastError();
                    RenderDiagnostics::write("window.minimize.hook",
                        QString("Cannot attach the minimize hook (Windows error %1)").arg(error), 10000);
                    continue;
                }
                m_hooks.insert(thread, hook);
            }
            if (SetPropW(window, DockMinimizeHook::receiverProperty, m_receiver))
                m_windows.insert(window, thread);
            else
                qWarning("Cannot register a window with the minimize broker (Windows error %lu)", GetLastError());
        }
        QSet<DWORD> activeThreads;
        for (const DWORD thread : std::as_const(m_windows))
            activeThreads.insert(thread);
        for (const DWORD thread : m_hooks.keys())
            if (!activeThreads.contains(thread))
                UnhookWindowsHookEx(m_hooks.take(thread));
    }

private:
    bool start() {
        const auto file = QCoreApplication::applicationDirPath() + "/macdowsDockMinimizeHook.dll";
        m_module = LoadLibraryExW(reinterpret_cast<LPCWSTR>(file.utf16()), nullptr,
                                  LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m_module) {
            qWarning("Cannot load the minimize hook (Windows error %lu)", GetLastError());
            return false;
        }

        m_procedure = reinterpret_cast<HOOKPROC>(GetProcAddress(m_module, "DockMinimize"));
        m_message = RegisterWindowMessageW(DockMinimizeHook::requestMessage);
        WNDCLASSW type{};
        type.lpfnWndProc = dispatch;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"macdowsOS.Dock.Minimize.Broker";
        if (!m_procedure || !m_message ||
            (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)) {
            return false;
        }
        m_receiver = CreateWindowExW(0, type.lpszClassName, nullptr, 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, type.hInstance, this);
        if (!m_receiver)
            qWarning("Cannot create the minimize broker (Windows error %lu)", GetLastError());
        return m_receiver != nullptr;
    }

    void detach(HWND window) {
        m_windows.remove(window);
        if (GetPropW(window, DockMinimizeHook::receiverProperty) == m_receiver)
            RemovePropW(window, DockMinimizeHook::receiverProperty);
    }

    void stop() {
        m_handler = {};
        m_observed.clear();
        if (m_events) {
            s_observer = nullptr;
            UnhookWinEvent(m_events);
            m_events = nullptr;
        }
        releaseHook();
        m_hookUnavailable = false;
    }

    void releaseHook() {
        for (const auto window : m_windows.keys())
            detach(window);
        for (const auto hook : std::as_const(m_hooks))
            UnhookWindowsHookEx(hook);
        m_hooks.clear();
        if (m_receiver) {
            DestroyWindow(m_receiver);
            m_receiver = nullptr;
        }
        if (m_module) {
            FreeLibrary(m_module);
            m_module = nullptr;
        }
    }

    static void CALLBACK onMinimizeEvent(HWINEVENTHOOK hook, DWORD, HWND window, LONG object,
                                         LONG child, DWORD thread, DWORD eventTime) {
        auto *self = s_observer;
        if (!self || hook != self->m_events || !self->m_handler || !window ||
            object != OBJID_WINDOW || child != CHILDID_SELF || !IsIconic(window) ||
            GetWindowThreadProcessId(window, nullptr) != thread || GetTickCount() - eventTime > 350)
            return;
        const auto id = reinterpret_cast<WId>(window);
        if (self->m_observed.contains(id) && !DesktopWindowMotion::dockTransitionVisible(id, true))
            self->m_handler(id);
    }

    static LRESULT CALLBACK dispatch(HWND receiver, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            const auto create = reinterpret_cast<CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(receiver, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        const auto self = reinterpret_cast<NativeMinimizeTakeover *>(GetWindowLongPtrW(receiver, GWLP_USERDATA));
        if (self && message == self->m_message && self->m_handler) {
            const auto source = reinterpret_cast<HWND>(wParam);
            if (!self->m_windows.contains(source) ||
                GetPropW(source, DockMinimizeHook::receiverProperty) != receiver)
                return 0;
            return static_cast<LRESULT>(self->m_handler(reinterpret_cast<WId>(source)));
        }
        return DefWindowProcW(receiver, message, wParam, lParam);
    }

    inline static NativeMinimizeTakeover *s_observer = nullptr;
    HWINEVENTHOOK m_events = nullptr;
    QSet<WId> m_observed;
    bool m_hookUnavailable = false;
    HMODULE m_module = nullptr;
    HOOKPROC m_procedure = nullptr;
    HWND m_receiver = nullptr;
    UINT m_message = 0;
    Handler m_handler;
    QHash<HWND, DWORD> m_windows;
    QHash<DWORD, HHOOK> m_hooks;
};
#endif
bool startWindowMotion(WId id, const QRect &target, int style, int dockPosition,
                       bool requestMinimize, const QRect &lastNativeBounds = {},
                       const QRect &lastVisibleFrame = {}, std::function<void()> restore = {},
                       const QList<DesktopWindowMotion::StagePreviewSlice> &stagePreview = {},
                       const QImage &stageIcon = {}, bool finishOnCancel = false) {
#ifdef Q_OS_WIN
    if (!windowMotionDuration(style))
        return false;
    const HWND source = reinterpret_cast<HWND>(id);
    if (!IsWindow(source))
        return false;
    const bool iconic = IsIconic(source);
    if (requestMinimize && iconic)
        return false;

    auto &list = frames();
    for (const auto &frame : std::as_const(list)) {
        if (!frame || frame->source() != source)
            continue;
        if ((style == maximizeStyle && frame->isMaximizing()) ||
            (!restore && frame->isRunningForward(style)))
            return true;
        if (restore && style == DesktopWindowMotion::Genie && frame->reverse(restore))
            return true;
        if (restore && style == stageRestoreStyle && frame->resumeStageRestore(restore)) {
            if (finishOnCancel)
                frame->finishRestoreOnCancel();
            return true;
        }
        if (!restore && !requestMinimize && !frame->isRestoring()
            && !frame->isStageRestore() && !frame->isStageExit() && !frame->isMaximizing())
            return true;
    }
    if (restore && style != maximizeStyle && (!iconic || target.isEmpty()))
        return false;

    RECT rc{};
    // A cross-process minimize can move the HWND to its iconic coordinates between the two queries.
    const bool liveBounds = !iconic && GetWindowRect(source, &rc)
        && MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
    if (!liveBounds && !lastNativeBounds.isEmpty()) {
        rc = {lastNativeBounds.left(), lastNativeBounds.top(),
              lastNativeBounds.right() + 1, lastNativeBounds.bottom() + 1};
    } else if (!liveBounds && restore) {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetWindowPlacement(source, &placement) ||
            !GetMonitorInfoW(MonitorFromWindow(source, MONITOR_DEFAULTTONULL), &monitor))
            return false;
        rc = placement.rcNormalPosition;
        if (!(GetWindowLongPtrW(source, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
            OffsetRect(&rc, monitor.rcWork.left - monitor.rcMonitor.left,
                       monitor.rcWork.top - monitor.rcMonitor.top);
    } else if (!liveBounds) {
        return false;
    }
    const QRect outerBounds(rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top);
    QRect sourceBounds = outerBounds;
    if (style == DesktopWindowMotion::Genie || style == maximizeStyle) {
        // The DWM texture already omits the invisible resize borders.
        const QRect visible = iconic ? lastVisibleFrame : NativeWindows::visibleFrameBounds(id);
        const QRect clipped = outerBounds.intersected(visible);
        if (!clipped.isEmpty()) {
            sourceBounds = clipped;
            rc = {clipped.x(), clipped.y(), clipped.x() + clipped.width(), clipped.y() + clipped.height()};
        }
    }
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (rc.right <= rc.left || rc.bottom <= rc.top ||
        !GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONULL), &mi))
        return false;
    QScreen *screen = QGuiApplication::primaryScreen();
    for (auto *s : QGuiApplication::screens())
        if (s->name() == QString::fromWCharArray(mi.szDevice))
            screen = s;
    if (!screen)
        return false;
    const qreal dpr = screen->devicePixelRatio();
    QRect from(screen->geometry().topLeft() + QPoint(qRound((rc.left - mi.rcMonitor.left) / dpr),
                                                     qRound((rc.top - mi.rcMonitor.top) / dpr)),
               QSize(qRound((rc.right - rc.left) / dpr), qRound((rc.bottom - rc.top) / dpr)));
    const QRect fromScreen = screen->geometry();
    QRect to = style == maximizeStyle
        ? QRect(fromScreen.topLeft() + QPoint(qRound((mi.rcWork.left - mi.rcMonitor.left) / dpr),
                                              qRound((mi.rcWork.top - mi.rcMonitor.top) / dpr)),
                QSize(qRound((mi.rcWork.right - mi.rcWork.left) / dpr),
                      qRound((mi.rcWork.bottom - mi.rcWork.top) / dpr)))
        : target;
    if (style == maximizeStyle && from == to)
        return false;
    if (style == DesktopWindowMotion::Genie && to.width() > 2 * kGenieTileInset
        && to.height() > 2 * kGenieTileInset) {
        // Dock applies this inset to the tile before submitting either warp direction.
        to.adjust(kGenieTileInset, kGenieTileInset, -kGenieTileInset, -kGenieTileInset);
    }
    if (to.isEmpty()) {
        const QSize extent(qRound(ShellAppearance::number("motion.minimizeTargetWidth")),
                           qRound(ShellAppearance::number("motion.minimizeTargetHeight")));
        to = QRect(QPoint(screen->availableGeometry().center().x() - extent.width() / 2,
                          screen->availableGeometry().bottom() - extent.height()), extent);
    }
    const QSizeF backingPixels = QSizeF(from.united(to).size()) * dpr;
    if (backingPixels.width() * backingPixels.height() > 64. * 1024 * 1024)
        return false;
    for (int i = list.size() - 1; i >= 0; --i)
        if (!list[i] || list[i]->source() == source)
            delete list.takeAt(i);
    const bool stageMotion = style == stageRestoreStyle || style == stageExitStyle;
    const auto sameMotionGroup = [stageMotion](const auto &frame) {
        return frame && (frame->isStageRestore() || frame->isStageExit()) == stageMotion;
    };
    if (std::count_if(list.cbegin(), list.cend(), sameMotionGroup) >= 4) {
        const auto oldest = std::find_if(list.cbegin(), list.cend(), [stageMotion, &sameMotionGroup](const auto& frame) {
            return frame && (stageMotion ? frame->isStageExit() && !frame->stagePreviewInFlight() : sameMotionGroup(frame));
        });
        if (oldest != list.cend()) {
            const auto frame = list.takeAt(oldest - list.cbegin());
            frame->restoreNow();
            delete frame;
        }
    }
    auto *frame = new MinimizeFrame(source, from, to, style, dockPosition);
    if (style == DesktopWindowMotion::Genie) {
        const auto &snapshot = genieSource();
        DWORD process = 0;
        const DWORD thread = GetWindowThreadProcessId(source, &process);
        if (snapshot.id == id && snapshot.thread == thread && snapshot.process == process &&
            snapshot.bounds == sourceBounds && snapshot.age.isValid() && snapshot.age.elapsed() < 3000)
            frame->useGenieImage(snapshot.pixels);
    }
    if (style == stageRestoreStyle || style == stageExitStyle)
        frame->setStagePreview(stagePreview, stageIcon);
    if (style == maximizeStyle)
        frame->prepareMaximize(std::move(restore));
    else if (restore)
        frame->prepareRestore(std::move(restore));
    if (finishOnCancel)
        frame->finishRestoreOnCancel();
    if (!frame->start(requestMinimize)) {
        delete frame;
        return false;
    }
    list.append(frame);
    if (stageMotion)
        DesktopWindowMotion::raiseStageMotionBadges();
    return true;
#else
    Q_UNUSED(id);
    Q_UNUSED(target);
    Q_UNUSED(style);
    Q_UNUSED(dockPosition);
    Q_UNUSED(requestMinimize);
    Q_UNUSED(lastNativeBounds);
    Q_UNUSED(restore);
    Q_UNUSED(stagePreview);
    Q_UNUSED(stageIcon);
    Q_UNUSED(finishOnCancel);
    Q_UNUSED(lastVisibleFrame);
    return false;
#endif
}
} // namespace

#if defined(QT_TESTLIB_LIB) && defined(Q_OS_WIN)
namespace DesktopWindowMotion {
bool stageNativeMinimizeSuppressedForTest(WId id) {
    return StageNativeTransition::minimizeSuppressed(reinterpret_cast<HWND>(id));
}

QImage rasterizeGenieForTest(const QImage &source, const QList<GenieRow> &mesh, qreal scale) {
    QRect bounds;
    return rasterizeGenie(source, mesh, scale, bounds);
}
}
#endif

void DesktopWindowMotion::primeGenieSource(WId id, const QRect &visibleBounds) {
#ifdef Q_OS_WIN
    auto &snapshot = genieSource();
    if (!id || visibleBounds.isEmpty() || snapshot.pending)
        return;
    if (snapshot.id == id && snapshot.bounds == visibleBounds &&
        snapshot.age.isValid() && snapshot.age.elapsed() < 750)
        return;
    DWORD process = 0;
    const auto handle = reinterpret_cast<HWND>(id);
    const DWORD thread = GetWindowThreadProcessId(handle, &process);
    if (!thread)
        return;
    snapshot.pending = true;
    DesktopCapture::requestWindowImage(id, visibleBounds, qApp,
        [id, handle, thread, process, visibleBounds](QImage pixels) {
            auto &snapshot = genieSource();
            snapshot.pending = false;
            DWORD currentProcess = 0;
            if (GetWindowThreadProcessId(handle, &currentProcess) != thread || currentProcess != process)
                return;
            snapshot.id = id;
            snapshot.thread = thread;
            snapshot.process = process;
            snapshot.bounds = visibleBounds;
            snapshot.age.start();
            snapshot.pixels = std::move(pixels);
        });
#else
    Q_UNUSED(id);
    Q_UNUSED(visibleBounds);
#endif
}

bool DesktopWindowMotion::maximize(WId id) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    if (!IsWindow(window) || IsIconic(window) || IsZoomed(window)
        || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_MAXIMIZEBOX))
        return false;
    return startWindowMotion(id, {}, maximizeStyle, 0, false, {}, {}, [window] {
        if (IsIconic(window) || IsZoomed(window))
            return;
        StageNativeTransition::begin(window, StageNativeTransition::Target::Maximized);
        ShowWindowAsync(window, SW_MAXIMIZE);
    });
#else
    Q_UNUSED(id);
    return false;
#endif
}

void DesktopWindowMotion::cancelMaximize(WId id) {
#ifdef Q_OS_WIN
    auto &list = frames();
    for (int i = list.size() - 1; i >= 0; --i)
        if (list[i] && list[i]->isMaximizing() && reinterpret_cast<WId>(list[i]->source()) == id)
            delete list.takeAt(i);
#else
    Q_UNUSED(id);
#endif
}

bool DesktopWindowMotion::minimize(WId id, const QRect &target, int style, int dockPosition) {
    return startWindowMotion(id, target, style, dockPosition, true);
}

bool DesktopWindowMotion::animateNativeMinimize(WId id, const QRect &lastNativeBounds, const QRect &target,
                                                int style, int dockPosition, const QRect &lastVisibleFrame) {
    return startWindowMotion(id, target, style, dockPosition, false, lastNativeBounds, lastVisibleFrame);
}

bool DesktopWindowMotion::restoreFromDock(WId id, const QRect &lastNativeBounds, const QRect &dockItem,
                                          int dockPosition, std::function<void()> restore,
                                          const QRect &lastVisibleFrame) {
    return startWindowMotion(id, dockItem, Genie, dockPosition, false, lastNativeBounds,
                             lastVisibleFrame, std::move(restore));
}

bool DesktopWindowMotion::dockTransitionVisible(WId id, bool minimizingOnly) {
#ifdef Q_OS_WIN
    const auto source = reinterpret_cast<HWND>(id);
    const auto &list = frames();
    return std::any_of(list.cbegin(), list.cend(), [source, minimizingOnly](const auto &frame) {
        return frame && frame->source() == source && !frame->isStageRestore() && !frame->isStageExit()
            && !frame->isMaximizing() && frame->isVisible() && (!minimizingOnly || !frame->isRestoring());
    });
#else
    Q_UNUSED(id);
    Q_UNUSED(minimizingOnly);
    return false;
#endif
}

int DesktopWindowMotion::stageSwitchInputBlockMs() {
    return stageRestoreMs / 5;
}

DesktopWindowMotion::StageSpringSample DesktopWindowMotion::stageSpringSample(
    qreal elapsedMs, qreal from, qreal target, qreal initialVelocity) {
    if (elapsedMs >= stageSpringSettlingMs)
        return {target, 0.};
    const qreal time = elapsedMs / 1000.;
    const qreal omega = 2 * kPi / stageSpringResponse;
    const qreal displacement = from - target;
    const qreal drift = initialVelocity + omega * displacement;
    const qreal decay = std::exp(-omega * time);
    return {target + (displacement + drift * time) * decay,
            (initialVelocity - omega * drift * time) * decay};
}

qreal DesktopWindowMotion::stageRestoreProgress(qreal elapsed) {
    return stageSpringSample(qMax(0., elapsed) * stageRestoreMs, 0., 1., 0.).position;
}

DesktopWindowMotion::StagePreviewSlice DesktopWindowMotion::stageRestoreSlice(
    const StagePreviewSlice &preview, QSize sourceSize, const QRect &window, int index, int count, qreal progress) {
    const qreal start = qreal(index) / count;
    const qreal end = qreal(index + 1) / count;
    const QRectF source(sourceSize.width() * start, 0, sourceSize.width() * (end - start), sourceSize.height());
    const QRectF destination(window.x() + window.width() * start, window.y(),
                             window.width() * (end - start), window.height());
    const auto interpolate = [progress](const QRectF &from, const QRectF &to) {
        return QRectF(from.topLeft() + (to.topLeft() - from.topLeft()) * progress,
                      from.size() + (to.size() - from.size()) * progress);
    };
    return {interpolate(preview.source, source), interpolate(preview.destination, destination)};
}

namespace {
bool startStageMotion(WId id, const QRect &lastNativeBounds,
                      const DesktopWindowMotion::StagePreviewSlices &preview,
                      std::function<void()> restore, bool outgoing, const QImage &icon, bool finishOnCancel = false) {
    QRectF bounds;
    for (const auto &slice : preview)
        bounds = bounds.united(slice.destination);
    if (bounds.isEmpty())
        return false;

    auto slices = preview;
    bool seenVisibleSlice = false;
    for (auto &slice : slices) {
        if (!slice.destination.isEmpty()) {
            seenVisibleSlice = true;
            continue;
        }
        const qreal edge = seenVisibleSlice ? bounds.right() : bounds.left();
        slice.destination = QRectF(edge, bounds.top(), 0, bounds.height());
    }
    bool requestMinimize = outgoing;
#ifdef Q_OS_WIN
    requestMinimize = outgoing && !IsIconic(reinterpret_cast<HWND>(id));
#endif
    return startWindowMotion(id, bounds.toAlignedRect(), outgoing ? stageExitStyle : stageRestoreStyle,
                             0, requestMinimize, lastNativeBounds, {}, std::move(restore), slices, icon, finishOnCancel);
}
}

bool DesktopWindowMotion::restoreFromStage(WId id, const QRect &lastNativeBounds,
                                           const QList<StagePreviewSlice> &preview,
                                           std::function<void()> restore, const QImage &icon, bool finishOnCancel) {
    return startStageMotion(id, lastNativeBounds, preview, std::move(restore), false, icon, finishOnCancel);
}

QRectF DesktopWindowMotion::stageBadgeRect(const QRectF &preview, bool right) {
    constexpr qreal size = 28.;
    const qreal left = right ? preview.right() + 10. - size : preview.left() - 10.;
    return QRectF(left, preview.bottom() + 10. - size, size, size);
}

void DesktopWindowMotion::raiseStageMotionBadges() {
#ifdef Q_OS_WIN
    for (const auto &frame : std::as_const(frames()))
        if (frame)
            frame->raiseStageBadge();
#endif
}

void DesktopWindowMotion::releaseLandedStageBadges(const QSet<WId> &sources) {
#ifdef Q_OS_WIN
    for (const auto &frame : std::as_const(frames()))
        if (frame && sources.contains(reinterpret_cast<WId>(frame->source())))
            frame->releaseLandedBadge();
#else
    Q_UNUSED(sources);
#endif
}

QSet<WId> DesktopWindowMotion::stageMotionPreviewSources() {
    QSet<WId> sources;
#ifdef Q_OS_WIN
    for (const auto &frame : std::as_const(frames()))
        if (frame && frame->stagePreviewInFlight())
            sources.insert(reinterpret_cast<WId>(frame->source()));
#endif
    return sources;
}

bool DesktopWindowMotion::stageRestorePreviewVisible(WId id) {
#ifdef Q_OS_WIN
    const HWND source = reinterpret_cast<HWND>(id);
    const auto &list = frames();
    return std::any_of(list.cbegin(), list.cend(), [source](const auto &frame) {
        return frame && frame->source() == source && frame->stagePreviewExpanding() && frame->isVisible();
    });
#else
    Q_UNUSED(id);
    return false;
#endif
}

void DesktopWindowMotion::cancelStageRestores(WId completingSource, bool animateReturn) {
#ifdef Q_OS_WIN
    auto &list = frames();
    for (int i = list.size() - 1; i >= 0; --i) {
        const auto &frame = list[i];
        if (!frame || (!frame->isStageRestore() && !frame->hasPendingStageRestore()))
            continue;
        const bool sameSource = reinterpret_cast<WId>(frame->source()) == completingSource;
        if (frame->mustFinishRestoreOnCancel()) {
            const auto pending = list.takeAt(i);
            pending->restoreNow();
            delete pending;
        } else if (animateReturn) {
            if (!sameSource && frame->stagePreviewExpanding())
                frame->returnToStrip();
        } else if (!sameSource || frame->hasPendingStageRestore()) {
            delete list.takeAt(i);
        }
    }
#else
    Q_UNUSED(completingSource);
    Q_UNUSED(animateReturn);
#endif
}

bool DesktopWindowMotion::setStageWindowMinimized(WId id, bool minimized, const QRect &restoreBounds) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    if (!IsWindow(window))
        return false;
    StageNativeTransition::begin(window, minimized ? StageNativeTransition::Target::Minimized
                                                   : StageNativeTransition::Target::Restored);
    if (minimized)
        return ShowWindowAsync(window, SW_SHOWMINNOACTIVE);
    if (!restoreBounds.isEmpty() && IsIconic(window)) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        MONITORINFO monitor{sizeof(monitor)};
        if (GetWindowPlacement(window, &placement) && !(placement.flags & WPF_RESTORETOMAXIMIZED)
            && GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &monitor)) {
            const bool tool = GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW;
            const int x = restoreBounds.x() - (tool ? 0 : monitor.rcWork.left - monitor.rcMonitor.left);
            const int y = restoreBounds.y() - (tool ? 0 : monitor.rcWork.top - monitor.rcMonitor.top);
            OffsetRect(&placement.rcNormalPosition, x - placement.rcNormalPosition.left,
                       y - placement.rcNormalPosition.top);
            // Change bounds in the same request that reveals the HWND.
            placement.showCmd = SW_SHOWNORMAL;
            placement.flags |= WPF_ASYNCWINDOWPLACEMENT;
            if (SetWindowPlacement(window, &placement))
                return true;
        }
    }
    return ShowWindowAsync(window, SW_RESTORE);
#else
    Q_UNUSED(id);
    Q_UNUSED(minimized);
    Q_UNUSED(restoreBounds);
    return false;
#endif
}

bool DesktopWindowMotion::stageNativeRestorePending(WId id) {
#ifdef Q_OS_WIN
    return StageNativeTransition::pending(reinterpret_cast<HWND>(id), StageNativeTransition::Target::Restored);
#else
    Q_UNUSED(id);
    return false;
#endif
}

bool DesktopWindowMotion::stageNativeMinimizePending(WId id) {
#ifdef Q_OS_WIN
    return StageNativeTransition::pending(reinterpret_cast<HWND>(id), StageNativeTransition::Target::Minimized);
#else
    Q_UNUSED(id);
    return false;
#endif
}

bool DesktopWindowMotion::minimizeToStage(WId id, const StagePreviewSlices &target, const QImage &icon,
                                          const QRect &lastNativeBounds) {
    return startStageMotion(id, lastNativeBounds, target, {}, true, icon);
}

QSet<WId> DesktopWindowMotion::stageExitPreviewSources() {
    QSet<WId> sources;
#ifdef Q_OS_WIN
    for (const auto &frame : std::as_const(frames()))
        if (frame && frame->stagePreviewInFlight() && !frame->stagePreviewExpanding())
            sources.insert(reinterpret_cast<WId>(frame->source()));
#endif
    return sources;
}

void DesktopWindowMotion::cancelStageExit(WId id) {
#ifdef Q_OS_WIN
    const HWND source = reinterpret_cast<HWND>(id);
    auto &list = frames();
    for (int i = list.size() - 1; i >= 0; --i)
        if (list[i] && list[i]->source() == source && list[i]->isStageExit()
            && !list[i]->stagePreviewExpanding())
            delete list.takeAt(i);
#else
    Q_UNUSED(id);
#endif
}

bool DesktopWindowMotion::isNativeMinimizeAttached(WId id) {
#ifdef Q_OS_WIN
    const auto receiver = static_cast<HWND>(GetPropW(reinterpret_cast<HWND>(id),
                                                   DockMinimizeHook::receiverProperty));
    return receiver && IsWindow(receiver);
#else
    Q_UNUSED(id);
    return false;
#endif
}

void DesktopWindowMotion::setNativeMinimizeWindows(std::function<DockMinimizeHook::Result(WId)> callback, const QSet<WId> &windows) {
#ifdef Q_OS_WIN
    static NativeMinimizeTakeover takeover;
    takeover.update(std::move(callback), windows);
#else
    Q_UNUSED(callback);
    Q_UNUSED(windows);
#endif
}

void DesktopWindowMotion::cancelAll() {
#ifdef Q_OS_WIN
    const auto pending = std::exchange(frames(), {});
    for (const auto &frame : pending) {
        if (!frame)
            continue;
        delete frame;
    }
#endif
}
