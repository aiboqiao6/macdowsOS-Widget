#include "widgets/desktopwidget.h"
#include "rendering/textpaintdevice.h"
#include "widgets/widgetgeometry.h"
#include "widgets/cardmetrics.h"
#include "rendering/graphicsquality.h"
#include <QPainter>
#include <QElapsedTimer>
#include <QDebug>
#include <QPointer>
#include "ui/htmlwidgetview.h"
#include <QtMath>

using namespace CardMetrics;
using namespace WidgetGeometry;

QImage DesktopWidget::renderPreview(CardKind kind, int variant, const QSize& size,
                                    qreal devicePixelRatio, PreviewSurface surface)
{
    if (size.isEmpty())
        return {};
    QElapsedTimer timing;
    if (qEnvironmentVariableIsSet("WIDGET_PROFILE_GALLERY")) timing.start();
    const auto stage = [&](const char* name) {
        if (timing.isValid())
            qInfo() << "gallery_preview" << int(kind) << variant << name << "elapsed_ms" << timing.nsecsElapsed() / 1e6;
    };
    DesktopWidget preview(nullptr, kind, false,
                          QStringLiteral("gallery-preview"), variant, true);
    preview.m_previewSurface = surface;
    stage("constructed");
    // 图库展示离线示例内容，不让未启动的数据服务留下加载占位。
    switch (kind) {
    case CardKind::Weather:
        preview.m_weatherSunrise = QTime(7, 22);
        preview.m_weatherSunset = QTime(18, 23);
        preview.m_weatherHumidity = QStringLiteral("66%");
        preview.m_weatherWind = QStringLiteral("东北风 2级");
        preview.m_weatherAirQuality = QStringLiteral("42");
        preview.m_weatherRain = QStringLiteral("0 mm");
        preview.m_weatherLocation = QStringLiteral("北京");
        preview.m_weatherTemperature = QStringLiteral("21");
        preview.m_weatherDescription = QStringLiteral("晴朗无云");
        preview.m_weatherHigh = QStringLiteral("26");
        preview.m_weatherLow = QStringLiteral("19");
        preview.m_weatherCode = 0;
        for (int i = 0; i < 6; ++i)
            preview.m_weatherHours.append({QStringLiteral("%1时").arg(10 + i),
                                           QString::number(21 + i % 3), 0, false});
        for (int i = 0; i < 5; ++i)
            preview.m_weatherDays.append({QStringLiteral("周%1").arg(i + 1),
                                          QString::number(26 + i % 3), QStringLiteral("19"), 0, false});
        break;
    case CardKind::Dictionary:
        preview.m_dictionaryWord = QStringLiteral("serendipity");
        preview.m_dictionaryPhonetic = QStringLiteral("/ˌserənˈdɪpəti/");
        preview.m_dictionaryPartOfSpeech = QStringLiteral("n. 名词");
        preview.m_dictionaryDefinition = QStringLiteral("不期而遇的美好；意外发现的幸运。");
        break;
    case CardKind::Battery:
        preview.m_hasBattery = true;
        preview.m_batteryLevel = 95;
        preview.m_hostDeviceName = QStringLiteral("MacBook Air");
        preview.m_connectedDevices = {{QStringLiteral("Maus@LOFREE"), 45, 1}};
        break;
    case CardKind::Countdown:
        preview.m_countdown.title = QStringLiteral("下次旅行");
        break;
    default:
        break;
    }
    // 保留卡片真实网格比例，不强行拉伸到图库统一矩形。
    const QSize reference = gridWidgetSize(kind, variant, gridBaseCell(),
                                           qRound(gridBaseGap()));
    QSize renderSize = reference;
    renderSize.scale(size, Qt::KeepAspectRatio);
    renderSize = renderSize.expandedTo(QSize(1, 1));
    preview.m_widgetScale = qMin(renderSize.width() / qreal(reference.width()),
                             renderSize.height() / qreal(reference.height()));
    preview.setMinimumSize(0, 0);
    preview.setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    preview.resize(renderSize);

    // 未显示的 GL 窗口可能没有帧缓冲；直接向图像调用相同内容绘制，避免空白预览。
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatio);
    QImage image(QSize(qMax(1, qRound(renderSize.width() * dpr)),
                      qMax(1, qRound(renderSize.height() * dpr))),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    GraphicsQuality::Scope imageQuality(preview.imageAntialiasingEnabled());
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    // 磨砂缩略图保留独立底色，图库的玻璃缩略图透出面板背景。
    const QRectF card{QPointF(), QSizeF(renderSize)};
    const qreal radius = LiquidGlassStyle::cardCornerRadius() * preview.m_widgetScale;
    QLinearGradient rim(card.topLeft(), card.bottomRight());
    rim.setColorAt(0, preview.darkModeEnabled() ? QColor(143, 194, 204, 92)
                                            : QColor(122, 130, 142, 64));
    rim.setColorAt(.48, QColor(143, 194, 204, 22));
    rim.setColorAt(1, preview.darkModeEnabled() ? QColor(143, 194, 204, 48)
                                            : QColor(122, 130, 142, 32));
    painter.setPen(QPen(QBrush(rim), 1.0));
    const bool dark = preview.darkModeEnabled();
    const QColor fill = surface == PreviewSurface::GalleryGlass
        ? (dark ? QColor(3, 13, 15, 208) : QColor(14, 28, 30, 162))
        : (dark ? QColor(3, 16, 19, 250) : QColor(248, 250, 253, 246));
    painter.setBrush(fill);
    painter.drawRoundedRect(card.adjusted(.5 / dpr, .5 / dpr, -.5 / dpr, -.5 / dpr),
                            radius, radius);
    stage("background");
    preview.paintOverlay(painter);
    stage("painted");
    painter.end();
    return image;
}

QList<DesktopWidget*> DesktopWidget::desktopInstances()
{
    QList<DesktopWidget*> result;
    for (auto* widget : s_instances) if (widget && !widget->m_previewOnly) result.append(widget);
    return result;
}
DesktopWidget* DesktopWidget::createSidebarWidget(QWidget* owner, CardKind kind,
    const QString& id, int variant, const QString& definitionId)
{
    CustomWidgets::Definition custom;
    if (kind == CardKind::Custom) {
        const auto definitions = CustomWidgets::load();
        for (const auto& definition : definitions)
            if (definition.id == definitionId) {
                custom = definition;
                break;
            }
        if (custom.id.isEmpty())
            return nullptr;
    }
    auto* widget = new DesktopWidget(owner, kind, false, id, variant, false, true);
    if (kind == CardKind::Custom) {
        custom.variant = widget->cardVariant();
        widget->m_custom = custom;
        widget->applyCustomContent();
    }
    return widget;
}

QSize DesktopWidget::sidebarSize(int targetWidth) const
{
    return QSize(targetWidth, width() > 0 ? qMax(1, qRound(height() * targetWidth / qreal(width()))) : targetWidth);
}

void DesktopWidget::refreshSidebarContent()
{
    if (!m_customView)
        return;
    if (!m_sidebarCapturePending && m_customView->hasLoaded()) {
        m_sidebarCapturePending = true;
        QPointer<DesktopWidget> guard(this);
        m_customView->capturePreview([guard](QImage preview) {
            if (!guard) return;
            guard->m_sidebarCapturePending = false;
            if (!preview.isNull()) guard->m_sidebarCustomPreview = std::move(preview);
        });
    }
}

void DesktopWidget::paintSidebar(QPainter& painter, const QRectF& target)
{
    if (size().isEmpty() || target.isEmpty())
        return;
    painter.save();
    painter.translate(target.topLeft());
    painter.scale(target.width() / width(), target.height() / height());
    paintOverlay(painter);
    if (m_customView) {
        const QRect content = m_customView->geometry();
        if (!m_sidebarCustomPreview.isNull())
            painter.drawImage(content, m_sidebarCustomPreview);
        else {
            QFont textFont = font();
            textFont.setPixelSize(qMax(12, qRound(13 * m_widgetScale)));
            painter.setFont(textFont);
            painter.setPen(QColor(218, 235, 243));
            AppText::drawText(painter, content.adjusted(12, 8, -12, -8), Qt::AlignCenter | Qt::TextWordWrap,
                m_customView->errorText().isEmpty()
                    ? QStringLiteral("HTML 内容预览正在加载\n点击卡片打开原小组件")
                    : m_customView->errorText());
        }
    }
    painter.restore();
}

QImage DesktopWidget::renderSidebar(int targetWidth, qreal dpr)
{
    const QSize logical = sidebarSize(targetWidth);
    QImage image((QSizeF(logical) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    refreshSidebarContent();
    QPainter painter(&image);
    paintSidebar(painter, QRectF(QPointF(), QSizeF(logical)));
    return image;
}

void DesktopWidget::setShellVisibility(const std::function<bool(const QScreen*)>& visibleOnScreen)
{
    for (auto* widget : desktopInstances()) {
        const bool visible = visibleOnScreen(widget->screen());
        if (!visible && !widget->m_shellHidden) {
            widget->m_beforeShellVisible = widget->wantsVisible();
            widget->setUserVisible(false);
            widget->m_shellHidden = true;
        } else if (visible && widget->m_shellHidden) {
            widget->m_shellHidden = false;
            widget->setUserVisible(widget->m_beforeShellVisible);
        }
    }
    updateTrayVisibilityLabel();
}
void DesktopWidget::setShellDimmed(bool dimmed)
{
    for (auto* widget : desktopInstances()) {
        if (widget->m_shellDimmed == dimmed)
            continue;
        widget->m_shellDimmed = dimmed;
        widget->update();
    }
}
