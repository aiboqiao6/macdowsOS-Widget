#include "windowoverview.h"
#include "shellpreferences.h"
#include "ui/liquidglassmenu.h"
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHideEvent>
#include <QPainter>
#include <QScreen>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif
WindowOverview::WindowOverview(WindowModel *model, bool stage,
                               std::function<void(const QString &)> action)
    : ShellSurface(stage ? "desktopStageStrip" : "desktopWindowOverview", !stage), m_model(model),
      m_action(std::move(action)), m_stage(stage) {
    setAccessibleName(stage ? QStringLiteral("台前调度") : QStringLiteral("调度中心"));
    setDismissOnOutside(!stage);
    connect(model, &WindowModel::changed, this, [this] {
        if (isVisible())
            synchronize();
    });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            [this](const QString &key) {
                if (key.startsWith("shell/overview/") || key.startsWith("shell/stage/")) {
                    if (isVisible())
                        synchronize();
                }
            });
}
WindowOverview::~WindowOverview() { releaseThumbnails(); }
void WindowOverview::releaseThumbnails() {
#ifdef Q_OS_WIN
    for (auto &e : m_entries)
        if (e.thumbnail) {
            DwmUnregisterThumbnail(reinterpret_cast<HTHUMBNAIL>(e.thumbnail));
            e.thumbnail = 0;
        }
#endif
}
void WindowOverview::open(QScreen *target, const QString &app) {
    if (!target)
        target = QGuiApplication::primaryScreen();
    const QRect area = target->availableGeometry();
    m_filter = QDir::fromNativeSeparators(
        app == "builtin:settings" ? QCoreApplication::applicationFilePath() : app);
    if (m_stage) {
        const int width = 126, height = qMin(700, area.height() - 96);
        present(QRect(area.left() + 8, area.center().y() - height / 2, width, height));
        setGlassObjectVisible(0, false);
    } else {
        const int w = qMin(1120, area.width() - 64), h = qMin(750, area.height() - 84);
        present(QRect(area.center() - QPoint(w / 2, h / 2), QSize(w, h)));
    }
    synchronize();
}
void WindowOverview::synchronize() {
    auto previous = std::exchange(m_entries, {});
    auto list = m_model->windows();
    auto *p = ShellPreferences::instance();
    if (p->value("shell/overview/recent", true).toBool())
        std::stable_sort(list.begin(), list.end(),
                         [](const auto &a, const auto &b) { return a.activated > b.activated; });
    if (p->value("shell/overview/group").toBool())
        std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
            return a.executable.compare(b.executable, Qt::CaseInsensitive) < 0;
        });
    QSet<QString> groups;
    const QRect screenBounds = screen()->geometry();
    for (const auto &w : list) {
        if (!m_filter.isEmpty() && QDir::fromNativeSeparators(w.executable).compare(m_filter, Qt::CaseInsensitive) != 0)
            continue;
        if (m_stage && (w.active || groups.contains(w.executable)))
            continue;
        if (m_stage)
            groups.insert(w.executable);
        if (!m_stage && !p->value("shell/overview/allDisplays", true).toBool()) {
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
        if (m_entries.size() >= (m_stage ? 6 : 30))
            break;
    }
#ifdef Q_OS_WIN
    for (const auto &entry : previous)
        if (entry.thumbnail)
            DwmUnregisterThumbnail(reinterpret_cast<HTHUMBNAIL>(entry.thumbnail));
#endif
    const int count = m_entries.size();
    const int columns =
        m_stage ? 1 : qMax(1, qMin(5, qCeil(qSqrt(count * width() / qreal(qMax(1, height()))))));
    const int rows = qMax(1, (count + columns - 1) / columns);
    const int top = m_stage ? 10 : 65;
    const qreal cellW = (width() - 32.) / columns,
                cellH = m_stage ? 108 : qMin((height() - top - 24.) / rows, 240.);
    m_hits.clear();
    for (int i = 0; i < count; ++i) {
        auto &e = m_entries[i];
        e.tile =
            QRectF(16 + (i % columns) * cellW, top + (i / columns) * cellH, cellW - 10, cellH - 10);
        e.preview = e.tile.adjusted(8, 8, -8, -33);
        addHit(e.tile, "window:" + QString::number(e.window.id), e.window.title,
               [this, id = e.window.id] {
                   if (!m_stage)
                       hide();
                   m_model->activate(id);
               });
    }
    if (!m_stage)
        addHit(QRectF(width() - 48, 18, 30, 30), "closeOverview", QStringLiteral("关闭调度中心"),
               [this] { hide(); });
    setProperty("overviewWindowCount", m_entries.size());
    updateThumbnails();
    update();
}
void WindowOverview::updateThumbnails() {
#ifdef Q_OS_WIN
    for (auto &e : m_entries) {
        if (!e.thumbnail) {
            HTHUMBNAIL thumbnail = nullptr;
            if (SUCCEEDED(DwmRegisterThumbnail(reinterpret_cast<HWND>(winId()),
                                               reinterpret_cast<HWND>(e.window.id), &thumbnail)))
                e.thumbnail = reinterpret_cast<quintptr>(thumbnail);
        }
        if (!e.thumbnail)
            continue;
        SIZE native{};
        DwmQueryThumbnailSourceSize(reinterpret_cast<HTHUMBNAIL>(e.thumbnail), &native);
        QRectF rect = e.preview;
        if (native.cx > 0 && native.cy > 0) {
            const qreal ratio = qMin(rect.width() / native.cx, rect.height() / native.cy);
            QSizeF fit(native.cx * ratio, native.cy * ratio);
            rect = QRectF(rect.center() - QPointF(fit.width() / 2, fit.height() / 2), fit);
        }
        const qreal dpr = devicePixelRatioF();
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY |
                             DWM_TNP_SOURCECLIENTAREAONLY;
        properties.rcDestination = {qRound(rect.left() * dpr), qRound(rect.top() * dpr),
                                    qRound(rect.right() * dpr), qRound(rect.bottom() * dpr)};
        properties.fVisible = isVisible();
        properties.opacity = 255;
        properties.fSourceClientAreaOnly = TRUE;
        DwmUpdateThumbnailProperties(reinterpret_cast<HTHUMBNAIL>(e.thumbnail), &properties);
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
    const bool handled = ShellSurface::event(event);
    if (event->type() == QEvent::WinIdChange && isVisible()) {
        releaseThumbnails();
        updateThumbnails();
    }
    return handled;
}
void WindowOverview::contextMenuEvent(QContextMenuEvent *e) {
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
    add(QStringLiteral("显示窗口"), [this, id = window.id] {
        if (!m_stage)
            hide();
        m_model->activate(id);
    });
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
    menu->addSeparator();
    add(QStringLiteral("关闭窗口"), [this, id = window.id] { m_model->closeWindow(id); });
    menu->popup(e->globalPos());
}

bool WindowOverview::nativeEvent(const QByteArray &kind, void *message, qintptr *result) {
#ifdef Q_OS_WIN
    const auto *msg = static_cast<MSG *>(message);
    if (m_stage && msg->message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &point);
        const QPointF local(point.x / devicePixelRatioF(), point.y / devicePixelRatioF());
        *result = hitAt(local) >= 0 ? HTCLIENT : HTTRANSPARENT;
        return true;
    }
#endif
    return ShellSurface::nativeEvent(kind, message, result);
}
