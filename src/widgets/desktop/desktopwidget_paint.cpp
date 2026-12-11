#include "desktopwidget.h"
#include "widgetgeometry.h"
#include "widgets/cards/cardink.h"
#include "widgets/cards/musiccard.h"
#include "widgets/cards/systemresourcecard.h"
#include <QPainter>
#include <QPainterPath>
#include "rendering/responsivelayout.h"

void DesktopWidget::paintOverlay(QPainter& painter)
{
    const qreal scale = cardPaintScale();
    painter.save();
    GraphicsQuality::Scope imageQuality(imageAntialiasingEnabled());
    // 桌面液态玻璃在两种外观下均使用浅色文字和刻度，独立缩略图沿用自身底色。
    const bool desktopLiquidGlass = !m_previewOnly
        && materialStyle() == LiquidGlassStyle::Style::LiquidGlass;
    const bool previousInk = CardInk::dark();
    CardInk::setDark(darkModeEnabled() || desktopLiquidGlass
                     || m_previewSurface == PreviewSurface::GalleryGlass);
    if (darkModeEnabled())
        painter.setOpacity(painter.opacity() * ShellAppearance::number(desktopLiquidGlass ? "widget.darkGlassInkOpacity" : "widget.darkSolidInkOpacity"));
    painter.scale(scale, scale);
    painter.setRenderHint(QPainter::Antialiasing, GraphicsQuality::enabled());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, GraphicsQuality::enabled());
    painter.setRenderHint(QPainter::TextAntialiasing, globalFontSmoothing() > 0);

    // 内容按 100% 参考坐标绘制，只缩放一次；玻璃覆盖完整窗口，避免额外内缩产生外圈。
    const QSizeF logicalSize(width() / scale, height() / scale);
    const QRectF card(QPointF(0.0, 0.0), logicalSize);
    const qreal radius = LiquidGlassStyle::cardCornerRadius();

    // 内容与着色器共享圆角裁剪，轮廓之外保持透明。
    QPainterPath cardClip;
    cardClip.addRoundedRect(card, radius, radius);
    painter.setClipPath(cardClip, Qt::IntersectClip);

    switch (m_cardKind) {
    case CardKind::Battery: paintBatteryCard(painter, card); break;
    case CardKind::Weather: paintWeatherCard(painter, card); break;
    case CardKind::Clock: paintClockCard(painter, card); break;
    case CardKind::Dictionary: paintDictionaryCard(painter, card); break;
    case CardKind::Music:
        MusicCard::paint(painter, card, m_previewOnly ? MusicCard::previewSnapshot()
                                                    : SystemMediaSession::instance()->snapshot());
        break;
    case CardKind::Countdown: CountdownCard::paint(painter, card, m_countdown); break;
    case CardKind::SystemResources:
        SystemResourceCard::paint(painter, card, m_cardVariant, m_previewOnly, m_resourceStyleWeights);
        break;
    case CardKind::CpuMonitor:
    case CardKind::GpuMonitor:
    case CardKind::TemperatureMonitor:
    case CardKind::NetworkMonitor:
    case CardKind::DiskMonitor:
        SystemResourceCard::paintMetric(painter, card, m_cardVariant, m_previewOnly, resourceMetric(m_cardKind));
        break;
    case CardKind::Custom: {
        QFont font(pingFangFontFamily());
        font.setPixelSize(qRound(ShellAppearance::number("widget.custom.titleFont")));
        applyFontSmoothing(font); painter.setFont(font);
        painter.setPen(CardInk::chrome("widget.custom.titleInk"));
        const QString name = m_custom.name.isEmpty() ? QStringLiteral("自定义组件") : m_custom.name;
        const auto physical = WidgetGeometry::customLayout(size(), scale).header;
        const QRectF title(physical.topLeft() / scale, physical.size() / scale);
        ResponsiveLayout::drawSingleLine(painter, title, Qt::AlignVCenter | Qt::AlignLeft,
            painter.fontMetrics().elidedText(name + QStringLiteral("  ···"), Qt::ElideRight, qRound(title.width())));
        break;
    }
    }
    CardInk::setDark(previousInk);
    if (m_shellDimmed) {
        // Lowering native opacity exposes bright wallpaper and washes out the
        // card. Darken the completed RGB while preserving its existing alpha.
        painter.setOpacity(1);
        painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        painter.fillPath(cardClip, QColor(0, 0, 0, 82));
    }
    painter.restore();
}
