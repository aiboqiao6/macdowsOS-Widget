#pragma once
#include "widgets/desktopwidget.h"

// 卡片类型、变体与桌面网格之间的统一换算，宿主、预览和恢复逻辑共用。
namespace WidgetGeometry {
int defaultVariant(DesktopWidget::CardKind kind);
int variantCount(DesktopWidget::CardKind kind);
int normalizedVariant(DesktopWidget::CardKind kind, int variant);
QVector<int> sizeVariants(DesktopWidget::CardKind kind, int current, int compactDictionary = 0);
QString sizeLabel(DesktopWidget::CardKind kind, int variant);
int gridColumnSpan(DesktopWidget::CardKind kind, int variant);
int gridRowSpan(DesktopWidget::CardKind kind, int variant);
qreal displayFactor(const QRect& area);
int gridGapForArea(const QRect& area, qreal scale);
QSize gridWidgetSize(DesktopWidget::CardKind kind, int variant, int cell, int gap);
QPoint gridOrigin(const QRect& area, int gap);
struct DictionaryLayout {
    QRectF title, phonetic, partOfSpeech, definition, footer, refresh;
};
DictionaryLayout dictionaryLayout(const QRectF& bounds, int variant);
struct CustomLayout { QRectF header, content; };
CustomLayout customLayout(const QSize& windowSize, qreal scale);
}
