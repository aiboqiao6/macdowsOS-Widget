#include "windowmotion.h"
#include "dockminimizeprotocol.h"
#include "shellmotion.h"
#include "rendering/nativewindows.h"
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
constexpr int stageRestoreMs = DesktopWindowMotion::stageSpringSettlingMs;
constexpr qreal stageSpringResponse = .38;

int windowMotionDuration(int style) {
    if (style == stageRestoreStyle || style == stageExitStyle)
        return stageRestoreMs;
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
    QRectF extent;
    for (auto &row : mesh) {
        row.y *= scale;
        row.left *= scale;
        row.right *= scale;
        const QRectF band(row.left, row.y, row.right - row.left, 1);
        extent = extent.united(band);
    }
    bounds = extent.toAlignedRect();
    if (bounds.isEmpty())
        return {};
    // Sample a single image across the mesh, then apply one subpixel contour.
    // Adjacent scanlines share the source coordinate system.
    QImage raster(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (raster.isNull())
        return {};
    raster.fill(Qt::transparent);
    QPainter imagePainter(&raster);
    imagePainter.setRenderHint(QPainter::SmoothPixmapTransform);
    imagePainter.translate(-bounds.topLeft());
    const qreal height = mesh.back().y - mesh.front().y;
    const qreal step = image.height() / height;
    qsizetype index = 1;
    for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
        const qreal center = y + .5;
        while (index + 1 < mesh.size() && center > mesh[index].y)
            ++index;
        const auto &a = mesh[index - 1];
        const auto &b = mesh[index];
        const qreal mix = qBound(0., (center - a.y) / (b.y - a.y), 1.);
        const qreal left = qFloor(a.left + (b.left - a.left) * mix);
        const qreal right = qCeil(a.right + (b.right - a.right) * mix);
        const qreal sourceTop = qMax(0., (y - mesh.front().y) * step);
        const qreal sourceBottom = qMin(qreal(image.height()), (y + 1 - mesh.front().y) * step);
        if (sourceBottom > sourceTop && right > left)
            imagePainter.drawImage(QRectF(left, y, right - left, 1), image,
                                   QRectF(0, sourceTop, image.width(), sourceBottom - sourceTop));
    }
    QPainterPath outside;
    outside.addRect(bounds);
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
    return raster;
}

class StageNativeTransition final : public QTimer {
public:
    static void begin(HWND window, bool minimized) {
        auto *transition = active().value(window);
        if (transition && !transition->isCurrent()) {
            delete transition;
            transition = nullptr;
        }
        if (!transition) {
            BOOL previous = FALSE;
            if (FAILED(DwmGetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &previous, sizeof(previous))))
                previous = FALSE;
            const BOOL disabled = TRUE;
            const bool suppressed = SUCCEEDED(DwmSetWindowAttribute(
                window, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled)));
            transition = new StageNativeTransition(window, previous, suppressed);
            active().insert(window, transition);
        }
        transition->m_minimized = minimized;
        transition->m_started.restart();
        transition->start();
    }

    static bool restorePending(HWND window) {
        const auto *transition = active().value(window);
        return transition && !transition->m_minimized && transition->isCurrent();
    }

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
                || (elapsed >= 64 && (IsIconic(m_window) != FALSE) == m_minimized)) {
                stop();
                release();
                deleteLater();
            }
        });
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
    bool m_minimized = false;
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
            deleteLater();
        });
    }
    ~MinimizeFrame() override {
        for (const auto thumbnail : m_thumbnails)
            DwmUnregisterThumbnail(thumbnail);
        NativeWindows::unregisterGlassWindow(m_id);
    }
    HWND source() const { return m_source; }
    bool isStageRestore() const { return m_style == stageRestoreStyle; }
    bool isStageExit() const { return m_style == stageExitStyle; }
    bool hasPendingStageRestore() const { return isStageRestore() && bool(m_restore); }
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

    void setStagePreview(QList<DesktopWindowMotion::StagePreviewSlice> preview) {
        m_stagePreview = std::move(preview);
    }

    void useGenieImage(QImage image) {
        if (image.isNull() || m_style != DesktopWindowMotion::Genie || !sourceIsCurrent())
            return;
        QTransform rotation(m_towardsDock.m11(), m_towardsDock.m12(), 0,
                            m_towardsDock.m21(), m_towardsDock.m22(), 0, 0, 0, 1);
        m_genieImage = image.transformed(rotation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (const auto thumbnail : std::as_const(m_thumbnails))
            DwmUnregisterThumbnail(thumbnail);
        m_thumbnails.clear();
        update();
    }

    void refreshGenieAtStart(QImage pixels) {
        if (m_progress < .15 && !isRestoring())
            useGenieImage(std::move(pixels));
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
            if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnails.front(), &source))
                || source.cx <= 0 || source.cy <= 0)
                return false;
            m_stageSourceSize = QSize(source.cx, source.cy);
            while (m_thumbnails.size() < m_stagePreview.size())
                if (!registerThumbnail())
                    return false;
        }
        if (!updateThumbnail(m_progress, true)) {
            qWarning("Cannot initialize the minimize animation thumbnail");
            return false;
        }
        show();
        if (requestMinimize) {
            const bool requested = isStageExit()
                ? DesktopWindowMotion::setStageWindowMinimized(reinterpret_cast<WId>(m_source), true)
                : ShowWindowAsync(m_source, SW_MINIMIZE) != FALSE;
            if (!requested && isStageExit())
                return false;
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
            painter.drawImage(destination, m_genieImage);
            return;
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
        if (!isStageRestore())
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
        if (isStageRestore() || isStageExit() || m_style == DesktopWindowMotion::Genie)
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
        m_thumbnails.append(thumbnail);
        return true;
    }

    void registerGenieStrips() {
        // DWM keeps each strip bound to the source surface, including after minimization.
        SIZE size{};
        if (FAILED(DwmQueryThumbnailSourceSize(m_thumbnails.front(), &size)) ||
            size.cx <= 0 || size.cy <= 0)
            return;
        m_thumbnailSource = m_towardsDock.mapRect(QRectF(0, 0, size.cx, size.cy));
        const int maxStrips = qMax(1, qRound(ShellAppearance::number("motion.genieThumbnailStrips")));
        const int count = qMin(maxStrips, stripCount(qRound(m_thumbnailSource.height())));
        while (m_thumbnails.size() < count)
            if (!registerThumbnail()) {
                while (m_thumbnails.size() > 1)
                    DwmUnregisterThumbnail(m_thumbnails.takeLast());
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
        for (int row = 0; row < count; ++row) {
            QRectF rect;
            if (isStageRestore() || isStageExit()) {
                const auto slice = DesktopWindowMotion::stageRestoreSlice(
                    m_stagePreview[row], m_stageSourceSize, m_from, row, count, 1 - progress);
                properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY |
                                     DWM_TNP_SOURCECLIENTAREAONLY | DWM_TNP_RECTSOURCE;
                properties.rcSource = nativeRect(slice.source.intersected(QRectF(QPointF(), m_stageSourceSize)));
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
            updated &= SUCCEEDED(DwmUpdateThumbnailProperties(m_thumbnails[row], &properties));
        }
        return updated;
    }
    HWND m_source;
    DWORD m_sourceThread = 0, m_sourceProcess = 0;
    std::function<void()> m_restore;
    QTimer m_restoreHandoff;
    RECT m_lastPresentedBounds{};
    QVector<HTHUMBNAIL> m_thumbnails;
    QList<DesktopWindowMotion::StagePreviewSlice> m_stagePreview;
    QSize m_stageSourceSize;
    QRectF m_thumbnailSource, m_genieFrom, m_genieTo;
    QImage m_genieImage;
    WId m_id = 0;
    QRect m_from, m_to;
    int m_style;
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
    using Handler = std::function<bool(WId)>;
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
                if (!hook)
                    continue;
                m_hooks.insert(thread, hook);
            }
            if (SetPropW(window, DockMinimizeHook::receiverProperty, m_receiver))
                m_windows.insert(window, thread);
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
            return self->m_handler(reinterpret_cast<WId>(source));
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
                       const QList<DesktopWindowMotion::StagePreviewSlice> &stagePreview = {}) {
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
        if (restore && style == DesktopWindowMotion::Genie && frame->reverse(restore))
            return true;
        if (!restore && !requestMinimize && !frame->isRestoring()
            && !frame->isStageRestore() && !frame->isStageExit())
            return true;
    }
    if (restore && (!iconic || target.isEmpty()))
        return false;

    RECT rc{};
    if (!iconic) {
        if (!GetWindowRect(source, &rc))
            return false;
    } else if (!lastNativeBounds.isEmpty()) {
        rc = {lastNativeBounds.left(), lastNativeBounds.top(),
              lastNativeBounds.right() + 1, lastNativeBounds.bottom() + 1};
    } else if (restore) {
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
    } else {
        return false;
    }
    const QRect outerBounds(rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top);
    QRect sourceBounds = outerBounds;
    if (style == DesktopWindowMotion::Genie) {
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
        !GetMonitorInfoW(MonitorFromRect(&rc, restore ? MONITOR_DEFAULTTONULL : MONITOR_DEFAULTTONEAREST), &mi))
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
    QRect to = target;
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
    for (int i = list.size() - 1; i >= 0; --i)
        if (!list[i] || list[i]->source() == source)
            delete list.takeAt(i);
    const bool stageMotion = style == stageRestoreStyle || style == stageExitStyle;
    const auto sameMotionGroup = [stageMotion](const auto &frame) {
        return (frame->isStageRestore() || frame->isStageExit()) == stageMotion;
    };
    if (std::count_if(list.cbegin(), list.cend(), sameMotionGroup) >= 4) {
        const auto oldest = std::find_if(list.cbegin(), list.cend(), [stageMotion, &sameMotionGroup](const auto &frame) {
            return stageMotion ? frame->isStageExit() : sameMotionGroup(frame);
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
        if (!restore && !iconic) {
            DesktopCapture::requestWindowImage(id, sourceBounds, frame, [frame](QImage pixels) {
                frame->refreshGenieAtStart(std::move(pixels));
            });
        }
    }
    if (style == stageRestoreStyle || style == stageExitStyle)
        frame->setStagePreview(stagePreview);
    if (restore)
        frame->prepareRestore(std::move(restore));
    if (!frame->start(requestMinimize)) {
        delete frame;
        return false;
    }
    list.append(frame);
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
    Q_UNUSED(lastVisibleFrame);
    return false;
#endif
}
} // namespace

#if defined(QT_TESTLIB_LIB) && defined(Q_OS_WIN)
namespace DesktopWindowMotion {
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
            && frame->isVisible() && (!minimizingOnly || !frame->isRestoring());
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
                      std::function<void()> restore, bool outgoing) {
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
    return startWindowMotion(id, bounds.toAlignedRect(), outgoing ? stageExitStyle : stageRestoreStyle,
                             0, outgoing, lastNativeBounds, {}, std::move(restore), slices);
}
}

bool DesktopWindowMotion::restoreFromStage(WId id, const QRect &lastNativeBounds,
                                           const QList<StagePreviewSlice> &preview,
                                           std::function<void()> restore) {
    return startStageMotion(id, lastNativeBounds, preview, std::move(restore), false);
}

bool DesktopWindowMotion::stageRestorePreviewVisible(WId id) {
#ifdef Q_OS_WIN
    const HWND source = reinterpret_cast<HWND>(id);
    const auto &list = frames();
    return std::any_of(list.cbegin(), list.cend(), [source](const auto &frame) {
        return frame && frame->source() == source && frame->isStageRestore() && frame->isVisible();
    });
#else
    Q_UNUSED(id);
    return false;
#endif
}

void DesktopWindowMotion::cancelStageRestores(WId completingSource) {
#ifdef Q_OS_WIN
    auto &list = frames();
    for (int i = list.size() - 1; i >= 0; --i) {
        const auto &frame = list[i];
        if (frame && frame->isStageRestore() &&
            (frame->hasPendingStageRestore() || reinterpret_cast<WId>(frame->source()) != completingSource))
            delete list.takeAt(i);
    }
#else
    Q_UNUSED(completingSource);
#endif
}

bool DesktopWindowMotion::setStageWindowMinimized(WId id, bool minimized, const QRect &restoreBounds) {
#ifdef Q_OS_WIN
    const auto window = reinterpret_cast<HWND>(id);
    if (!IsWindow(window))
        return false;
    StageNativeTransition::begin(window, minimized);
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
    return StageNativeTransition::restorePending(reinterpret_cast<HWND>(id));
#else
    Q_UNUSED(id);
    return false;
#endif
}

bool DesktopWindowMotion::minimizeToStage(WId id, const StagePreviewSlices &target) {
    return startStageMotion(id, {}, target, {}, true);
}

QSet<WId> DesktopWindowMotion::stageExitPreviewSources() {
    QSet<WId> sources;
#ifdef Q_OS_WIN
    for (const auto &frame : std::as_const(frames()))
        if (frame && frame->isStageExit() && frame->isVisible())
            sources.insert(reinterpret_cast<WId>(frame->source()));
#endif
    return sources;
}

void DesktopWindowMotion::cancelStageExit(WId id) {
#ifdef Q_OS_WIN
    const HWND source = reinterpret_cast<HWND>(id);
    auto &list = frames();
    for (int i = list.size() - 1; i >= 0; --i)
        if (list[i] && list[i]->source() == source && list[i]->isStageExit())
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

void DesktopWindowMotion::setNativeMinimizeWindows(std::function<bool(WId)> callback, const QSet<WId> &windows) {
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
