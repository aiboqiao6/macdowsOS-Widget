#include "widgets/desktop/desktopwidget.h"
#include "cardink.h"
#include "cardmetrics.h"
#include "widgets/desktop/widgetgeometry.h"
#include "app/fontsettings.h"
#include "rendering/responsivelayout.h"
#include <QPainter>
#include <QFontMetricsF>
#include <QTextLayout>
#include <QElapsedTimer>
#include <QDebug>

namespace {
void drawDefinition(QPainter& painter, const QRectF& area, const QString& text, int minimum, int step)
{
    if (area.isEmpty() || text.isEmpty())
        return;
    QFont fittedFont = painter.font();
    QTextLayout layout(text, fittedFont, painter.device());
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    QVector<QTextLine> lines;
    while (true) {
        lines.clear();
        layout.setFont(fittedFont);
        layout.beginLayout();
        qreal y = area.top();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(area.width());
            if (y + line.height() > area.bottom())
                break;
            line.setPosition(QPointF(area.left(), y));
            lines.append(line);
            y += line.height();
        }
        layout.endLayout();
        const bool complete = !lines.isEmpty()
            && lines.last().textStart() + lines.last().textLength() >= text.size();
        if (complete || fittedFont.pixelSize() <= minimum)
            break;
        fittedFont.setPixelSize(qMax(minimum, fittedFont.pixelSize() - step));
    }
    painter.save();
    painter.setFont(fittedFont);
    painter.setClipRect(area, Qt::IntersectClip);
    for (int i = 0; i < lines.size(); ++i) {
        const QTextLine& line = lines.at(i);
        QString value = text.mid(line.textStart(), line.textLength()).trimmed();
        if (i == lines.size() - 1 && line.textStart() + line.textLength() < text.size())
            value = QFontMetricsF(painter.font()).elidedText(
                text.mid(line.textStart()), Qt::ElideRight, area.width());
        ResponsiveLayout::drawHighQualityText(painter,
            line.position() + QPointF(0, line.ascent()), value);
    }
    painter.restore();
}
}

void DesktopWidget::paintDictionaryCard(QPainter& painter, const QRectF& card) const
{
    QElapsedTimer timing;
    if (qEnvironmentVariableIsSet("WIDGET_PROFILE_GALLERY")) timing.start();
    const auto stage = [&](const char* name) {
        if (timing.isValid()) qInfo() << "gallery_dictionary" << name << "elapsed_ms" << timing.nsecsElapsed()/1e6;
    };
    painter.save();
    const ResponsiveLayout::Metrics metrics(card);
    const auto regions = WidgetGeometry::dictionaryLayout(card, m_cardVariant);
    const auto metric = [](const char* name) {
        return ShellAppearance::number((QByteArray("widget.dictionary.") + name).constData());
    };
    const auto font = [&](const char* size, const char* weight) {
        QFont result(pingFangFontFamily());
        result.setPixelSize(qMax(1, qRound(metrics.size(metric(size)))));
        result.setWeight(QFont::Weight(qRound(metric(weight))));
        applyFontSmoothing(result);
        return result;
    };
    painter.setFont(font(m_cardVariant == 1 ? "wideTitleFont" : m_cardVariant == 2
        ? "alternateTitleFont" : "compactTitleFont", "titleWeight"));
    painter.setPen(CardInk::chrome("widget.dictionary.titleInk"));
    ResponsiveLayout::drawSingleLine(painter, regions.title, Qt::AlignLeft | Qt::AlignVCenter,
        m_dictionaryWord.isEmpty() ? QStringLiteral("加载中…") : m_dictionaryWord);
    stage("word");
    painter.setFont(font("phoneticFont", "bodyWeight"));
    painter.setPen(CardInk::chrome("widget.dictionary.phoneticInk"));
    ResponsiveLayout::drawSingleLine(painter, regions.phonetic, Qt::AlignLeft | Qt::AlignVCenter,
        m_dictionaryPhonetic.isEmpty() ? QStringLiteral("每日单词") : m_dictionaryPhonetic, true);
    stage("phonetic");
    if (!regions.partOfSpeech.isEmpty()) {
        painter.setFont(font("partFont", "bodyWeight"));
        ResponsiveLayout::drawSingleLine(painter, regions.partOfSpeech, Qt::AlignLeft | Qt::AlignVCenter,
            m_dictionaryPartOfSpeech.isEmpty() ? QStringLiteral("在线词典") : m_dictionaryPartOfSpeech);
    }
    painter.setFont(font("definitionFont", "bodyWeight"));
    painter.setPen(CardInk::chrome("widget.dictionary.definitionInk"));
    drawDefinition(painter, regions.definition, m_dictionaryDefinition,
        qMax(1, qRound(metrics.size(metric("definitionMinimumFont")))),
        qMax(1, qRound(metric("fitStep"))));
    stage("definition");
    painter.setFont(font("footerFont", "footerWeight"));
    painter.setPen(CardInk::chrome("widget.dictionary.footerInk"));
    if (m_cardVariant == 1) {
        painter.setPen(QPen(CardInk::chrome("widget.dictionary.buttonInk"),
            metrics.stroke(painter, metric("buttonStroke"))));
        painter.setBrush(Qt::NoBrush);
        const qreal radius = metrics.size(metric("buttonRadius"));
        painter.drawRoundedRect(regions.refresh, radius, radius);
    }
    ResponsiveLayout::drawSingleLine(painter, regions.refresh,
        m_cardVariant == 1 ? Qt::AlignCenter : Qt::AlignLeft | Qt::AlignVCenter,
        m_cardVariant == 1 ? QStringLiteral("随机单词")
            : m_cardVariant == 0 ? QStringLiteral("点击刷新") : QStringLiteral("在线词典"));
    stage("footer");
    painter.restore();
}
