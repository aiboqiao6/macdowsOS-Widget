#include "desktopwidget.h"
#include "ui/widgets/widgetlibrarydialog.h"
#include "ui/menus/liquidglassmenu.h"
#include "widgets/cards/musiccard.h"
#include "widgetgeometry.h"
#include "shell/shellappearance.h"
#include "shell/notifications/notificationpanel.h"
#include "app/appsettings.h"

WidgetLibraryDialog* DesktopWidget::m_library = nullptr;
#include <QMouseEvent>
#include <QMoveEvent>
#include <QContextMenuEvent>
#include <QAction>
#include <QToolTip>
#include <QGuiApplication>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QtMath>
#include <utility>
#include <functional>
#include <QApplication>

WidgetLibraryDialog* DesktopWidget::widgetLibrary()
{
    // Shared gallery belongs to the application, including an empty desktop.
    if (!m_library) {
        // 置顶工具窗口不能由桌面卡片原生拥有。
        m_library = new WidgetLibraryDialog;
        connect(m_library, &WidgetLibraryDialog::widgetDropped, m_library,
                [](int encoded, const QPoint& globalPos) {
                    const int kindIndex = encoded / 100;
                    if (encoded < 0 || kindIndex > int(CardKind::DiskMonitor)
                        || kindIndex == int(CardKind::Custom))
                        return;
                    const auto kind = static_cast<CardKind>(kindIndex);
                    const int variant = encoded % 100;
                    if (!addWidget(kind, globalPos, variant))
                        QToolTip::showText(globalPos, QStringLiteral("当前屏幕没有足够的空位，可缩小组件后重试"));
                });
        connect(m_library, &WidgetLibraryDialog::widgetDragPreview, m_library,
                [](int encoded, const QPoint& globalPos, bool visible) {
                    if (visible)
                        showGridPreview(static_cast<CardKind>(qBound(0, encoded / 100, int(CardKind::DiskMonitor))),
                                        encoded % 100, globalPos);
                    else
                        hideGridPreview();
                });
        connect(m_library, &WidgetLibraryDialog::customWidgetDropped, m_library,
                [](const QString& definitionId, const QPoint& globalPos) {
                    QString error;
                    const auto definitions = CustomWidgets::load(&error);
                    for (const auto& definition : definitions) {
                        if (definition.id != definitionId)
                            continue;
                        if (!addCustomWidget(definition, globalPos))
                            QToolTip::showText(globalPos, QStringLiteral("当前屏幕没有足够的空位，可缩小组件后重试"));
                        return;
                    }
                    QToolTip::showText(globalPos, error.isEmpty()
                        ? QStringLiteral("此自定义组件已从组件库移除，请重新选择") : error);
                    QTimer::singleShot(0, qApp, &WidgetLibraryDialog::refreshCustomWidgets);
                });
    }
    // 图库可能比设置窗口存活更久，每次打开时重新同步全局显示配置。
    m_library->setRenderScale(AppSettings().value("performance/renderScale", .60).toFloat());
    return m_library;
}

void DesktopWidget::showWidgetLibrary()
{
    auto* gallery = widgetLibrary();
    gallery->setSidebarTarget(nullptr);
    gallery->showGallery();
}

void DesktopWidget::openSidebarLibrary(NotificationPanel* panel)
{
    auto* gallery = widgetLibrary();
    gallery->setSidebarTarget(panel, [target = QPointer<NotificationPanel>(panel)]
        (int kind, const QString& definitionId, const QPoint& position) {
            if (target)
                target->addLibraryWidget(kind, definitionId, position);
        });
    gallery->showGallery();
}

bool DesktopWidget::sidebarLibraryIsOpen(const NotificationPanel* panel)
{
    return m_library && m_library->isVisible() && m_library->sidebarTarget() == panel;
}

bool DesktopWidget::sidebarLibraryContains(const NotificationPanel* panel, const QPoint& point)
{
    return sidebarLibraryIsOpen(panel) && m_library->geometry().contains(point);
}

void DesktopWidget::closeSidebarLibrary(const NotificationPanel* panel)
{
    if (m_library && m_library->sidebarTarget() == panel)
        m_library->hide();
}

void DesktopWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        if (m_cardKind == CardKind::Custom) {
            openCustomWidgetEditor(m_custom.id);
            event->accept();
            return;
        }
        if (m_cardKind == CardKind::Countdown) {
            editCountdown();
            event->accept();
            return;
        }
        if (m_cardKind == CardKind::Music) {
            event->accept();
            return;
        }
        if (m_cardKind == CardKind::Weather) {
            // 双击地点打开城市搜索，右键菜单提供同一入口。
            searchWeatherCity();
            event->accept();
            return;
        }
        // Rearrangement is explicitly available from the tray.
    }
    QOpenGLWidget::mouseDoubleClickEvent(event);
}

void DesktopWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragOrigin = pos();
        m_clickPending = true;
    }
    LiquidGlassWidget::mousePressEvent(event);
}

void DesktopWidget::windowDragStarted()
{
    m_dragWindowHiding = NativeWindows::hideExternalApplicationWindows();
}

void DesktopWidget::windowDragFinished()
{
    m_clickPending = false;
    hideGridPreview();
    bool shouldSave = false;
    if (!m_restoringPosition) {
        QRect target = nearbyWidgetRect(m_cardKind, m_cardVariant, pos(), m_widgetScale, this);
        if (!target.isValid()) {
            if (const auto *display = QGuiApplication::screenAt(geometry().center())) {
                const QRect area = display->availableGeometry();
                const QSize card = cardSize(m_cardKind, m_cardVariant, m_widgetScale, area, true);
                if (card.width() <= area.width() && card.height() <= area.height()) {
                    const QPoint topLeft(qBound(area.left(), x(), area.right() - card.width() + 1),
                                         qBound(area.top(), y(), area.bottom() - card.height() + 1));
                    const QRect freePosition(topLeft, card);
                    if (!overlapsVisibleWidget(freePosition, this))
                        target = freePosition;
                }
            }
        }
        m_restoringPosition = true;
        if (target.isValid()) {
            setFixedSize(target.size());
            move(target.topLeft());
        } else {
            move(m_dragOrigin);
        }
        m_restoringPosition = false;
        m_hasSavedPosition = true;
        shouldSave = true;
    }

    m_dragWindowHiding.reset();
    if (shouldSave)
        saveAllConfigurations();
}

void DesktopWidget::mouseReleaseEvent(QMouseEvent* event)
{
    const bool clickCandidate = event->button() == Qt::LeftButton && windowDragPending()
                             && !windowDragging() && !mouseThroughEnabled();
    LiquidGlassWidget::mouseReleaseEvent(event);
    if (!std::exchange(m_clickPending, false) || !clickCandidate)
        return;
    const qreal scale = cardPaintScale();
    const QPointF point = event->position() / scale;
    if (m_cardKind == CardKind::Music) {
        const auto regions = MusicCard::layout(QRectF(0, 0, width() / scale, height() / scale));
        auto* media = SystemMediaSession::instance();
        const auto& state = media->snapshot();
        if (state.canToggle && regions.toggle.contains(point))
            media->sendCommand(SystemMediaSession::Command::TogglePlayback);
        else if (state.canPrevious && regions.previous.contains(point))
            media->sendCommand(SystemMediaSession::Command::Previous);
        else if (state.canNext && regions.next.contains(point))
            media->sendCommand(SystemMediaSession::Command::Next);
        return;
    }
    if (m_cardKind == CardKind::Dictionary
        && WidgetGeometry::dictionaryLayout(
            QRectF(0, 0, width() / scale, height() / scale), m_cardVariant).refresh.contains(point))
        refreshDictionary();
    else if (m_cardKind == CardKind::Weather
             && QRectF(36, 27, width() / scale - 64, 32).contains(point))
        searchWeatherCity();
}

void DesktopWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if (!event) return;
    if (QApplication::activePopupWidget()) {
        event->accept();
        return;
    }
    QFont menuFont(pingFangFontFamily());
    menuFont.setPixelSize(qRound(ShellAppearance::number("widget.contextFont")));
    applyFontSmoothing(menuFont);
    if (!s_contextMenu)
        s_contextMenu = new LiquidGlassMenu(menuFont);
    LiquidGlassMenu& menu = *s_contextMenu;
    menu.setHostWidget(this);
    menu.setFont(menuFont);
    menu.clear();

    // Use the same live instance after the popup closes. Rebuilding a card here
    // would discard weather/media state, HTML content and its persistent identity.
    const QPointer<DesktopWidget> guard(this);
    const auto bind = [this, guard](QAction* action, std::function<void(DesktopWidget*)> command) {
        connect(action, &QAction::triggered, this, [guard, command] {
            if (!guard) return;
            QTimer::singleShot(0, guard, [guard, command] {
                if (guard) command(guard);
            });
        });
    };
    menu.addAction(QStringLiteral("尺寸"))->setEnabled(false);
    for (const int variant : cardSizeVariants()) {
        auto* action = menu.addAction(WidgetGeometry::sizeLabel(m_cardKind, variant));
        action->setCheckable(true);
        action->setChecked(variant == m_cardVariant);
        action->setProperty("widgetSizeVariant", variant);
        bind(action, [variant](DesktopWidget* widget) {
            if (!widget->setCardVariant(variant))
                QToolTip::showText(widget->mapToGlobal(widget->rect().center()),
                    QStringLiteral("桌面空位不足，已保留原尺寸"));
        });
    }
    menu.addSeparator();
    menu.addAction(QStringLiteral("缩放"))->setEnabled(false);
    for (const int percent : {0, 75, 100, 125, 150}) {
        auto* action = menu.addAction(percent ? QStringLiteral("%1%").arg(percent) : QStringLiteral("跟随默认大小"));
        action->setCheckable(true);
        action->setChecked(percent == m_instanceScalePercent);
        action->setProperty("widgetInstanceScale", percent);
        bind(action, [percent](DesktopWidget* widget) {
            if (!widget->setInstanceScale(percent))
                QToolTip::showText(widget->mapToGlobal(widget->rect().center()),
                    QStringLiteral("桌面空位不足，已保留原尺寸"));
        });
    }
    menu.addSeparator();
    if (m_cardKind == CardKind::SystemResources) {
        menu.addAction(QStringLiteral("显示样式"))->setEnabled(false);
        for (int style = 0; style < SystemResourceCard::styleCount; ++style) {
            auto* action = menu.addAction(SystemResourceCard::styleName(style));
            action->setCheckable(true);
            action->setChecked(style == resourceStyle());
            bind(action, [style](DesktopWidget* widget) {
                widget->setResourceStyle(style, true);
                widget->saveConfiguration();
            });
        }
        menu.addSeparator();
    }
    if (m_cardKind == CardKind::Custom) {
        bind(menu.addAction(QStringLiteral("编辑此组件…")), [](DesktopWidget* widget) {
            openCustomWidgetEditor(widget->m_custom.id);
        });
    } else if (m_cardKind == CardKind::Countdown) {
        bind(menu.addAction(QStringLiteral("编辑倒数日…")),
             [](DesktopWidget* widget) { widget->editCountdown(); });
    } else if (m_cardKind == CardKind::Weather) {
        bind(menu.addAction(m_cardVariant <= 3 ? QStringLiteral("编辑“天气预报”…") : QStringLiteral("编辑天气…")),
             [](DesktopWidget* widget) { widget->searchWeatherCity(); });
    }
    auto* remove = menu.addAction(QStringLiteral("移除此小组件"));
    bind(remove, [](DesktopWidget* widget) { widget->removeFromDesktop(); });
    menu.addSeparator();
    bind(menu.addAction(QStringLiteral("编辑小组件…")),
         [](DesktopWidget* widget) { widget->showWidgetLibrary(); });
    menu.popupContext(event, LiquidGlassMenu::ContextTarget::Desktop, QRect(mapToGlobal(QPoint()), size()));
    event->accept();
}

QVector<int> DesktopWidget::cardSizeVariants() const
{
    return WidgetGeometry::sizeVariants(m_cardKind, m_cardVariant, m_dictionaryCompactVariant);
}

void DesktopWidget::removeFromDesktop()
{
    if (m_previewOnly || !s_instances.removeOne(this))
        return;
    hide();
    hideGridPreview();
    updateTrayVisibilityLabel();
    updateRearrangeLabel();
    saveAllConfigurations();
    deleteLater();
}

void DesktopWidget::moveEvent(QMoveEvent* event)
{
    LiquidGlassWidget::moveEvent(event);
    if (m_restoringPosition || !windowDragging() || m_dragPreviewQueued)
        return;
    m_dragPreviewQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_dragPreviewQueued = false;
        if (windowDragging())
            showGridPreviewRect(nearbyWidgetRect(m_cardKind, m_cardVariant, pos(), m_widgetScale, this));
    });
}
