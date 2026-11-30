#include "ui/textcontrols.h"
#include "ui/widgetlibrarydialog.h"
#include "widgets/desktopwidget.h"
#include "widgets/cardmetrics.h"
#include "widgets/widgetgeometry.h"
#include "rendering/responsivelayout.h"
#include "app/appsettings.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDebug>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QCache>
#include <QIconEngine>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QMimeData>
#include <QMouseEvent>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPalette>
#include <QPixmap>
#include <QPropertyAnimation>
#include "ui/settingsmotion.h"

#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QWindow>
#include <QScrollArea>
#include <QSet>
#include <QStyle>
#include <QSizePolicy>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace {
constexpr qreal kGallerySpringResponse = .35;
constexpr qreal kGallerySpringDamping = 1.25;
constexpr qreal kGallerySpringEpsilon = .001;

qreal gallerySpringResidual(qreal seconds)
{
    // Solve the overdamped step response for a window starting at rest.
    constexpr qreal omega = 6.283185307179586 / kGallerySpringResponse;
    const qreal root = std::sqrt(kGallerySpringDamping * kGallerySpringDamping - 1);
    const qreal slow = (kGallerySpringDamping - root) * omega;
    const qreal fast = (kGallerySpringDamping + root) * omega;
    return (fast * std::exp(-slow * seconds) - slow * std::exp(-fast * seconds))
        / (fast - slow);
}

qreal gallerySpringSettlingSeconds()
{
    static const qreal seconds = [] {
        qreal low = 0;
        qreal high = kGallerySpringResponse;
        while (gallerySpringResidual(high) > kGallerySpringEpsilon)
            high *= 2;
        for (int step = 0; step < 24; ++step) {
            const qreal middle = (high + low) / 2;
            if (gallerySpringResidual(middle) > kGallerySpringEpsilon)
                low = middle;
            else
                high = middle;
        }
        return high;
    }();
    return seconds;
}

qreal gallerySpringProgress(qreal time)
{
    if (time >= 1)
        return 1;
    return 1 - gallerySpringResidual(time * gallerySpringSettlingSeconds());
}

// Opening-only diagnostics; no per-frame timers or logging in normal use.
class GalleryOpeningTiming final {
public:
    explicit GalleryOpeningTiming(const char* phase) : m_phase(phase) {
        if (qEnvironmentVariableIsSet("WIDGET_PROFILE_GALLERY")) m_clock.start();
    }
    void stage(const char* name) const {
        if (m_clock.isValid())
            qInfo() << "gallery_opening" << m_phase << name << "elapsed_ms" << m_clock.nsecsElapsed() / 1e6;
    }
private:
    const char* m_phase;
    QElapsedTimer m_clock;
};

class GalleryTransitionFrame final : public QWidget {
  public:
    GalleryTransitionFrame(const QPixmap &image, QWidget *owner) : QWidget(owner), m_image(image) {
        setObjectName(QStringLiteral("galleryTransitionFrame"));
        setProperty("windowTransitionsExcluded", true);
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                       Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput |
                       Qt::WindowDoesNotAcceptFocus);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_StaticContents);
        NativeWindows::registerGlassWindow(winId());
    }
    ~GalleryTransitionFrame() override { NativeWindows::unregisterGlassWindow(internalWinId()); }

  protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override {
#ifdef Q_OS_WIN
        const auto *native = static_cast<MSG *>(message);
        if (native->message == WM_WINDOWPOSCHANGING && m_freezeQueued &&
            !updatesEnabled() && isVisible()) {
            auto *position = reinterpret_cast<WINDOWPOS *>(native->lParam);
            RECT current{};
            if (!(position->flags & SWP_NOMOVE) && GetWindowRect(native->hwnd, &current) &&
                ((position->flags & SWP_NOSIZE) ||
                 (position->cx == current.right - current.left &&
                  position->cy == current.bottom - current.top))) {
                // Qt moves raster windows with MoveWindow(..., true). This
                // exposed backing store is already complete; DWM can relocate
                // its cached pixels without a synchronous repaint of the desktop.
                position->flags |= SWP_NOREDRAW | SWP_NOSIZE;
            }
        }
#endif
        return QWidget::nativeEvent(type, message, result);
    }
    bool event(QEvent *event) override {
        if (event->type() == QEvent::DevicePixelRatioChange)
            invalidateRasterCache();
        return QWidget::event(event);
    }
    void resizeEvent(QResizeEvent *event) override {
        invalidateRasterCache();
        QWidget::resizeEvent(event);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.drawPixmap(rect(), m_image);
        // A repaint request before native exposure does not upload the backing
        // store. Freeze only after a real exposed paint has returned and flushed.
        if (!m_freezeQueued && windowHandle() && windowHandle()->isExposed()) {
            m_freezeQueued = true;
            const quint64 generation = m_cacheGeneration;
            QTimer::singleShot(0, this, [this, generation] {
                if (generation != m_cacheGeneration) return;
                if (windowHandle() && windowHandle()->isExposed())
                    setUpdatesEnabled(false);
                else
                    m_freezeQueued = false;
            });
        }
    }

  private:
    void invalidateRasterCache() {
        ++m_cacheGeneration;
        m_freezeQueued = false;
        setUpdatesEnabled(true);
        update();
    }
    QPixmap m_image;
    bool m_freezeQueued = false;
    quint64 m_cacheGeneration = 0;
};

// 窗口和内容各自只应用一次全局外观缩放。
constexpr int kGalleryWidth = 1980;
constexpr int kGalleryHeight = 1026;
constexpr int kFooterHeight = 81;
constexpr int kDoneButtonWidth = 101;
constexpr int kDoneButtonHeight = 36;
constexpr qreal kGalleryContentZoom = 1.5;
constexpr int kPreviewCell = 145;
constexpr int kPreviewGap = 12;
constexpr int kRecommendedColumnCount = 6;
constexpr int kCustomCategory = 7;

int gallerySidebarWidth(int windowWidth, int fullWidth, int compactCutoff)
{
    return windowWidth < compactCutoff ? 0
        : qMin(fullWidth, qRound(windowWidth * .233));
}

void paintNavIcon(QPainter& painter, const QRectF& bounds, int category)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const qreal inset = qMin(bounds.width(), bounds.height()) * .1;
    const QRectF canvas = bounds.adjusted(inset, inset, -inset, -inset);
    const ResponsiveLayout::Metrics metrics(canvas);
    if (category > 0) {
        const QColor fill = category == 1 ? QColor(52, 201, 89)
                          : category == 2 ? QColor(38, 153, 230)
                          : category == 3 ? QColor(239, 242, 246)
                          : category == 4 ? QColor(153, 87, 219)
                          : category == 6 ? QColor(244, 100, 93)
                          : category == kCustomCategory ? QColor(75, 123, 232)
                                          : QColor(235, 76, 112);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(canvas, metrics.size(.22), metrics.size(.22));
    }
    const QColor ink = category == 3 ? QColor(50, 56, 62)
                      : category == 0 ? QColor(207, 219, 223, 210)
                                      : QColor(255, 255, 255, 245);
    painter.setPen(QPen(ink, metrics.stroke(painter, .075), Qt::SolidLine,
                  Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (category == 1) {
        painter.drawRoundedRect(metrics.rect(.16, .30, .62, .40), metrics.size(.08), metrics.size(.08));
        painter.drawLine(metrics.point(.78, .42), metrics.point(.88, .42));
        painter.drawLine(metrics.point(.78, .58), metrics.point(.88, .58));
    } else if (category == 2) {
        painter.drawArc(metrics.rect(.20, .38, .40, .34), 35 * 16, 250 * 16);
        painter.drawArc(metrics.rect(.42, .27, .38, .45), 120 * 16, 220 * 16);
        painter.drawLine(metrics.point(.18, .72), metrics.point(.84, .72));
        painter.drawLine(metrics.point(.28, .82), metrics.point(.72, .82));
    } else if (category == 3) {
        painter.drawEllipse(metrics.rect(.15, .15, .70, .70));
        painter.drawLine(metrics.point(.50, .50), metrics.point(.50, .29));
        painter.drawLine(metrics.point(.50, .50), metrics.point(.67, .61));
    } else if (category == 4) {
        painter.drawLine(metrics.point(.17, .27), metrics.point(.50, .43));
        painter.drawLine(metrics.point(.83, .27), metrics.point(.50, .43));
        painter.drawLine(metrics.point(.17, .27), metrics.point(.17, .73));
        painter.drawLine(metrics.point(.83, .27), metrics.point(.83, .73));
        painter.drawLine(metrics.point(.17, .73), metrics.point(.50, .57));
        painter.drawLine(metrics.point(.83, .73), metrics.point(.50, .57));
    } else if (category == 5) {
        painter.drawLine(metrics.point(.43, .23), metrics.point(.43, .70));
        painter.drawLine(metrics.point(.43, .23), metrics.point(.73, .15));
        painter.drawLine(metrics.point(.73, .15), metrics.point(.73, .61));
        painter.drawEllipse(metrics.rect(.23, .62, .20, .15));
        painter.drawEllipse(metrics.rect(.53, .53, .20, .15));
    } else if (category == 6) {
        painter.drawRoundedRect(metrics.rect(.18, .23, .64, .60), metrics.size(.08), metrics.size(.08));
        painter.drawLine(metrics.point(.18, .41), metrics.point(.82, .41));
        painter.drawLine(metrics.point(.35, .15), metrics.point(.35, .30));
        painter.drawLine(metrics.point(.65, .15), metrics.point(.65, .30));
        painter.drawLine(metrics.point(.42, .58), metrics.point(.58, .58));
        painter.drawLine(metrics.point(.50, .58), metrics.point(.50, .72));
    } else {
        painter.drawRoundedRect(metrics.rect(.16, .16, .28, .28), 2, 2);
        painter.drawRoundedRect(metrics.rect(.56, .16, .28, .28), 2, 2);
        painter.drawRoundedRect(metrics.rect(.16, .56, .28, .28), 2, 2);
        painter.drawRoundedRect(metrics.rect(.56, .56, .28, .28), 2, 2);
    }
    painter.restore();
}

class NavIconEngine final : public QIconEngine
{
public:
    explicit NavIconEngine(int category) : m_category(category) {}
    QIconEngine* clone() const override { return new NavIconEngine(m_category); }
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode, QIcon::State) override
    {
        paintNavIcon(*painter, rect, m_category);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode, QIcon::State, qreal scale) override
    {
        QPixmap result(size * scale);
        result.setDevicePixelRatio(scale);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paintNavIcon(painter, QRectF(QPointF(), QSizeF(size)), m_category);
        return result;
    }
private:
    int m_category;
};

QIcon makeNavIcon(int category)
{
    return QIcon(new NavIconEngine(category));
}

QIcon gallerySearchIcon(const QColor& ink)
{
    QPixmap image(48, 48);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(ink, 3.4, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(QRectF(8, 7, 24, 24));
    painter.drawLine(QPointF(29, 28), QPointF(39, 38));
    return QIcon(image);
}

QCache<QString, QImage>& previewCache()
{
    static QCache<QString, QImage> cache(32 * 1024);
    return cache;
}

class DragTile final : public QFrame
{
public:
    DragTile(const QString& title, const QString& subtitle, int kind,
             int variant, int category, WidgetLibraryDialog* owner, qreal scale,
             const CustomWidgets::Definition& custom = {})
        : QFrame(owner), m_title(title), m_subtitle(subtitle), m_cardKind(kind),
          m_cardVariant(variant), m_category(category), m_custom(custom), m_owner(owner), m_scale(scale)
    {
        setObjectName(QStringLiteral("widgetTile"));
        setProperty("tileTitle", title);
        updateTileSize();
        setToolTip(title + QStringLiteral("\n") + subtitle);
        setAccessibleName(title);
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::OpenHandCursor);
        m_press = QPoint(-1, -1);
    }

    void setScale(qreal scale)
    {
        if (qFuzzyCompare(m_scale, scale))
            return;
        m_scale = scale;
        updateTileSize();
        update();
    }

    bool interactionActive() const { return m_press.x() >= 0; }

    qreal previewRadius() const
    {
        if (!m_custom.id.isEmpty())
            return 20 * m_scale;
        const QSize base = WidgetGeometry::gridWidgetSize(
            static_cast<DesktopWidget::CardKind>(m_cardKind), m_cardVariant,
            CardMetrics::gridBaseCell(), qRound(CardMetrics::gridBaseGap()));
        return LiquidGlassStyle::cardCornerRadius()
            * qMin(width() / qreal(base.width()), height() / qreal(base.height()));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        GraphicsQuality::Scope imageQuality(m_owner->imageAntialiasingEnabled());
        painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
        painter.setRenderHint(QPainter::TextAntialiasing,
                        DesktopWidget::globalFontSmoothing() > 0);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, GraphicsQuality::enabled());
        if (!m_custom.id.isEmpty()) {
            paintCustomPreview(painter);
            return;
        }
        // 缩略图包含完整卡片底面，按原生像素绘制，避免重复缩放使小字模糊。
        const QRectF preview(rect());
        const QImage image = previewImage();
        if (!image.isNull()) {
            const QTransform device = painter.deviceTransform();
            const QPointF origin = preview.center()
                - QPointF(image.deviceIndependentSize().width() * .5,
                          image.deviceIndependentSize().height() * .5);
            const QPoint pixelOrigin = device.map(origin).toPoint();
            painter.save();
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            painter.drawImage(device.inverted().map(QPointF(pixelOrigin)), image);
            painter.restore();
            // Edge light belongs to the actual card only; no rectangular grid shadows.
            QLinearGradient rim(0, 0, 0, height());
            rim.setColorAt(0, QColor(255, 255, 255, 110));
            rim.setColorAt(.5, QColor(255, 255, 255, 12));
            rim.setColorAt(1, QColor(0, 12, 16, 70));
            painter.setPen(QPen(QBrush(rim), 1.0 / devicePixelRatioF()));
            painter.setBrush(Qt::NoBrush);
            const qreal radius = previewRadius();
            painter.drawRoundedRect(preview.adjusted(.5, .5, -.5, -.5), radius, radius);
        } else {
            painter.setPen(QColor(220, 225, 235));
            ResponsiveLayout::drawSingleLine(painter, preview, Qt::AlignCenter, QStringLiteral("预览暂不可用"));
        }

    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            m_press = event->pos();
            m_dragging = false;
            qApp->installEventFilter(this);
            setCursor(Qt::ClosedHandCursor);
            event->accept();
            return;
        }
        QFrame::mousePressEvent(event);
    }

    void cancelDrag()
    {
        const bool wasDragging = m_dragging;
        m_press = QPoint(-1, -1);
        m_dragging = false;
        qApp->removeEventFilter(this);
        setCursor(Qt::OpenHandCursor);
        if (wasDragging)
            m_owner->notifyWidgetDragFinished(m_cardKind * 100 + m_cardVariant);
        m_owner->notifyWidgetDragPreview(m_cardKind * 100 + m_cardVariant, QCursor::pos(), false);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            cancelDrag();
            return true;
        }
        if (event->type() == QEvent::ApplicationDeactivate
            || (watched == this && event->type() == QEvent::UngrabMouse))
            cancelDrag();
        return QFrame::eventFilter(watched, event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            const bool dropped = m_dragging && m_press.x() >= 0;
            const QPoint position = event->globalPosition().toPoint();
            cancelDrag();
            if (dropped && !m_owner->geometry().contains(position)) {
                if (m_custom.id.isEmpty())
                    m_owner->notifyWidgetDropped(m_cardKind * 100 + m_cardVariant, position);
                else
                    m_owner->notifyCustomWidgetDropped(m_custom.id, position);
            }
            event->accept();
            return;
        }
        QFrame::mouseReleaseEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (m_press.x() < 0 || !(event->buttons() & Qt::LeftButton)) {
            QFrame::mouseMoveEvent(event);
            return;
        }
        if (!m_dragging && (event->pos() - m_press).manhattanLength() < QApplication::startDragDistance())
            return;
        if (!m_dragging) {
            m_dragging = true;
            m_owner->notifyWidgetDragStarted(m_cardKind * 100 + m_cardVariant);
        }
        const QPoint position = event->globalPosition().toPoint();
        m_owner->notifyWidgetDragPreview(m_cardKind * 100 + m_cardVariant, position, !m_owner->geometry().contains(position));
        event->accept();
    }

private:
    QImage previewImage() const
    {
        const qreal dpr = devicePixelRatioF();
        const QString key = QStringLiteral("%1:%2:%3x%4:%5:%6:%7:%8")
            .arg(m_cardKind).arg(m_cardVariant).arg(width()).arg(height())
            .arg(dpr, 0, 'g', 12).arg(DesktopWidget::globalFontSmoothing())
            .arg(m_owner->darkModeEnabled()).arg(m_owner->imageAntialiasingEnabled());
        if (const QImage* cached = previewCache().object(key))
            return *cached;

        const auto kind = static_cast<DesktopWidget::CardKind>(m_cardKind);
        const auto surface = kind == DesktopWidget::CardKind::Clock
                || kind == DesktopWidget::CardKind::Battery
            ? DesktopWidget::PreviewSurface::GalleryGlass
            : DesktopWidget::PreviewSurface::Solid;
        GalleryOpeningTiming timing("preview");
        QImage image = DesktopWidget::renderPreview(kind, m_cardVariant, size(), dpr, surface);
        timing.stage(qPrintable(key));
        if (!image.isNull()) {
            const int cost = qMax(1, int((image.sizeInBytes() + 1023) / 1024));
            previewCache().insert(key, new QImage(image), cost);
        }
        return image;
    }

    void paintCustomPreview(QPainter& painter)
    {
        // 自定义卡片展示名称、创作模式和尺寸，图库不启动脚本或网络请求。
        painter.scale(m_scale, m_scale);
        const QRectF card(0, 0, width() / m_scale, height() / m_scale);
        const auto drawText = [&](const QRectF& area, int flags, const QString& text) {
            // 自定义预览也经过统一字形入口，换行和裁剪沿用全局文字样式。
            style()->drawItemText(&painter, area.toAlignedRect(), flags, palette(), true, text);
        };
        const QColor foreground(m_custom.foreground);
        painter.setPen(QPen(QColor(255, 255, 255, 70), 1));
        painter.setBrush(QColor(m_custom.background));
        painter.drawRoundedRect(card.adjusted(.5, .5, -.5, -.5), 20, 20);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(m_custom.accent));
        painter.drawRoundedRect(QRectF(14, 13, 31, 25), 7, 7);
        QFont font = painter.font();
        font.setPixelSize(12);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(QColor(m_custom.background));
        drawText(QRectF(14, 13, 31, 25), Qt::AlignCenter,
                         m_custom.mode == QStringLiteral("html") ? QStringLiteral("</>") : QStringLiteral("Aa"));
        font.setPixelSize(14);
        painter.setFont(font);
        painter.setPen(foreground);
        drawText(QRectF(14, 47, card.width() - 28, 21), Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(m_title, Qt::ElideRight, int(card.width() - 28)));
        font.setPixelSize(10);
        font.setBold(false);
        painter.setFont(font);
        const QString size = m_cardVariant == 0 ? QStringLiteral("1 × 1")
                           : m_cardVariant == 1 ? QStringLiteral("2 × 1") : QStringLiteral("2 × 2");
        drawText(QRectF(14, 71, card.width() - 28, 17), Qt::AlignLeft | Qt::AlignVCenter,
                         (m_custom.mode == QStringLiteral("html") ? QStringLiteral("HTML") : QStringLiteral("低代码"))
                             + QStringLiteral(" · ") + size);
        if (card.height() > 180 && m_custom.mode == QStringLiteral("blocks")) {
            QStringList snippets;
            for (const auto& block : m_custom.blocks) {
                const QString text = block.value(QStringLiteral("text")).toString();
                if (!text.isEmpty()) snippets.append(text);
                if (snippets.size() >= 3) break;
            }
            drawText(QRectF(14, 101, card.width() - 28, card.height() - 139),
                             Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, snippets.join(QStringLiteral("\n")));
        }
        QColor hint = foreground;
        hint.setAlpha(165);
        painter.setPen(hint);
        drawText(QRectF(14, card.height() - 28, card.width() - 28, 16), Qt::AlignLeft | Qt::AlignVCenter,
                 QStringLiteral("拖到桌面添加"));
    }

    void updateTileSize()
    {
        setFixedSize(WidgetGeometry::gridWidgetSize(
            static_cast<DesktopWidget::CardKind>(m_cardKind), m_cardVariant,
            qMax(1, qRound(kPreviewCell * m_scale)),
            qMax(1, qRound(kPreviewGap * m_scale))));
    }
    QString m_title;
    QString m_subtitle;
    int m_cardKind = 0;
    int m_cardVariant = 0;
    int m_category = -1;
    CustomWidgets::Definition m_custom;
    QPoint m_press;
    bool m_dragging = false;
    WidgetLibraryDialog* m_owner = nullptr;
    qreal m_scale = 1.0;
};

class GalleryPreviewGrid final : public QWidget
{
public:
    explicit GalleryPreviewGrid(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setObjectName(QStringLiteral("galleryPreviewGrid"));
    }

    // 网格保持透明，避免空位残留装饰阴影。

};

}

WidgetLibraryDialog::~WidgetLibraryDialog()
{
    stopGalleryAnimation();
    if (m_transitionFrame) delete m_transitionFrame;
    NativeWindows::restoreApplicationWindows(m_hiddenApplicationWindows);
}

void WidgetLibraryDialog::refreshCustomWidgets()
{
    QList<WidgetLibraryDialog*> libraries;
    for (QWidget* widget : QApplication::allWidgets())
        if (auto* library = qobject_cast<WidgetLibraryDialog*>(widget))
            libraries.append(library);
    for (auto* library : std::as_const(libraries))
        library->reloadCustomWidgets();
}

void WidgetLibraryDialog::reloadCustomWidgets() {
    // Moving frames use an immutable snapshot. Apply only the newest catalog once settled.
    if (m_renderTimer.isActive()) {
        m_customReloadPending = true;
        m_customRefreshTimer.stop();
        return;
    }
    m_customReloadPending = false;
    // 保存可能发生在拖动期间，延后替换卡片，保证鼠标捕获与放置回调完整结束。
    for (QFrame *tile : std::as_const(m_tiles)) {
        if (static_cast<DragTile *>(tile)->interactionActive()) {
            m_customRefreshTimer.start(250);
            return;
        }
    }
    const auto definitions = CustomWidgets::load();
    QJsonArray catalog;
    for (const auto &definition : definitions)
        catalog.append(definition.toJson());
    const QByteArray snapshot = QJsonDocument(catalog).toJson(QJsonDocument::Compact);
    if (m_customCatalogSnapshot == snapshot) return;
    m_customCatalogSnapshot = snapshot;
    for (int i = m_tiles.size() - 1; i >= 0; --i) {
        if (m_tiles.at(i)->property("tileCategory").toInt() != kCustomCategory) continue;
        auto* tile = m_tiles.takeAt(i);
        m_tileLayout->removeWidget(tile);
        delete tile;
    }
    m_filterColumns = 0; // Removed custom tiles may be replaced at reused addresses.
    for (const auto& definition : definitions) {
        const QString subtitle = QStringLiteral("自定义小组件 · ")
            + (definition.mode == QStringLiteral("html") ? QStringLiteral("HTML") : QStringLiteral("低代码"));
        auto* tile = new DragTile(definition.name, subtitle, int(DesktopWidget::CardKind::Custom),
                                  definition.variant, kCustomCategory, this,
                                  m_interfaceScale * kGalleryContentZoom, definition);
        tile->setProperty("tileKind", int(DesktopWidget::CardKind::Custom));
        tile->setProperty("tileVariant", definition.variant);
        tile->setProperty("tileCategory", kCustomCategory);
        tile->setProperty("customDefinitionId", definition.id);
        tile->setProperty("tileSearch", (definition.name + QStringLiteral(" ") + subtitle).toLower());
        m_tiles.append(tile);
    }
    m_navButtons.at(kCustomCategory)->setVisible(!definitions.isEmpty());
    if (definitions.isEmpty() && m_selectedCategory == kCustomCategory)
        selectCategory(0);
    else
        applyTileFilter();
}

void WidgetLibraryDialog::refreshPreviews()
{
    previewCache().clear();
    if (!qApp)
        return;
    for (QWidget* widget : qApp->allWidgets()) {
        auto* library = qobject_cast<WidgetLibraryDialog*>(widget);
        if (!library)
            continue;
        for (QFrame* tile : std::as_const(library->m_tiles))
            tile->update();
        library->update();
    }
}

WidgetLibraryDialog::WidgetLibraryDialog(QWidget* parent)
    : LiquidGlassWidget(parent)
{
    setWindowTitle(QStringLiteral("小组件"));
    setProperty("windowTransitionsExcluded", true); // Own slide and fade as one transition.
    // 图库复用玻璃表面但作为交互面板置于应用上方，背景由 prepareBackdrop 提供。
    setPanelWindow();
    setLightSurface(true);
    setLiquidGlassSurface(LiquidGlassStyle::Surface::Gallery);
    setDesktopLayerEnabled(false);
    setDesktopCaptureEnabled(false);
    const AppSettings settings;
    setLiveBackdropEnabled(
        settings.value(QStringLiteral("appearance/liveBackdrop"), true).toBool());
    setGlassMargins(0);
    setGlassRadius(26.0 * m_interfaceScale);
    setRenderScale(float(qBound<qreal>(0.5,
        settings.value(QStringLiteral("performance/renderScale"), 0.60).toDouble(), 1.5)));
    Qt::WindowFlags flags = windowFlags();
    flags.setFlag(Qt::WindowStaysOnBottomHint, false);
    flags.setFlag(Qt::WindowStaysOnTopHint, true);
    flags.setFlag(Qt::WindowDoesNotAcceptFocus, false);
    flags.setFlag(Qt::Tool, true);
    flags.setFlag(Qt::FramelessWindowHint, true);
    setWindowFlags(flags);
    setAttribute(Qt::WA_ShowWithoutActivating, false);
    m_renderTimer.setTimerType(Qt::PreciseTimer);
    m_renderTimer.setInterval(16);
    m_liveBackdropTimer.setTimerType(Qt::PreciseTimer);
    m_liveBackdropTimer.setSingleShot(false);
    // 实时捕获独立于短暂的面板动画，显示时按实际显示器更新间隔。
    m_liveBackdropTimer.setInterval(activeDisplayInterval());
    connect(&m_liveBackdropTimer, &QTimer::timeout,
            this, &WidgetLibraryDialog::refreshBackdrop);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);
    setAttribute(Qt::WA_DeleteOnClose, false);
    // 图库比桌面卡片大，清除继承的最大尺寸约束。
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    setMinimumSize(320, 240);
    resize(kGalleryWidth, kGalleryHeight);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* body = new QWidget(this);
    body->setAttribute(Qt::WA_TranslucentBackground);
    body->setAttribute(Qt::WA_NoSystemBackground);
    body->setAutoFillBackground(false);
    auto* bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    auto* sidebar = new QFrame(body);
    m_sidebar = sidebar;
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(270);
    auto* sideLayout = new QVBoxLayout(sidebar);
    m_sideLayout = sideLayout;
    sideLayout->setContentsMargins(18, 22, 16, 18);
    sideLayout->setSpacing(5);

    auto* search = new AppText::LineEdit(sidebar);
    m_search = search;
    search->setPlaceholderText(QStringLiteral("搜索小组件"));
    m_searchIcon = search->addAction(QIcon(), QLineEdit::LeadingPosition);
    search->setClearButtonEnabled(true);
    search->setFixedHeight(36);
    sideLayout->addWidget(search);

    const QStringList navLabels = { QStringLiteral("所有小组件"), QStringLiteral("电池"),
                                     QStringLiteral("天气"), QStringLiteral("时钟"),
                                     QStringLiteral("词典"), QStringLiteral("音乐"), QStringLiteral("倒数日"),
                                     QStringLiteral("自定义小组件") };
    for (int i = 0; i < navLabels.size(); ++i) {
        auto* button = new QPushButton(navLabels.at(i), sidebar);
        button->setObjectName(i == 0 ? QStringLiteral("navSelected") : QStringLiteral("navButton"));
        button->setCursor(Qt::PointingHandCursor);
        button->setFlat(true);
        button->setFixedHeight(39);
        button->setIcon(makeNavIcon(i));
        button->setIconSize(QSize(27, 27));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setProperty("navCategory", i);
        m_navButtons.append(button);
        sideLayout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, i]() { selectCategory(i); });
    }
    sideLayout->addStretch(1);
    connect(search, &QLineEdit::textChanged, this, &WidgetLibraryDialog::applyTileFilter);

    auto* content = new QWidget(body);
    content->setAttribute(Qt::WA_TranslucentBackground);
    content->setAttribute(Qt::WA_NoSystemBackground);
    content->setAutoFillBackground(false);
    auto* contentLayout = new QVBoxLayout(content);
    m_contentLayout = contentLayout;
    contentLayout->setContentsMargins(30, 23, 25, 12);
    contentLayout->setSpacing(12);
    auto* sectionTitle = new AppText::Label(QStringLiteral("推荐"), content);
    m_sectionTitle = sectionTitle;
    sectionTitle->setObjectName(QStringLiteral("sectionTitle"));
    contentLayout->addWidget(sectionTitle);

    auto* scroll = new QScrollArea(content);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setAttribute(Qt::WA_TranslucentBackground);
    auto* scrollHost = new GalleryPreviewGrid(scroll);
    auto* tileLayout = new QGridLayout(scrollHost);
    m_tileLayout = tileLayout;
    for (const QString& name : {QStringLiteral("电池"), QStringLiteral("天气"),
                               QStringLiteral("时钟"), QStringLiteral("词典"),
                               QStringLiteral("音乐"), QStringLiteral("倒数日"), QStringLiteral("自定义小组件")}) {
        auto* heading = new AppText::Label(name, scrollHost);
        heading->setObjectName(QStringLiteral("categoryTitle"));
        m_categoryTitles.append(heading);
    }
    tileLayout->setContentsMargins(0, 0, 0, 12);
    tileLayout->setHorizontalSpacing(14);
    tileLayout->setVerticalSpacing(14);
    const auto addTile = [this](const QString& title, const QString& subtitle,
                                             int kind, int variant, int category) {
        auto* tile = new DragTile(title, subtitle, kind, variant, category,
                                  this, m_interfaceScale * kGalleryContentZoom);
        tile->setProperty("tileKind", kind);
        tile->setProperty("tileVariant", variant);
        tile->setProperty("tileCategory", category);
        tile->setProperty("tileSearch", (title + QStringLiteral(" ") + subtitle).toLower());
        m_tiles.append(tile);
    };
    addTile(QStringLiteral("状态"), QStringLiteral("查看本机和已连接蓝牙配件的电量。"), 0, 0, 1);
    addTile(QStringLiteral("状态"), QStringLiteral("查看本机和已连接蓝牙配件的电量。"), 0, 1, 1);
    addTile(QStringLiteral("状态"), QStringLiteral("查看本机和已连接蓝牙配件的电量。"), 0, 2, 1);
    addTile(QStringLiteral("天气 · 紧凑"), QStringLiteral("温度与天气"), 1, 0, 2);
    addTile(QStringLiteral("天气 · 详细"), QStringLiteral("地点与状态"), 1, 1, 2);
    addTile(QStringLiteral("天气 · 预报"), QStringLiteral("最高与最低温度"), 1, 2, 2);
    addTile(QStringLiteral("数字时钟"), QStringLiteral("显示当前时间"), 2, 2, 3);
    addTile(QStringLiteral("时钟 I"), QStringLiteral("显示当前时间"), 2, 0, 3);
    addTile(QStringLiteral("数字时钟 · 横向"), QStringLiteral("2×1 显示当前时间"), 2, 8, 3);
    addTile(QStringLiteral("每日单词"), QStringLiteral("随机单词与释义"), 3, 0, 4);
    addTile(QStringLiteral("词典详情"), QStringLiteral("单词、音标与释义"), 3, 1, 4);
    addTile(QStringLiteral("词典卡片"), QStringLiteral("轻量词汇提醒"), 3, 2, 4);
    addTile(QStringLiteral("音乐 · 紧凑"), QStringLiteral("专辑封面、曲目与播放按钮"), 4, 0, 5);
    addTile(QStringLiteral("音乐 · 正在播放"), QStringLiteral("液态玻璃、曲目信息与播放控制"), 4, 1, 5);
    addTile(QStringLiteral("倒数日"), QStringLiteral("重要日期、剩余天数与每年重复纪念日"), 5, 0, 6);
    addTile(QStringLiteral("倒数日 · 横向"), QStringLiteral("目标日期与天数，支持每年重复纪念日"), 5, 1, 6);
    addTile(QStringLiteral("世界时钟 · 横向"), QStringLiteral("并排显示四个城市的时间与时差"), 2, 7, 3);
    addTile(QStringLiteral("时钟 II"), QStringLiteral("深色表盘，显示当前时间"), 2, 1, 3);
    addTile(QStringLiteral("城市时钟 · 浅色"), QStringLiteral("显示城市时间"), 2, 3, 3);
    addTile(QStringLiteral("城市时钟 · 深色"), QStringLiteral("显示城市时间"), 2, 4, 3);
    addTile(QStringLiteral("世界时钟 · 四城"), QStringLiteral("四座城市的时间"), 2, 5, 3);
    addTile(QStringLiteral("世界时钟 · 三城"), QStringLiteral("三座城市的时间"), 2, 6, 3);
    tileLayout->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    scroll->setWidget(scrollHost);
    contentLayout->addWidget(scroll, 1);
    bodyLayout->addWidget(sidebar);
    bodyLayout->addWidget(content, 1);
    root->addWidget(body, 1);

    auto* footer = new QFrame(this);
    m_footer = footer;
    footer->setObjectName(QStringLiteral("footer"));
    footer->setFixedHeight(kFooterHeight);
    auto* footerLayout = new QHBoxLayout(footer);
    m_footerLayout = footerLayout;
    footerLayout->setContentsMargins(24, 0, 23, 0);
    auto* footerHint = new AppText::Label(QStringLiteral("将小组件拖至桌面…"), footer);
    footerHint->setObjectName(QStringLiteral("footerHint"));
    footerLayout->addWidget(footerHint);
    footerLayout->addStretch(1);
    auto* done = new QPushButton(QStringLiteral("完成"), footer);
    m_doneButton = done;
    done->setObjectName(QStringLiteral("doneButton"));
    done->setFixedSize(kDoneButtonWidth, kDoneButtonHeight);
    footerLayout->addWidget(done);
    root->addWidget(footer);
    connect(done, &QPushButton::clicked, this, &WidgetLibraryDialog::closeGallery);

    connect(this, &QtGlassFlowScene::darkModeChanged, this, &WidgetLibraryDialog::updateGalleryAppearance);
    updateScreenLayout();
    resetRecommendations();
    m_customRefreshTimer.setSingleShot(true);
    connect(&m_customRefreshTimer, &QTimer::timeout, this, &WidgetLibraryDialog::reloadCustomWidgets);
    reloadCustomWidgets();
    applyTileFilter();
}

int WidgetLibraryDialog::scaled(int value) const
{
    return qMax(1, qRound(value * m_interfaceScale * kGalleryContentZoom));
}

qreal WidgetLibraryDialog::fittedScaleForArea(const QRect& area, qreal scale)
{
    return qMin(qBound<qreal>(.4, scale, 2.0),
                qMin(qMax(1, area.width() - 32) / qreal(kGalleryWidth),
                     qMax(1, area.height() - 32) / qreal(kGalleryHeight)));
}

int WidgetLibraryDialog::tileColumnCount() const
{
    const int sidebarWidth = gallerySidebarWidth(width(), scaled(340), scaled(650));
    return qBound(2, (width() - sidebarWidth - scaled(55) - scaled(10) + scaled(kPreviewGap))
                     / (scaled(kPreviewCell) + scaled(kPreviewGap)), 8);
}

void WidgetLibraryDialog::updateScreenLayout() {
    QScreen *screen = isVisible() && m_desktopPrepared
                          ? QGuiApplication::screenAt(geometry().center())
                          : QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect area = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 800);
    const qreal newScale = fittedScaleForArea(
        area, AppSettings().value(QStringLiteral("appearance/scale"), 1.0).toDouble());
    const QSize preferred(qMax(1, qRound(kGalleryWidth * newScale)),
                          qMax(1, qRound(kGalleryHeight * newScale)));
    if (m_scaleApplied && qFuzzyCompare(m_interfaceScale, newScale) && m_preferredSize == preferred)
        return;
    const bool completingClose = isVisible() && m_closing;
    const bool completingOpen = isVisible() && !m_closing && m_transitionFrame;
    if (completingClose)
        hide(); // A layout update must not turn an accepted dismissal into an open panel.
    stopGalleryAnimation();
    if (!completingOpen && m_transitionFrame) {
        delete m_transitionFrame;
        m_transitionFrame = nullptr;
    }
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_closing = false;
    if (m_scaleApplied)
        previewCache().clear();
    m_filterColumns = 0;
    m_scaleApplied = true;
    m_interfaceScale = newScale;
    m_preferredSize = preferred;
    setGlassRadius(26.0 * m_interfaceScale);
    updateGalleryAppearance();
    if (m_sidebar)
        m_sidebar->setFixedWidth(gallerySidebarWidth(preferred.width(), scaled(340), scaled(650)));
    if (m_sideLayout) {
        m_sideLayout->setContentsMargins(scaled(18), scaled(22), scaled(16), scaled(18));
        m_sideLayout->setSpacing(scaled(5));
    }
    if (m_search)
        m_search->setFixedHeight(scaled(36));
    for (QPushButton *button : std::as_const(m_navButtons)) {
        button->setFixedHeight(scaled(39));
        button->setIconSize(QSize(scaled(27), scaled(27)));
    }
    if (m_contentLayout) {
        m_contentLayout->setContentsMargins(scaled(30), scaled(23), scaled(25), scaled(12));
        m_contentLayout->setSpacing(scaled(12));
    }
    if (m_tileLayout) {
        m_tileLayout->setContentsMargins(scaled(4), scaled(3), scaled(4), scaled(12));
        m_tileLayout->setHorizontalSpacing(scaled(kPreviewGap));
        m_tileLayout->setVerticalSpacing(scaled(kPreviewGap));
    }
    for (QFrame *tile : std::as_const(m_tiles))
        static_cast<DragTile *>(tile)->setScale(m_interfaceScale * kGalleryContentZoom);
    if (m_footer)
        m_footer->setFixedHeight(scaled(kFooterHeight));
    if (m_footerLayout)
        m_footerLayout->setContentsMargins(scaled(24), 0, scaled(23), 0);
    if (m_doneButton)
        m_doneButton->setFixedSize(scaled(kDoneButtonWidth), scaled(kDoneButtonHeight));

    setMinimumSize(qMin(scaled(340), preferred.width()), qMin(scaled(240), preferred.height()));
    resize(preferred);
    if (isVisible() && screen) {
        const int targetX = area.left() + (area.width() - width()) / 2;
        const int targetY = area.bottom() - height() - 8;
        move(targetX, targetY);
        m_backdropRect = geometry();
        m_backdropCaptureRect = m_backdropRect;
        ++m_backdropGeneration;
        m_initialBackdropPending = true;
        m_lastBackdropGeometry = {};
        if (!completingOpen) {
            refreshBackdrop();
            if (liveBackdropEnabled()) {
                m_liveBackdropTimer.setInterval(activeDisplayInterval());
                m_liveBackdropTimer.start();
            }
        }
    }
    applyTileFilter();
    updateBackdropFrame();
    if (completingOpen) {
        // Keep the old cover until the resized source has painted its first complete frame.
        finishGalleryAnimation();
    } else {
        setUpdatesEnabled(true);
        setRenderingSuspended(false);
    }
}

void WidgetLibraryDialog::updateGalleryAppearance() {
    const bool dark = darkModeEnabled();
    const QString ink = dark ? QStringLiteral("#edf3f4") : QStringLiteral("#14272e");
    const QString secondary = dark ? QStringLiteral("#c0cdd0") : QStringLiteral("#30474d");
    const QString chrome = dark ? QStringLiteral("255,255,255") : QStringLiteral("21,40,47");
    setStyleSheet(QStringLiteral(
        "WidgetLibraryDialog { background:transparent; color:%10; border:0; }"
        "QFrame#sidebar, QFrame#footer { background:transparent; border:0; }"
        "QLabel#sectionTitle, QLabel#categoryTitle { color:%11; font-size:%1px; font-weight:600; }"
        "QLabel#footerHint { color:%10; font-size:%2px; font-weight:500; }"
        "QPushButton#navButton, QPushButton#navSelected { text-align:left; border:0; border-radius:%3px; padding-left:%4px; color:%10; font-size:%2px; }"
        "QPushButton#navButton:hover { background:rgba(%12,20); }"
        "QPushButton#navSelected { background:rgba(%12,37); font-weight:600; }"
        "QPushButton#doneButton { background:#087cec; border:0; border-radius:%5px; color:white; font-size:%2px; font-weight:600; padding:0 %6px; }"
        "QPushButton#doneButton:hover { background:#268df3; }"
        "QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget { background:transparent; border:0; }"
        "QScrollBar:vertical { width:%7px; background:transparent; }"
        "QScrollBar::handle:vertical { background:rgba(%12,96); border-radius:%8px; min-height:%9px; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }")
        .arg(scaled(13)).arg(scaled(15)).arg(scaled(12)).arg(scaled(10))
        .arg(scaled(kDoneButtonHeight) / 2).arg(scaled(23)).arg(scaled(7)).arg(scaled(3)).arg(scaled(35))
        .arg(ink, secondary, chrome));
    if (m_search) {
        const int radius = qMin(scaled(18), scaled(36) / 2);
        m_searchIcon->setIcon(gallerySearchIcon(QColor(secondary)));
        m_search->setStyleSheet(QStringLiteral(
            "QLineEdit { border:%6px solid rgba(%5,44); border-radius:%1px; "
            "padding:0 %2px; color:%4; background:rgba(235,249,255,36); font-size:%3px; }"
            "QLineEdit:focus { border-color:#318cda; background:rgba(185,229,245,64); }")
            .arg(radius).arg(scaled(8)).arg(scaled(15)).arg(ink, chrome)
            .arg(qMax(2, scaled(3))));
        QPalette palette = m_search->palette();
        palette.setColor(QPalette::PlaceholderText, QColor(secondary));
        m_search->setPalette(palette);
    }
    update();
}

void WidgetLibraryDialog::resetRecommendations()
{
    // 六列宽的建议区：大卡居中，左侧预留一张横向卡片。
    m_recommendedTiles = {7, 14, 5, 0, 12, 4, 9, 3};
}

void WidgetLibraryDialog::selectCategory(int category)
{
    m_selectedCategory = category == 0 ? -1 : category;
    for (int i = 0; i < m_navButtons.size(); ++i) {
        auto* button = m_navButtons.at(i);
        button->setObjectName(i == category ? QStringLiteral("navSelected")
                                            : QStringLiteral("navButton"));
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
    if (m_sectionTitle)
        m_sectionTitle->setText(category == 0 ? QStringLiteral("推荐") : m_navButtons.at(category)->text());
    if (category == 0)
        resetRecommendations();
    applyTileFilter();
}

void WidgetLibraryDialog::applyTileFilter()
{
    if (!m_tileLayout)
        return;
    const QString query = m_search ? m_search->text().trimmed().toLower() : QString();
    const int columns = tileColumnCount();
    QList<QFrame*> visible;
    for (QFrame* tile : std::as_const(m_tiles)) {
        const bool matches = (m_selectedCategory < 0 || tile->property("tileCategory").toInt() == m_selectedCategory)
            && (query.isEmpty() || tile->property("tileSearch").toString().contains(query));
        if (matches) visible.append(tile);
    }
    if (m_filteredTiles == visible && m_filterColumns == columns
        && m_filterCategory == m_selectedCategory && m_filterEmptyQuery == query.isEmpty()
        && m_filterRecommendations == m_recommendedTiles) return;
    m_filteredTiles = visible;
    m_filterColumns = m_tileColumns = columns;
    m_filterCategory = m_selectedCategory;
    m_filterEmptyQuery = query.isEmpty();
    m_filterRecommendations = m_recommendedTiles;
    QWidget* host = m_tileLayout->parentWidget();
    if (host) host->setUpdatesEnabled(false);
    while (QLayoutItem* item = m_tileLayout->takeAt(0)) delete item;
    for (QLabel* title : std::as_const(m_categoryTitles)) title->hide();
    for (QFrame* tile : std::as_const(m_tiles)) {
        const bool show = visible.contains(tile);
        if (tile->isHidden() == show) tile->setVisible(show);
    }
    // 每个分区按真实网格跨度填空，正方形、横向与大卡片共用同一间距。
    int nextRow = 0;
    const auto placeTiles = [&](const QList<QFrame*>& group, int groupColumns) {
        QSet<QPair<int, int>> occupied;
        int rows = 0;
        for (QFrame* tile : group) {
            const auto kind = static_cast<DesktopWidget::CardKind>(tile->property("tileKind").toInt());
            const int variant = tile->property("tileVariant").toInt();
            const int w = WidgetGeometry::gridColumnSpan(kind, variant);
            const int h = WidgetGeometry::gridRowSpan(kind, variant);
            bool placed = false;
            for (int row = 0; !placed; ++row) {
                for (int col = 0; col + w <= groupColumns; ++col) {
                    bool free = true;
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x)
                            free = free && !occupied.contains({row + y, col + x});
                    if (!free) continue;
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x)
                            occupied.insert({row + y, col + x});
                    m_tileLayout->addWidget(tile, nextRow + row, col, h, w, Qt::AlignTop | Qt::AlignLeft);
                    rows = qMax(rows, row + h);
                    placed = true;
                    break;
                }
            }
        }
        nextRow += rows;
    };
    if (m_selectedCategory < 0 && query.isEmpty()) {
        QList<QFrame*> recommended;
        for (int index : std::as_const(m_recommendedTiles))
            if (index >= 0 && index < m_tiles.size())
                recommended.append(m_tiles.at(index));
        placeTiles(recommended, qMin(columns, kRecommendedColumnCount));
        for (int category = 1; category <= m_categoryTitles.size(); ++category) {
            QList<QFrame*> group;
            for (QFrame* tile : visible)
                if (!recommended.contains(tile) && tile->property("tileCategory").toInt() == category)
                    group.append(tile);
            if (group.isEmpty()) continue;
            QLabel* title = m_categoryTitles.at(category - 1);
            title->setFixedHeight(scaled(42));
            title->show();
            m_tileLayout->addWidget(title, nextRow++, 0, 1, columns);
            placeTiles(group, columns);
        }
    } else {
        placeTiles(visible, columns);
    }
    if (m_sectionTitle && m_selectedCategory < 0)
        m_sectionTitle->setText(query.isEmpty() ? QStringLiteral("建议") : QStringLiteral("搜索结果"));
    m_tileLayout->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    if (host) host->setUpdatesEnabled(true);
}

void WidgetLibraryDialog::mousePressEvent(QMouseEvent* event)
{
    // 预览项处理鼠标捕获，图库背景保持固定。
    event->accept();
}

void WidgetLibraryDialog::mouseMoveEvent(QMouseEvent* event)
{
    event->accept();
}

void WidgetLibraryDialog::mouseReleaseEvent(QMouseEvent* event)
{
    event->accept();
}

bool WidgetLibraryDialog::event(QEvent* event)
{
    if (event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        closeGallery();
        return true;
    }
    // Activation events can outlive a foreground change or an explicit reopen.
    // Owned menus/dialogs must not dismiss the gallery that contains their actions.
    if (event->type() == QEvent::WindowDeactivate && !m_closing) {
        const quint64 presentation = m_presentationGeneration;
        QTimer::singleShot(0, this, [this, presentation] {
            if (presentation != m_presentationGeneration || !isVisible() || m_closing)
                return;
            const auto belongsHere = [this](QWidget *candidate) {
                for (; candidate; candidate = candidate->parentWidget())
                    if (candidate == this)
                        return true;
                return false;
            };
            const bool activeHere = belongsHere(QApplication::activeWindow()) ||
                              belongsHere(QApplication::activePopupWidget());
            if (!activeHere)
                closeGallery();
        });
        return true;
    }
    return LiquidGlassWidget::event(event);
}

void WidgetLibraryDialog::prepareBackdrop()
{
    GalleryOpeningTiming timing("prepare");
    updateScreenLayout();
    timing.stage("layout");
    m_initialBackdropPending = true;
    if (!m_desktopPrepared) {
        QSet<WId> preserved;
        // 保留桌面卡片及本应用面板，其他应用在整个添加会话内保持隐藏。
        for (QWidget* widget : QApplication::topLevelWidgets())
            if (dynamic_cast<LiquidGlassWidget*>(widget) && widget->isVisible())
                if (const WId id = widget->internalWinId()) preserved.insert(id);
        timing.stage("preserved-handles");
        m_hiddenApplicationWindows = NativeWindows::hideApplicationWindows(preserved);
        m_desktopPrepared = true;
    }
    timing.stage("native-hide");
    selectCategory(0);
    preparePanelOpening();
    timing.stage("category-layer");
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;

    const QRect area = screen->availableGeometry();
    const int targetWidth = m_preferredSize.width();
    const int targetHeight = m_preferredSize.height();
    setMinimumSize(qMin(scaled(340), targetWidth), qMin(scaled(240), targetHeight));
    const int targetX = area.left() + (area.width() - targetWidth) / 2;
    const int targetY = area.bottom() - targetHeight - 8;
    m_backdropRect = QRect(targetX, targetY, targetWidth, targetHeight);
    m_backdropCaptureRect = QRect(targetX, targetY, targetWidth,
        qMax(1, area.bottom() - targetY + 1));
    setGeometry(m_backdropRect);
    timing.stage("geometry");

    // Reuse wallpaper immediately; do not block opening on screen capture.
    m_backdropCanvas = desktopWallpaper(m_backdropCaptureRect,
        screen->devicePixelRatio() * qMin(1.0f, renderScale()));
    timing.stage("wallpaper");
    m_lastBackdropGeometry = {};
    updateBackdropFrame();
    // Start below the screen so mapping cannot flash the final panel.
    setGeometry(targetX, area.bottom() + 2, targetWidth, targetHeight);
    timing.stage("complete");
}

void WidgetLibraryDialog::resizeEvent(QResizeEvent* event)
{
    LiquidGlassWidget::resizeEvent(event);
    if (!m_tileLayout || !m_sidebar)
        return;
    const int sidebarWidth = gallerySidebarWidth(width(), scaled(340), scaled(650));
    m_sidebar->setVisible(sidebarWidth > 0);
    if (sidebarWidth > 0)
        m_sidebar->setFixedWidth(sidebarWidth);
    const int columns = tileColumnCount();
    if (columns == m_tileColumns)
        return;
    applyTileFilter();
}

void WidgetLibraryDialog::updateBackdropFrame()
{
    if (m_backdropCanvas.isNull() || m_backdropCaptureRect.isNull())
        return;
    const QRect currentGeometry = geometry();
    if (currentGeometry == m_lastBackdropGeometry)
        return;

    const qreal sx = m_backdropCanvas.width()
                     / qreal(m_backdropCaptureRect.width());
    const qreal sy = m_backdropCanvas.height()
                     / qreal(m_backdropCaptureRect.height());
    const QSize frameSize(qMax(1, qRound(currentGeometry.width() * sx)),
                          qMax(1, qRound(currentGeometry.height() * sy)));
    const QRect requested(qRound((currentGeometry.x() - m_backdropCaptureRect.x()) * sx),
                          qRound((currentGeometry.y() - m_backdropCaptureRect.y()) * sy),
                          frameSize.width(), frameSize.height());
    const QRect source = requested.intersected(m_backdropCanvas.rect());

    // 稳定面板的捕获矩形与显示矩形一致，直接共享原始像素，避免整面分配和格式转换。
    if (requested == m_backdropCanvas.rect() && m_backdropCanvas.format() == QImage::Format_RGB32) {
        m_lastBackdropGeometry = currentGeometry;
        if (m_backdropCanvas != m_lastBackdropImage) {
            m_lastBackdropImage = m_backdropCanvas;
            setBackgroundImage(m_lastBackdropImage);
        }
        return;
    }

    QImage frame(frameSize, QImage::Format_RGBA8888);
    frame.fill(Qt::transparent);
    if (!source.isEmpty()) {
        QPainter painter(&frame);
        const QRect destination(source.x() - requested.x(),
                                source.y() - requested.y(),
                                source.width(), source.height());
        painter.drawImage(destination, m_backdropCanvas, source);

        // DPI 舍入或屏幕边缘导致捕获缺列时，只延展最近边缘像素，避免露出黑色条带。
        const QRect full = frame.rect();
        if (destination.left() > full.left()) {
            painter.drawImage(QRect(full.left(), destination.top(),
                                    destination.left(), destination.height()),
                              m_backdropCanvas,
                              QRect(source.left(), source.top(), 1, source.height()));
        }
        if (destination.right() < full.right()) {
            painter.drawImage(QRect(destination.right() + 1, destination.top(),
                                    full.right() - destination.right(), destination.height()),
                              m_backdropCanvas,
                              QRect(source.right(), source.top(), 1, source.height()));
        }
        if (destination.top() > full.top()) {
            painter.drawImage(QRect(destination.left(), full.top(),
                                    destination.width(), destination.top()),
                              m_backdropCanvas,
                              QRect(source.left(), source.top(), source.width(), 1));
        }
        if (destination.bottom() < full.bottom()) {
            painter.drawImage(QRect(destination.left(), destination.bottom() + 1,
                                    destination.width(), full.bottom() - destination.bottom()),
                              m_backdropCanvas,
                              QRect(source.left(), source.bottom(), source.width(), 1));
        }
    }
    m_lastBackdropGeometry = currentGeometry;
    if (frame == m_lastBackdropImage)
        return;
    m_lastBackdropImage = frame;
    setBackgroundImage(m_lastBackdropImage);
}

void WidgetLibraryDialog::refreshBackdrop()
{
    if ((!liveBackdropEnabled() && !m_initialBackdropPending) || desktopDragActive() || !isVisible() || m_backdropCaptureRect.isNull()
        || m_liveCapturesInFlight >= 2
        || m_renderTimer.isActive())
        return;
    // 仅捕获当前面板区域；同时最多两个请求，避免堆积过时帧。
    const QRect area = geometry();
    const quint64 generation = m_backdropGeneration;
    ++m_liveCapturesInFlight;
    requestDesktopComposite(area, [this, generation](QImage image) {
        m_liveCapturesInFlight = qMax(0, m_liveCapturesInFlight - 1);
        if (!isVisible() || desktopDragActive() || m_renderTimer.isActive() || generation != m_backdropGeneration)
            return;
        if (!image.isNull()) {
            m_initialBackdropPending = false;
            ++m_liveBackdropSamples;
        }
        if (!image.isNull() && image != m_backdropCanvas) {
            m_unchangedBackdropSamples = 0;
            m_backdropCanvas = std::move(image);
            m_backdropRect = geometry();
            m_backdropCaptureRect = m_backdropRect;
            ++m_liveBackdropFrames;
            m_lastBackdropGeometry = QRect();
            updateBackdropFrame();
        } else if (!image.isNull()) {
            m_unchangedBackdropSamples = qMin(512, m_unchangedBackdropSamples + 1);
        }
        // 变化背景维持显示器节奏，静止时仅每百毫秒探测一次。
        const int pollInterval = qMax(1, activeDisplayInterval() / 2);
        const int interval = m_unchangedBackdropSamples >= qMax(3, 350 / pollInterval)
            ? qMax(100, activeDisplayInterval()) : pollInterval;
        if (m_liveBackdropTimer.interval() != interval)
            m_liveBackdropTimer.setInterval(interval);
    });
}

void WidgetLibraryDialog::hideEvent(QHideEvent* event)
{
    ++m_presentationGeneration;
    stopGalleryAnimation();
    m_customRefreshTimer.stop();
    m_closing = false;
    if (m_transitionFrame) { delete m_transitionFrame; m_transitionFrame = nullptr; }
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setUpdatesEnabled(true);
    setRenderingSuspended(false);
    ++m_backdropGeneration;
    m_renderTimer.stop();
    m_liveBackdropTimer.stop();
    LiquidGlassWidget::hideEvent(event);
    NativeWindows::restoreApplicationWindows(m_hiddenApplicationWindows);
    m_hiddenApplicationWindows.clear();
    m_desktopPrepared = false;
    m_initialBackdropPending = false;
}

void WidgetLibraryDialog::showEvent(QShowEvent *event) {
    ++m_presentationGeneration;
    GalleryOpeningTiming timing("show");
    reloadCustomWidgets();
    timing.stage("catalog");
    if (!m_desktopPrepared)
        prepareBackdrop();
    LiquidGlassWidget::showEvent(event);
    timing.stage("base");
    m_search->setFocus(Qt::OtherFocusReason);
    m_closing = false;
    m_unchangedBackdropSamples = 0;
    ++m_backdropGeneration;
    m_renderTimer.stop();
    raise();
    animateGallery(false);
    timing.stage("complete");
}

void WidgetLibraryDialog::paintOverlay(QPainter& painter)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath outline;
    const qreal stroke = 1.0 / devicePixelRatioF();
    const qreal innerRadius = qMax(0.0, glassRadius() - stroke);
    outline.addRoundedRect(QRectF(rect()).adjusted(stroke, stroke, -stroke, -stroke),
                           innerRadius, innerRadius);
    painter.setClipPath(outline, Qt::IntersectClip);
    const bool dark = darkModeEnabled();
    const QColor divider = dark ? QColor(227, 241, 240, 36) : QColor(28, 51, 51, 37);
    const auto panelArea = [&](QWidget* panel) {
        if (!panel || !panel->isVisible()) return QRectF();
        return QRectF(panel->mapTo(this, QPoint()), panel->size());
    };
    const QRectF sidebar = panelArea(m_sidebar);
    const QRectF footer = panelArea(m_footer);
    if (!sidebar.isEmpty()) {
        painter.setPen(divider);
        painter.drawLine(sidebar.topRight(), sidebar.bottomRight());
    }
    if (!footer.isEmpty()) {
        if (materialStyle() == LiquidGlassStyle::Style::LiquidGlass) {
            QLinearGradient veil(footer.topLeft(), footer.bottomLeft());
            const float transparency = liquidGlassTransparency();
            // 透明端加强底栏的反射，磨砂端保留暗色底板原有的明度。
            if (dark) {
                veil.setColorAt(0, QColor(126, 140, 125, qRound(104 * transparency)));
                veil.setColorAt(1, QColor(126, 140, 125, qRound(40 * transparency)));
            } else {
                const int alpha = qRound(32 * transparency);
                veil.setColorAt(0, QColor(246, 250, 248, 120 + alpha));
                veil.setColorAt(1, QColor(246, 250, 248, 112 + alpha));
            }
            painter.fillRect(footer, veil);
        }
        painter.setPen(divider);
        painter.drawLine(footer.topLeft(), footer.topRight());
    }
    // Inset reflection and edge occlusion give the panel depth without painting
    // shadows into empty preview-grid cells.
    painter.setClipping(false);
    QLinearGradient rim(0, 0, 0, height());
    rim.setColorAt(0, QColor(255, 255, 255, dark ? 128 : 205));
    rim.setColorAt(.34, QColor(255, 255, 255, 20));
    rim.setColorAt(1, QColor(4, 20, 24, dark ? 125 : 70));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QBrush(rim), 1.4 / devicePixelRatioF()));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5),
        glassRadius() - 1.5, glassRadius() - 1.5);
    for (int layer = 0; layer < 5; ++layer) {
        painter.setPen(QPen(QColor(0, 12, 16, 12 - layer * 2), 1.0));
        const qreal inset = layer + 2.5;
        painter.drawRoundedRect(QRectF(rect()).adjusted(inset, inset + 1, -inset, -inset),
            glassRadius() - inset, glassRadius() - inset);
    }
    painter.restore();
}

void WidgetLibraryDialog::closeGallery() {
    if (isVisible() && !m_closing)
        animateGallery(true);
}

void WidgetLibraryDialog::stopGalleryAnimation() {
    ++m_transitionGeneration;
    m_renderTimer.stop();
    disconnect(m_transitionRestoreConnection);
    m_transitionRestoreConnection = {};
    if (m_slideAnimation) {
        m_slideAnimation->stop();
        m_slideAnimation->setTargetObject(nullptr);
    }
}

void WidgetLibraryDialog::showGallery() {
    ++m_presentationGeneration;
    updateScreenLayout();
    reloadCustomWidgets();
    if (!isVisible()) {
        prepareBackdrop();
        show();
    } else if (m_closing) {
        animateGallery(false);
    }
    raise();
    activateWindow();
}

void WidgetLibraryDialog::finishGalleryAnimation() {
    m_renderTimer.stop();
    if (m_closing) {
        if (m_transitionFrame)
            m_transitionFrame->hide();
        hide();
        return;
    }
    if (m_customReloadPending)
        reloadCustomWidgets();
    if (m_transitionFrame) {
        m_transitionFrame->setGeometry(m_backdropRect);
        m_transitionFrame->setWindowOpacity(1);
    }
    setUpdatesEnabled(true);
    setRenderingSuspended(false);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setWindowOpacity(1);
    // Keep the cover until the restored source is painted, including interrupted layouts.
    update();
    const QPointer<QWidget> completedFrame = m_transitionFrame;
    const quint64 generation = m_transitionGeneration;
    disconnect(m_transitionRestoreConnection);
    m_transitionRestoreConnection = connect(
        this, &QtGlassFlowScene::frameRendered, this,
        [this, completedFrame, generation] {
            if (generation != m_transitionGeneration)
                return;
            QTimer::singleShot(activeDisplayInterval(), this, [this, completedFrame, generation] {
                if (generation != m_transitionGeneration || m_closing || !isVisible() ||
                    m_transitionFrame != completedFrame)
                    return;
                if (m_transitionFrame) {
                    delete m_transitionFrame;
                    m_transitionFrame = nullptr;
                }
                if (liveBackdropEnabled())
                    m_liveBackdropTimer.start(activeDisplayInterval());
                refreshBackdrop();
            });
        },
        Qt::SingleShotConnection);
}

void WidgetLibraryDialog::animateGallery(bool closing) {
    GalleryOpeningTiming timing(closing ? "close-animation" : "open-animation");
    const bool reversing = bool(m_transitionFrame);
    const QRect currentFrameGeometry = reversing ? m_transitionFrame->geometry() : QRect();
    stopGalleryAnimation();
    m_liveBackdropTimer.stop();
    ++m_backdropGeneration; // Discard readbacks submitted before this transition.
    m_closing = closing;
    const QRect lowered = m_backdropRect.translated(0, m_backdropRect.height());
    const QRect destination = closing ? lowered : m_backdropRect;
    const QRect start = reversing ? currentFrameGeometry : (closing ? m_backdropRect : lowered);
    const int duration = start == destination ? 0
        : SettingsAppearance::motion(this, qCeil(gallerySpringSettlingSeconds() * 1000));
    if (!duration) {
        setGeometry(m_backdropRect);
        setWindowOpacity(1);
        if (closing)
            hide();
        else
            finishGalleryAnimation();
        return;
    }
    // Resolve one complete frame at the final geometry. Only this fixed raster
    // window travels: no per-tick GL blur, text paint, crop or texture upload.
    if (!m_transitionFrame) {
        setWindowOpacity(closing ? windowOpacity() : 0);
        setGeometry(m_backdropRect);
        updateBackdropFrame();
        timing.stage("geometry");
        const QPixmap snapshot = grab();
        timing.stage("snapshot");
        if (snapshot.isNull()) {
            finishGalleryAnimation();
            return;
        }
        auto *frame = new GalleryTransitionFrame(snapshot, this);
        frame->setGeometry(start);
        m_transitionFrame = frame;
        frame->show();
        frame->repaint();
        timing.stage("raster-window");
        // The raster freezes itself after its first exposed paint uploads the pixels.
        frame->raise();
    }
    setUpdatesEnabled(false);
    setWindowOpacity(0);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setRenderingSuspended(true);
    m_transitionSourceFrames = frameRevision();
    if (!m_slideAnimation)
        m_slideAnimation = new QPropertyAnimation(nullptr, "geometry", this);
    // The target stays detached while configuring a reversal from its displayed position.
    m_slideAnimation->setDuration(duration);
    QEasingCurve spring;
    spring.setCustomType(gallerySpringProgress);
    m_slideAnimation->setEasingCurve(spring);
    m_slideAnimation->setStartValue(start);
    m_slideAnimation->setEndValue(destination);
    m_slideAnimation->setCurrentTime(0);
    m_slideAnimation->setTargetObject(m_transitionFrame);
    m_slideAnimation->start();
    // The Qt animation driver ticks at ~16 ms. Half-refresh sampling avoids
    // missing a compositor latch on 60 Hz and scales with faster displays.
    // Only native geometry changes; the raster contents stay untouched.
    m_slideAnimation->pause();
    m_renderTimer.disconnect(this);
    m_renderTimer.setTimerType(Qt::PreciseTimer);
    m_renderTimer.setInterval(qMax(1, activeDisplayInterval() / 2));
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    connect(&m_renderTimer, &QTimer::timeout, this, [this, clock, duration, destination] {
        const int time = int(clock->elapsed());
        if (!m_transitionFrame) {
            m_renderTimer.stop();
            return;
        }
        if (time >= duration || SettingsAppearance::motionSpeed(this) == 0) {
            m_renderTimer.stop();
            m_slideAnimation->stop();
            m_transitionFrame->setGeometry(destination);
            finishGalleryAnimation();
            return;
        }
        m_slideAnimation->setCurrentTime(time);
    });
    m_renderTimer.start();
    timing.stage("started");
}

void WidgetLibraryDialog::notifyWidgetDropped(int kind, const QPoint &globalPos) {
    emit widgetDropped(kind, globalPos);
}

void WidgetLibraryDialog::notifyCustomWidgetDropped(const QString &definitionId,
                                                    const QPoint &globalPos) {
    emit customWidgetDropped(definitionId, globalPos);
}

void WidgetLibraryDialog::notifyWidgetDragStarted(int kind)
{
    emit widgetDragStarted(kind);
}

void WidgetLibraryDialog::notifyWidgetDragFinished(int kind)
{
    emit widgetDragFinished(kind);
}

void WidgetLibraryDialog::notifyWidgetDragPreview(int kind, const QPoint& globalPos,
                                                   bool visible)
{
    emit widgetDragPreview(kind, globalPos, visible);
}
