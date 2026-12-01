#include "controlgallery.h"
#include "shellpreferences.h"
#include "shellmotion.h"
#include <QApplication>
#include <QDrag>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLineF>
#include <QFontMetricsF>
#include <QHash>
#include <QMimeData>
#include <QMovie>
#include <QTimer>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QHideEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <array>
#include <utility>
#include <limits>
namespace { constexpr auto controlMime = "application/x-macdows-control"; }
ControlGallery::ControlGallery(QWidget *owner, std::function<void(const QString &)> add,
                               std::function<void()> done,
                               std::function<void(QPainter &, const QRectF &, const QString &)> preview)
    : ShellSurface("desktopControlGallery", true), m_search(new QLineEdit(this)),
      m_intro(new QMovie(QStringLiteral(":/desktop/control-gallery-intro.gif"), QByteArray(), this)),
      m_add(std::move(add)), m_done(std::move(done)), m_preview(std::move(preview)) {
    setParent(owner, windowFlags());
    setControlCenterCompositionEnabled(true);
    setGlassObjectContinuousCorners(0, true);
    m_visibility.setEasingCurve(ShellMotion::curve("out"));
    connect(&m_visibility, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &opacity) { setWindowOpacity(opacity.toReal()); });
    connect(&m_visibility, &QVariantAnimation::finished, this, [this] {
        if (m_closing) hide();
    });
    m_intro->setCacheMode(QMovie::CacheAll);
    connect(VisualAccessibility::instance(), &VisualAccessibility::changed, this, &ControlGallery::synchronizeMotion);
    connect(m_intro, &QMovie::frameChanged, this, [this] { if (isVisible() && m_category.isEmpty() && m_search->text().isEmpty()) update(); });
    setProperty("windowTransitionsExcluded", true);
    setAccessibleName(QStringLiteral("控制图库"));
    setDismissOnOutside(false);
    m_search->setObjectName(QStringLiteral("controlGallerySearch"));
    m_search->setPlaceholderText(QStringLiteral("搜索控制"));
    m_search->setAccessibleName(QStringLiteral("搜索控制"));
    m_search->setClearButtonEnabled(true);
    QFont face = font();
    face.setPixelSize(qRound(ShellAppearance::number("control.galleryTextSize")));
    m_search->setFont(face);
    const QFontMetricsF metrics(face);
    m_search->setTextMargins(qRound(metrics.height() + metrics.averageCharWidth()),
                             0, qRound(metrics.averageCharWidth()), 0);
    connect(m_search, &QLineEdit::textChanged, this, [this] { m_scroll = 0; update(); });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [this](const QString &key) {
        if (key == "shell/motion") synchronizeMotion();
        if (key == "shell/theme") { layoutSearch(); update(); }
        if (key == "shell/controls/suggestions") { m_scroll = 0; update(); }
    });
}
void ControlGallery::setCatalog(QVector<ControlGalleryItem> items) {
    m_catalog = std::move(items);
    if (!m_catalog.isEmpty() && std::none_of(m_catalog.cbegin(), m_catalog.cend(), [this](const auto &item) { return item.category == m_category; }))
        m_category.clear();
    update();
}
void ControlGallery::open(const QRect &area, const QRect &controls) {
    const int margin = qRound(ShellAppearance::number("control.galleryMargin"));
    const int gap = qRound(ShellAppearance::number("control.galleryGap"));
    const int width = qMax(1, qMin(qRound(ShellAppearance::number("control.galleryWidth")), area.width() - 2 * margin));
    const int desiredTop = qMax(area.top() + margin, controls.top() + gap);
    const int minimumHeight = qRound(ShellAppearance::number("control.galleryMinimumHeight"));
    const int top = qMin(desiredTop, qMax(area.top(), area.bottom() + 1 - margin - minimumHeight));
    const int height = qMax(1, qMin(qRound(ShellAppearance::number("control.galleryHeight")),
                                   area.bottom() + 1 - top - margin));
    const int left = area.left() + margin;
    const int roomOnLeft = controls.left() - gap - width;
    const int centered = area.center().x() - width / 2;
    const int x = qBound(left, roomOnLeft >= left ? qMin(centered, roomOnLeft) : centered,
                         qMax(left, area.right() + 1 - width - margin));
    m_search->clear(); m_scroll = m_categoryScroll = 0;
    if (!isVisible()) setWindowOpacity(ShellMotion::enabled() ? 0 : 1);
    m_closing = false;
    present(QRect(x, top, width, height));
    animateVisibility(true);
    m_search->setFocus(Qt::OtherFocusReason);
}
void ControlGallery::closeEditor() {
    if (isVisible() && !m_closing) animateVisibility(false);
}

void ControlGallery::animateVisibility(bool opening) {
    const qreal start = windowOpacity();
    const qreal end = opening ? 1. : 0.;
    const int duration = ShellMotion::duration(
        opening ? "motion.controlEditEnterMs" : "motion.controlEditExitMs", qAbs(end - start));
    m_visibility.stop();
    m_closing = !opening;
    setAttribute(Qt::WA_TransparentForMouseEvents, m_closing);
    if (!duration) {
        if (opening) setWindowOpacity(end);
        else hide();
        return;
    }
    {
        const QSignalBlocker blocker(&m_visibility);
        m_visibility.setDuration(duration);
        m_visibility.setStartValue(start);
        m_visibility.setEndValue(end);
        m_visibility.setCurrentTime(0);
    }
    m_visibility.start();
}

void ControlGallery::layoutSearch() {
    const qreal pad = ShellAppearance::number("control.galleryMargin");
    const qreal sidebar = qMin(205., qMax(120., width() * .29));
    m_sidebar = QRectF(pad, 58, sidebar, qMax(0, height() - 82));
    m_content = QRectF(m_sidebar.right() + 37, pad, qMax(0., width() - m_sidebar.right() - 61), qMax(0, height() - 78));
    m_search->setGeometry(qRound(pad), qRound(pad), qRound(sidebar), 28);
    const bool dark = darkModeEnabled();
    m_search->setStyleSheet(QStringLiteral("QLineEdit{border:1px solid rgba(160,185,196,55);border-radius:14px;background:rgba(220,238,248,24);color:%1;}QLineEdit:focus{border:2px solid %2;}")
        .arg(ink().name(), ShellPreferences::instance()->accent().name()));
    Q_UNUSED(dark);
}
void ControlGallery::resizeEvent(QResizeEvent *event) {
    ShellSurface::resizeEvent(event);
    setSurfaceRect(rect(), ShellAppearance::number("control.galleryRadius"));
    layoutSearch();
}
void ControlGallery::paintOverlay(QPainter &p) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    m_hits.clear();
    glyph(p, QRectF(m_search->x() + 9, m_search->y() + 7, 14, 14), "search", mutedInk());
    const qreal divider = m_sidebar.right() + 17;
    p.setPen(QPen(QColor(190, 212, 225, 28), .5));
    p.drawLine(QPointF(divider, 16), QPointF(divider, height() - 16));
    QStringList categories{QStringLiteral("所有控制")};
    const QStringList preferred{QStringLiteral("播放中"),QStringLiteral("电池"),QStringLiteral("截屏"),QStringLiteral("连接状态"),
        QStringLiteral("声音"),QStringLiteral("实用工具"),QStringLiteral("锁定屏幕"),QStringLiteral("显示与亮度"),QStringLiteral("专注模式"),QStringLiteral("桌面与访达")};
    for (const auto &name : preferred)
        if (std::any_of(m_catalog.cbegin(), m_catalog.cend(), [&name](const auto &item) {return item.category == name;})) categories.append(name);
    for (const auto &item : m_catalog) if (!categories.contains(item.category)) categories.append(item.category);
    m_categoryScrollMax = qMax(0, int(categories.size()) * 46 - qFloor(m_sidebar.height()));
    m_categoryScroll = qBound(0, m_categoryScroll, m_categoryScrollMax);
    p.save(); p.setClipRect(m_sidebar);
    for (int i = 0; i < categories.size(); ++i) {
        const QString category = categories[i];
        const bool selected = i == 0 ? m_category.isEmpty() : category == m_category;
        const QRectF row(m_sidebar.left(), m_sidebar.top() + i * 46 - m_categoryScroll, m_sidebar.width(), 46);
        if (!row.intersects(m_sidebar)) continue;
        if (selected) {p.setPen(Qt::NoPen);p.setBrush(QColor(225,244,255,25));p.drawRoundedRect(row,10,10);}
        QString icon = QStringLiteral("all-controls");
        if (i > 0) {
            auto it = std::find_if(m_catalog.cbegin(), m_catalog.cend(), [&category](const auto &item) {return item.category == category;});
            if (it != m_catalog.cend()) icon = it->icon;
        }
        static const QHash<QString,QColor> colors{{QStringLiteral("播放中"),QColor("#fa4964")},
            {QStringLiteral("电池"),QColor("#3cce61")},{QStringLiteral("声音"),QColor("#fa4964")},
            {QStringLiteral("专注模式"),QColor("#9257ec")},{QStringLiteral("锁定屏幕"),QColor("#0b0e12")},
            {QStringLiteral("实用工具"),QColor("#8d949c")},{QStringLiteral("截屏"),QColor("#a3a8af")},
            {QStringLiteral("桌面与访达"),QColor("#5a636d")}};
        if(category == QStringLiteral("实用工具"))icon = QStringLiteral("utilities");
        if(category == QStringLiteral("电池"))icon = QStringLiteral("battery-full");
        if(category == QStringLiteral("显示与亮度"))icon = QStringLiteral("sun-max");
        if(category == QStringLiteral("声音"))icon = QStringLiteral("sound-max");
        const QRectF badge(row.left() + 8, row.center().y() - 12, 24, 24);
        p.setPen(Qt::NoPen);p.setBrush(i == 0 ? QColor(200,225,240,20) : colors.value(category,ShellPreferences::instance()->accent()));p.drawRoundedRect(badge,5,5);
        glyph(p,badge.adjusted(4,4,-4,-4),icon,Qt::white);
        label(p,row.adjusted(42,0,-8,0),category,13);
        addHit(row.intersected(m_sidebar), "category:" + category, category, [this, category, i] {m_category = i == 0 ? QString() : category;m_scroll=0;update();});
    }
    p.restore();
    const QString search = m_search->text().trimmed();
    const bool searching = !search.isEmpty();
    qreal y = m_content.top() - m_scroll;
    p.save();p.setClipRect(m_content);
    if (!searching && m_category.isEmpty()) {
        const qreal bannerHeight = qMax(176., QFontMetricsF(font()).height() * 9);
        const QRectF banner(m_content.left(), y, m_content.width(), bannerHeight);
        p.setPen(Qt::NoPen);p.setBrush(QColor(225,244,255,15));p.drawRoundedRect(banner,12,12);
        const bool illustration = banner.width() >= 350 && !m_intro->currentImage().isNull();
        const qreal textWidth = qMax(1., illustration ? banner.width() * .46 : banner.width() - 48);
        QFont face=font();face.setPixelSize(13);const QFontMetricsF fm(face);
        const QString text=QStringLiteral("控制中心比以往更灵活，你可以调整项目大小并重新排列，以自定义和访问关心的内容。你还可以将喜爱的控制添加到菜单栏。");
        const qreal textHeight=fm.boundingRect(QRectF(0,0,textWidth,0),Qt::TextWordWrap,text).height();
        const qreal textTop = banner.top() + qMax(20., (bannerHeight - textHeight - 23) / 2);
        label(p,QRectF(banner.left()+24,textTop,textWidth,21),QStringLiteral("新功能"),15,true);
        label(p,QRectF(banner.left()+24,textTop+23,textWidth,textHeight),text,13,false,mutedInk(),Qt::TextWordWrap|Qt::AlignTop);
        if (illustration) {
            const QRectF box(banner.left()+textWidth+32,banner.top()+16,qMax(0.,banner.width()-textWidth-40),banner.height()-32);
            const QSizeF size=QSizeF(m_intro->currentImage().size()).scaled(box.size(),Qt::KeepAspectRatio);
            p.drawImage(QRectF(box.center()-QPointF(size.width(),size.height())/2,size),m_intro->currentImage());
        }
        y= qMax(banner.bottom(),textTop+23+textHeight+20) + 24;
    }
    QStringList sections;
    if (searching) sections.append(QStringLiteral("搜索结果"));
    else if (!m_category.isEmpty()) sections.append(m_category);
    else {
        if (ShellPreferences::instance()->value("shell/controls/suggestions", true).toBool())
            sections.append(QStringLiteral("建议"));
        for (int i = 1; i < categories.size(); ++i) sections.append(categories[i]);
    }
    int displayed=0;
    for (const auto &section : sections) {
        QVector<ControlGalleryItem> items;
        for (const auto &item:m_catalog) {
            if (searching && !item.title.contains(search,Qt::CaseInsensitive) && !item.category.contains(search,Qt::CaseInsensitive)) continue;
            if (!searching && section != QStringLiteral("建议") && section != item.category) continue;
            if (section == QStringLiteral("建议") && !QStringList{"lock","mute","desktop","settings"}.contains(item.id)) continue;
            items.append(item);
        }
        if (items.isEmpty()) continue;
        label(p,QRectF(m_content.left(),y,m_content.width(),20),section,12,false,mutedInk());y+=36;
        const qreal gap=12;
        const qreal available=m_content.width()-6;
        const int columns=qMax(1,qFloor((available+gap)/76));
        const qreal cell=(available-(columns-1)*gap)/columns;
        const int maxColumns=qMin(columns,6);
        QVector<qreal> ends(maxColumns,y);
        qreal bottom=y;
        for (const auto &item:items) {
            const int span=qMin(maxColumns,qMax(1,item.span.width()));
            const int rows=qMax(1,item.span.height());
            int column=0; qreal best=std::numeric_limits<qreal>::max();
            for(int x=0;x+span<=maxColumns;++x) {
                qreal top=y;
                for(int xx=0;xx<span;++xx) top=qMax(top,ends[x+xx]);
                if(top<best){best=top;column=x;}
            }
            const qreal itemHeight=rows*cell+(rows-1)*gap;
            const QRectF preview(m_content.left()+6+column*(cell+gap),best,span*cell+(span-1)*gap,itemHeight);
            QFont captionFont=font();captionFont.setPixelSize(11);
            const qreal captionHeight=qMax(14.,QFontMetricsF(captionFont).boundingRect(
                QRectF(0,0,preview.width(),0),Qt::TextWordWrap,item.title).height());
            const QRectF caption(preview.left(),preview.bottom()+5,preview.width(),captionHeight);
            for(int xx=0;xx<span;++xx) ends[column+xx]=caption.bottom()+12;
            const QRectF hit=preview.united(caption);
            bottom=qMax(bottom,caption.bottom());
            if(!hit.intersects(m_content)) continue;
            p.setPen(QPen(QColor(225,240,250,25),.5));p.setBrush(QColor(220,242,255,20));
            const qreal radius=qMin(preview.width(),cell)/2;
            p.drawRoundedRect(preview,radius,radius);
            if (m_preview) m_preview(p,preview,item.id);
            label(p,caption,item.title,11,false,ink(),Qt::AlignHCenter|Qt::AlignTop|Qt::TextWordWrap);
            addHit(hit.intersected(m_content),"add:"+item.id,item.title,[this,id=item.id]{m_add(id);});
            ++displayed;
        }
        y=bottom+32;
    }
    if (!displayed && searching) label(p,QRectF(m_content.left(),y,m_content.width(),40),QStringLiteral("未找到控制"),14,false,mutedInk(),Qt::AlignCenter);
    m_scrollMax=qMax(0,qCeil(y+m_scroll-m_content.bottom()));m_scroll=qBound(0,m_scroll,m_scrollMax);
    p.restore();
    const QRectF done(width()-74,height()-48,54,28);
    p.setPen(Qt::NoPen);p.setBrush(ShellPreferences::instance()->accent());p.drawRoundedRect(done,14,14);
    label(p,done,QStringLiteral("完成"),13,true,Qt::white,Qt::AlignCenter);
    addHit(done,"done",QStringLiteral("完成"),m_done);
    label(p,QRectF(m_content.left()+2,height()-48,qMax(0.,done.left()-m_content.left()-14),28),QStringLiteral("将控制拖放到控制中心或菜单栏…"),12,false,mutedInk());
    if(m_scrollMax>0){const qreal track=m_content.height();const qreal thumb=qMax(36.,track*track/(track+m_scrollMax));p.setPen(Qt::NoPen);p.setBrush(QColor(210,225,235,80));p.drawRoundedRect(QRectF(width()-7,m_content.top()+(track-thumb)*m_scroll/m_scrollMax,4,thumb),2,2);}
}
bool ControlGallery::event(QEvent *event) {
    if (event->type() == QEvent::WindowDeactivate && isVisible()) {
        QTimer::singleShot(0, this, [this] {
            if (isVisible() && !m_closing && !m_dragActive && !isActiveWindow() && (!parentWidget() || !parentWidget()->isActiveWindow())
                && !QApplication::activePopupWidget()) m_done();
        });
    }
    return ShellSurface::event(event);
}
void ControlGallery::synchronizeMotion() {
    if (!ShellMotion::enabled() && m_visibility.state() == QAbstractAnimation::Running)
        animateVisibility(!m_closing);
    if (isVisible() && ShellMotion::enabled()) m_intro->start();
    else {m_intro->stop();m_intro->jumpToFrame(0);}
    update();
}
void ControlGallery::showEvent(QShowEvent *event) { ShellSurface::showEvent(event); synchronizeMotion(); }
void ControlGallery::hideEvent(QHideEvent *event) {
    m_visibility.stop();
    m_closing = false;
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setWindowOpacity(1);
    m_intro->stop();
    ShellSurface::hideEvent(event);
}
void ControlGallery::mousePressEvent(QMouseEvent *event) {
    m_press=event->position();m_pressedItem.clear();
    const int index=hitAt(event->position());
    if(index>=0&&m_hits[index].id.startsWith("add:"))m_pressedItem=m_hits[index].id.mid(4);
    ShellSurface::mousePressEvent(event);
}
void ControlGallery::mouseMoveEvent(QMouseEvent *event) {
    if(!m_pressedItem.isEmpty()&&(event->buttons()&Qt::LeftButton)&&QLineF(m_press,event->position()).length()>=QApplication::startDragDistance()) {
        const QString id=std::exchange(m_pressedItem,{});
        auto *drag=new QDrag(this);auto *mime=new QMimeData;mime->setData(controlMime,id.toUtf8());drag->setMimeData(mime);
        QPixmap image(72,72);image.fill(Qt::transparent);QPainter painter(&image);
        auto found=std::find_if(m_catalog.cbegin(),m_catalog.cend(),[&id](const auto &item){return item.id==id;});
        if(found!=m_catalog.cend())glyph(painter,QRectF(8,8,56,56),found->icon);painter.end();
        drag->setPixmap(image);drag->setHotSpot(QPoint(36,36));m_dragActive=true;
        drag->exec(Qt::CopyAction);m_dragActive=false;
        if(isVisible() && parentWidget() && !parentWidget()->isActiveWindow()){raise();activateWindow();}
        return;
    }
    ShellSurface::mouseMoveEvent(event);
}
void ControlGallery::mouseReleaseEvent(QMouseEvent *event){m_pressedItem.clear();ShellSurface::mouseReleaseEvent(event);}
void ControlGallery::keyPressEvent(QKeyEvent *event){if(event->key()==Qt::Key_Escape){m_done();return;}ShellSurface::keyPressEvent(event);}
void ControlGallery::wheelEvent(QWheelEvent *event){const int delta=event->pixelDelta().isNull()?event->angleDelta().y()/2:event->pixelDelta().y();if(m_sidebar.contains(event->position()))m_categoryScroll=qBound(0,m_categoryScroll-delta,m_categoryScrollMax);else m_scroll=qBound(0,m_scroll-delta,m_scrollMax);update();event->accept();}
