#include "desktopcontroller.h"
#include "shellfileoperations.h"
#include "app/appsettings.h"
#include "shell/search/applicationcatalog.h"
#include "shell/controls/controlcenter.h"
#include "desktopinput.h"
#include "desktopitems.h"
#include "shell/dock/dockwindow.h"
#include "shell/menubar/menubarwindow.h"
#include "shell/notifications/notificationpanel.h"
#include "shell/notifications/notificationstore.h"
#include "rendering/nativewindows.h"
#include "shell/scrollpolicy.h"
#include "shell/search/searchpanel.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellicons.h"
#include "shell/shellappearance.h"
#include "shell/controls/systemcontrols.h"
#include "ui/settings/settingsdialog.h"
#include "ui/dialogs/macdialog.h"
#include "widgets/desktop/desktopwidget.h"
#include "shell/windows/windowmodel.h"
#include "shell/windows/windowoverview.h"
#include <QApplication>
#include <QDesktopServices>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QPainter>
#include <QPainterPath>
#include "rendering/text/textpaintdevice.h"
#include <QTextLayout>
#include <QVariantAnimation>
#include <QPalette>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QStorageInfo>
#include <QFontMetricsF>
#include <QCursor>
#include <QClipboard>
#include <QtMath>
#include <QStyleHints>
#include <QStyleOptionSlider>
#include <QSysInfo>
#include <QTimer>
#include <QToolTip>
#include <QWindow>
#include <QUrl>
#include <QVariant>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#include <powrprof.h>
#pragma comment(lib, "powrprof.lib")
#endif
namespace {
class NotificationBanner final : public ShellSurface {
  public:
    NotificationBanner(NotificationStore *store, DesktopNotification notice, const ApplicationCatalog *catalog,
                       std::function<void()> open)
        : ShellSurface("desktopNotificationBanner"), m_store(store), m_notice(std::move(notice)),
          m_open(std::move(open)), m_icon(ShellIcons::notificationIcon(m_notice, catalog)) {
        setAccessibleName(m_notice.app);
        setProperty("systemNotification", m_notice.system);
        setProperty("windowTransitionsExcluded", true);
        enableShapeInput();
        setNotificationCompositionEnabled(true);
        setGlassObjectContinuousCorners(0, true);
        setNotificationObjectMaterial(0, 0.f, true, false);
        m_close = addGlassObject({}, {});
        setNotificationObjectMaterial(m_close, 1.f, true, true);
        setGlassObjectVisible(m_close, false);
        connect(store, &NotificationStore::previewVisibilityChanged, this, [this] {
            if (!isVisible())
                return;
            const bool wasExpanded = m_expanded;
            layoutBanner();
            if (wasExpanded && !m_expanded)
                scheduleDismissal();
        });
        connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [this](const QString &key) {
            if (key == ShellPreferences::notificationBannerScaleKey && isVisible() && !m_closing)
                layoutBanner();
        });
        m_expiry.setSingleShot(true);
        // NotificationCenter 26B131 passes five seconds to its banner dismissal scheduler.
        m_expiry.setInterval(5000);
        connect(&m_expiry, &QTimer::timeout, this, &NotificationBanner::dismiss);
        connect(&m_slide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_offset = value.toReal();
            updateCard();
        });
        connect(&m_slide, &QVariantAnimation::finished, this, [this] {
            if (m_closing)
                deleteLater();
            else
                scheduleDismissal();
        });
    }

    void showAt(const QRect &area, int top) {
        m_workArea = area;
        m_top = top;
        layoutBanner();
        slideTo(0);
    }

  protected:
    void dismiss() override {
        if (m_closing)
            return;
        m_closing = true;
        m_expiry.stop();
        slideTo(qreal(width()));
    }

    void enterEvent(QEnterEvent *event) override {
        ShellSurface::enterEvent(event);
        m_expiry.stop();
        updateCard();
    }

    void leaveEvent(QEvent *event) override {
        ShellSurface::leaveEvent(event);
        scheduleDismissal();
        updateCard();
    }

    void paintOverlay(QPainter &painter) override {
        painter.save();
        painter.translate(m_card.topLeft());
        painter.setClipRect(QRectF(QPointF(), m_card.size()), Qt::IntersectClip);
        const qreal textWidth = qMax(0., m_card.width() - 73);
        painter.drawImage(QRectF(13, (m_card.height() - 32) / 2, 32, 32), m_icon);
        QFont title = font();
        title.setPixelSize(13);
        title.setWeight(QFont::DemiBold);
        const QString heading = m_store->showsPreviews() && !m_notice.title.isEmpty() ? m_notice.title : m_notice.app;
        const auto elapsed = m_notice.time.secsTo(QDateTime::currentDateTime()) / 60;
        const QString time = m_notice.time.isValid() && elapsed > 0
            ? QStringLiteral("%1 分钟前").arg(elapsed) : QStringLiteral("现在");
        QFont timeFont = bodyFont();
        timeFont.setPixelSize(11);
        const qreal timeWidth = QFontMetricsF(timeFont).horizontalAdvance(time);
        const qreal timeRight = 57 + textWidth - (hasDetails() ? 18 : 0);
        const int titleWidth = qMax(0, qFloor(timeRight - 57 - timeWidth - 8));
        label(painter, QRectF(57, 8, titleWidth, 19),
            QFontMetrics(title).elidedText(heading, Qt::ElideRight, titleWidth), 13, true);
        label(painter, QRectF(timeRight - timeWidth, 8, timeWidth, 19), time, 11, false, mutedInk(),
              Qt::AlignRight | Qt::AlignVCenter);
        painter.setPen(ink());
        if (m_bodyLayout) {
            AppText::PaintDevice device(painter, ClearTypeText::FontSelection::Painter);
            QPainter textPainter(&device);
            textPainter.setPen(painter.pen());
            m_bodyLayout->draw(&textPainter, QPointF(57, 28));
        }
        painter.restore();
        if (hasDetails()) {
            const QPointF center = detailsRect().center();
            const qreal direction = m_expanded ? -1 : 1;
            painter.setPen(QPen(mutedInk(), 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(QPolygonF{center + QPointF(-3, -direction),
                                           center + QPointF(0, 2 * direction),
                                           center + QPointF(3, -direction)});
        }
        if (m_showClose) {
            const QPointF center = closeRect().center();
            const qreal extent = ShellAppearance::number("notificationPanel.dismissGlyphSize");
            const QRectF symbol(center - QPointF(extent / 2, extent / 2), QSizeF(extent, extent));
            if (!drawReferenceIcon(painter, symbol, QStringLiteral("close"), ink()))
                glyph(painter, symbol, QStringLiteral("close"), ink());
        }
    }

  private:
    void scheduleDismissal() {
        if (!m_closing && !m_expanded && !underMouse() && m_slide.state() != QAbstractAnimation::Running)
            m_expiry.start();
    }

    QFont bodyFont() const {
        QFont body = font();
        body.setPixelSize(13);
        body.setWeight(QFont::Normal);
        return body;
    }

    std::unique_ptr<QTextLayout> makeBodyLayout() {
        const bool preview = m_store->showsPreviews();
        const QString body = preview ? m_notice.body : QStringLiteral("通知内容已隐藏");
        const QFont face = bodyFont();
        const qreal available = qMax(1., m_cardWidth - 73.);
        auto layout = std::make_unique<QTextLayout>(body, face);
        QTextOption options;
        options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout->setTextOption(options);
        const auto positionLines = [&](int limit) {
            layout->beginLayout();
            qreal y = 0;
            int end = 0;
            for (int i = 0; i < limit; ++i) {
                QTextLine line = layout->createLine();
                if (!line.isValid())
                    break;
                line.setLineWidth(available);
                line.setPosition(QPointF(0, y));
                end = line.textStart() + line.textLength();
                y += line.height();
            }
            layout->endLayout();
            return end;
        };
        const int compactEnd = positionLines(4);
        m_hasMoreBody = preview && compactEnd < body.size();
        const int availableHeight = m_workArea.bottom() + 1 - m_top - 49;
        const int expandedLines = qBound(4, qFloor(availableHeight / QFontMetricsF(face).lineSpacing()), 20);
        const int limit = m_expanded && m_hasMoreBody ? expandedLines : 4;
        const int visibleEnd = limit > 4 ? positionLines(limit) : compactEnd;
        if (visibleEnd < body.size() && layout->lineCount() > 0) {
            const int lastLine = layout->lineAt(layout->lineCount() - 1).textStart();
            layout->setText(body.left(lastLine) + QFontMetricsF(face).elidedText(
                body.mid(lastLine).simplified(), Qt::ElideRight, available));
            positionLines(limit);
        }
        return layout;
    }

    void layoutBanner() {
        constexpr int gutter = 10;
        const int margin = qRound(ShellAppearance::number("notificationPanel.margin"));
        const int preferredWidth = qRound(ShellAppearance::number("notificationPanel.preferredWidth") *
            ShellPreferences::instance()->scale(ShellPreferences::notificationBannerScaleKey));
        m_cardWidth = qMax(1, qMin(preferredWidth,
                                   m_workArea.width() - margin - 2 * gutter));
        if (!m_store->showsPreviews())
            m_expanded = false;
        m_bodyLayout = makeBodyLayout();
        m_cardHeight = qMax(56, qCeil(39 + m_bodyLayout->boundingRect().height()));
        const QRect bounds(m_workArea.right() + 1 - margin - m_cardWidth - gutter,
                           m_top - gutter, m_cardWidth + 2 * gutter, m_cardHeight + 2 * gutter);
        if (!isVisible())
            m_offset = bounds.width();
        present(bounds, false);
        updateCard();
    }

    bool hasDetails() const { return m_hasMoreBody && m_store->showsPreviews(); }

    QRectF detailsRect() const {
        return QRectF(m_card.right() - 30, m_card.top() + 6, 22, 22);
    }

    QRectF closeRect() const {
        const qreal inset = ShellAppearance::number("notificationPanel.dismissOffset");
        const qreal size = ShellAppearance::number("notificationPanel.dismissSize");
        return QRectF(m_card.topLeft() - QPointF(inset, inset), QSizeF(size, size));
    }

    void updateCard() {
        constexpr int gutter = 10;
        m_card = QRectF(gutter + m_offset, gutter, m_cardWidth, m_cardHeight);
        setSurfaceRect(m_card, ShellAppearance::number("notificationPanel.noticeRadius"));
        m_showClose = underMouse() && !m_closing;
        const QRectF close = closeRect();
        setGlassObjectGeometry(m_close, close.topLeft(), close.size());
        setGlassObjectCornerRadius(m_close, float(close.height() / 2));
        setGlassObjectVisible(m_close, m_showClose);
        m_hits.clear();
        if (!m_closing) {
            addHit(m_card.intersected(rect()), "openNotification", QStringLiteral("打开通知"), [this] {
                if (!m_notice.system) {
                    dismiss();
                    if (m_open)
                        m_open();
                    return;
                }
                const auto complete = [this](bool success) {
                    if (!isVisible() || m_closing)
                        return;
                    if (success)
                        dismiss();
                    else
                        QToolTip::showText(QCursor::pos(), QStringLiteral("此通知无法激活，可在 Windows 通知中心查看"), this);
                };
                if (!m_store->activate(m_notice, this, complete))
                    complete(false);
            });
            if (hasDetails()) {
                const QString name = m_expanded ? QStringLiteral("收起通知") : QStringLiteral("展开通知");
                addHit(detailsRect().intersected(rect()), "notificationDetails", name, [this] {
                    m_expanded = !m_expanded;
                    m_expiry.stop();
                    layoutBanner();
                    scheduleDismissal();
                });
            }
            if (m_showClose)
                addHit(close.intersected(rect()), "closeNotification", QStringLiteral("关闭通知"),
                       [this] { dismiss(); });
        }
        update();
    }

    void slideTo(qreal offset) {
        m_slide.stop();
        m_slide.setStartValue(m_offset);
        m_slide.setEndValue(offset);
        m_slide.setDuration(m_closing ? 180 : 360);
        m_slide.setEasingCurve(m_closing ? QEasingCurve::InCubic : QEasingCurve::OutCubic);
        m_slide.start();
    }

    NotificationStore *m_store;
    DesktopNotification m_notice;
    std::function<void()> m_open;
    QImage m_icon;
    std::unique_ptr<QTextLayout> m_bodyLayout;
    QRect m_workArea;
    QRectF m_card;
    QVariantAnimation m_slide;
    QTimer m_expiry;
    qreal m_offset = 0;
    int m_close = -1, m_top = 0, m_cardWidth = 0, m_cardHeight = 0;
    bool m_closing = false, m_showClose = false;
    bool m_expanded = false, m_hasMoreBody = false;
};

qreal aboutMetric(const char *key) {
    return ShellAppearance::number(key);
}

#ifdef Q_OS_WIN
QString systemSerialNumber() {
    constexpr DWORD provider = 'RSMB';
    constexpr int headerSize = 8;
    const auto size = GetSystemFirmwareTable(provider, 0, nullptr, 0);
    if (size <= headerSize)
        return {};
    QByteArray data(size, Qt::Uninitialized);
    if (GetSystemFirmwareTable(provider, 0, data.data(), size) != size)
        return {};
    const QByteArray terminator(2, '\0');
    for (qsizetype offset = headerSize; offset + 4 <= data.size();) {
        const int length = uchar(data[offset + 1]);
        if (length < 4 || offset + length >= data.size())
            break;
        const qsizetype strings = offset + length;
        const qsizetype tail = data.indexOf(terminator, strings);
        if (tail < 0)
            break;
        if (data[offset] == 1 && length > 7) {
            int index = uchar(data[offset + 7]);
            for (qsizetype cursor = strings; index > 0 && cursor < tail; --index) {
                const qsizetype next = data.indexOf('\0', cursor);
                if (index == 1)
                    return QString::fromLatin1(data.constData() + cursor, next - cursor).trimmed();
                cursor = next + 1;
            }
            break;
        }
        offset = tail + terminator.size();
    }
    return {};
}
#endif

class ComputerPanel final : public ShellSurface {
  public:
    explicit ComputerPanel() : ShellSurface("desktopComputerInfo", true) {
        setWindowTitle(QStringLiteral("关于本机"));
        setAccessibleName(windowTitle());
        setDismissOnOutside(false);
        setWindowFlag(Qt::WindowStaysOnTopHint, false);
        setProperty("windowTransitionsExcluded", true);
        synchronizeMaterial();
        enableShapeInput();

        // Observed WindowServer bounds at 26B131, relative to the first visible frame.
        m_opening.setDuration(207);
        m_opening.setKeyValues({
            {0., QSizeF(274, 493)}, {3. / 207, QSizeF(276, 495)},
            {24. / 207, QSizeF(278, 497)}, {40. / 207, QSizeF(278, 499)},
            {61. / 207, QSizeF(280, 501)}, {74. / 207, QSizeF(280, 503)},
            {107. / 207, QSizeF(280, 505)}, {1., QSizeF(280, 503)},
        });
        connect(&m_opening, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            const auto frame = openingFrame(value.toSizeF());
            setFixedSize(frame.size());
            move(frame.topLeft());
        });

        QString cpu = QSysInfo::currentCpuArchitecture();
        QString ram, serial;
        m_model = QSysInfo::machineHostName();
        m_subtitle = QSysInfo::currentCpuArchitecture();
#ifdef Q_OS_WIN
        QSettings processor(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0"),
                            QSettings::NativeFormat);
        cpu = processor.value("ProcessorNameString", cpu).toString().simplified();
        QSettings bios(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\BIOS"),
                       QSettings::NativeFormat);
        const QString product = bios.value("SystemProductName").toString().trimmed();
        if (!product.isEmpty() && product.compare(QStringLiteral("System Product Name"), Qt::CaseInsensitive) != 0)
            m_model = product;
        const QString family = bios.value("SystemFamily").toString().trimmed();
        if (!family.isEmpty() && family != m_model && family.compare(QStringLiteral("To be filled by O.E.M."), Qt::CaseInsensitive) != 0)
            m_subtitle = family;
        MEMORYSTATUSEX memory{sizeof(memory)};
        if (GlobalMemoryStatusEx(&memory))
            ram = QStringLiteral("%1 GB").arg(memory.ullTotalPhys / 1073741824., 0, 'f', 0);
        serial = systemSerialNumber();
#endif
        const QString drive = qEnvironmentVariable("SystemDrive");
        const QStorageInfo boot(drive.isEmpty() ? QDir::rootPath() : drive + QLatin1Char('/'));
        m_details = {{QStringLiteral("芯片"), cpu},
                     {QStringLiteral("内存"), ram},
                     {QStringLiteral("启动磁盘"), boot.displayName()},
                     {QStringLiteral("序列号"), serial},
                     {QStringLiteral("系统"), QSysInfo::prettyProductName()}};
    }

    static QSize referenceSize() {
        return QSize(qRound(aboutMetric("about.width")), qRound(aboutMetric("about.height")));
    }

    void showAbout(const QRect &frame) {
        m_opening.stop();
        m_openFrame = frame;
        bool animate = true;
#ifdef Q_OS_WIN
        BOOL systemAnimation = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &systemAnimation, 0);
        animate = systemAnimation != FALSE;
#endif
        if (isVisible() || !animate || frame.height() < referenceSize().height()) {
            present(frame);
            return;
        }
        present(openingFrame(m_opening.startValue().toSizeF()));
        m_opening.start();
    }

  protected:
    void dismiss() override { close(); }

    void synchronizeMaterial() override {
        ShellSurface::synchronizeMaterial();
        const bool frosted = materialStyle() == LiquidGlassStyle::Style::Ios18Blur;
        setGlassObjectVisible(0, frosted);
        setDesktopCaptureEnabled(frosted);
        if (frosted)
            setSurfaceRect(rect().adjusted(1, 1, -1, -1), aboutMetric("about.radius") * panelScale());
    }

    void resizeEvent(QResizeEvent* event) override {
        ShellSurface::resizeEvent(event);
        setSurfaceRect(rect().adjusted(1, 1, -1, -1), aboutMetric("about.radius") * panelScale());
    }

    bool event(QEvent *event) override {
        const bool handled = ShellSurface::event(event);
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::WindowActivate:
        case QEvent::DevicePixelRatioChange:
            update();
            if (isVisible() && windowHandle()) {
                if (!m_shadow)
                    m_shadow = NativeWindows::createWindowShadow(QStringLiteral("desktopComputerInfoShadow"));
                if (m_shadow)
                    NativeWindows::synchronizeWindowShadow(*m_shadow, *windowHandle());
            }
            break;
        case QEvent::WindowDeactivate:
            update();
            break;
        default:
            break;
        }
        return handled;
    }

    void hideEvent(QHideEvent *event) override {
        m_opening.stop();
        if (m_shadow)
            m_shadow->hide();
        ShellSurface::hideEvent(event);
    }

    QRegion popupInkFootprint() const override {
        QPainterPath mask;
        const qreal radius = aboutMetric("about.radius") * panelScale();
        mask.addRoundedRect(rect(), radius, radius);
        return QRegion(mask.toFillPolygon().toPolygon());
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (event->matches(QKeySequence::Close)) {
            event->accept();
            close();
            return;
        }
        ShellSurface::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && hitAt(event->position()) < 0 && windowHandle()) {
            if (m_opening.state() == QAbstractAnimation::Running) {
                m_opening.stop();
                setFixedSize(m_openFrame.size());
            }
            if (windowHandle()->startSystemMove()) {
                event->accept();
                return;
            }
        }
        ShellSurface::mousePressEvent(event);
    }

    void paintOverlay(QPainter &p) override {
        m_hits.clear();
        const QSize design = referenceSize();
        const qreal scale = panelScale();
        const QRectF frame(0, 0, design.width(), design.height());
        const qreal radius = aboutMetric("about.radius");
        const bool dark = darkModeEnabled();
        const auto color = [dark](const char *key) { return ShellAppearance::color(key, dark); };
        const QColor text = color("about.ink");
        const QColor muted = color("about.secondary");
        const qreal titlebar = aboutMetric("about.titlebarHeight");
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const qreal physicalStroke = 1. / devicePixelRatioF();
        const qreal insetStroke = physicalStroke / 2;
        if (materialStyle() == LiquidGlassStyle::Style::Ios18Blur)
            p.setBrush(Qt::NoBrush);
        else
            p.setBrush(color("about.background"));
        p.setPen(QPen(color("about.border"), physicalStroke));
        p.drawRoundedRect(QRectF(rect()).adjusted(insetStroke, insetStroke, -insetStroke, -insetStroke),
                          radius * scale, radius * scale);

        const QPointF offset((width() - frame.width() * scale) / 2, (height() - frame.height() * scale) / 2);
        QTransform inputTransform;
        inputTransform.translate(offset.x(), offset.y());
        inputTransform.scale(scale, scale);
        p.setWorldTransform(inputTransform, true);
        const qreal stroke = insetStroke / scale;

        const qreal dot = aboutMetric("about.trafficDiameter");
        const qreal trafficX = aboutMetric("about.trafficX");
        const qreal step = aboutMetric("about.trafficGap");
        const QPointF closeCenter(trafficX, titlebar / 2);
        const QRectF closeBounds(closeCenter - QPointF(dot / 2, dot / 2), QSizeF(dot, dot));
        const QRectF closeHit = inputTransform.mapRect(closeBounds);
        addHit(closeHit, "closeInfo", QStringLiteral("关闭"), [this] { close(); });
        const bool active = isActiveWindow();
        const bool hoverClose = active && closeHit.contains(mapFromGlobal(QCursor::pos()));
        p.setPen(Qt::NoPen);
        p.setBrush(active ? ShellAppearance::sourceColor("about.trafficClose") : color("about.trafficInactive"));
        p.drawEllipse(closeCenter, dot / 2, dot / 2);
        p.setBrush(color("about.trafficInactive"));
        for (int index = 1; index <= 2; ++index)
            p.drawEllipse(closeCenter + QPointF(step * index, 0), dot / 2, dot / 2);
        if (hoverClose)
            glyph(p, QRectF(closeCenter - QPointF(dot / 2, dot / 2), QSizeF(dot, dot)),
                  QStringLiteral("close"), ShellAppearance::sourceColor("about.trafficCloseInk"));

        const qreal inset = aboutMetric("about.contentInset");
        const qreal artSize = aboutMetric("about.deviceSize");
        const QRectF art((frame.width() - artSize) / 2, aboutMetric("about.deviceTop"), artSize, artSize);
        const QSizeF deviceSize = QSizeF(m_device.size()).scaled(art.size(), Qt::KeepAspectRatio);
        p.drawImage(QRectF(art.center() - QPointF(deviceSize.width(), deviceSize.height()) / 2,
                           deviceSize), m_device);
        const auto centeredText = [&](const char *top, qreal height) {
            return QRectF(inset, aboutMetric(top), design.width() - 2 * inset, height);
        };
        const int titleSize = qRound(aboutMetric("about.titleFont"));
        const int bodySize = qRound(aboutMetric("about.bodyFont"));
        const int noteSize = qRound(aboutMetric("about.noteFont"));
        const auto clipped = [&](const QString &value, qreal available, int size, bool bold = false) {
            QFont display = font();
            display.setPixelSize(size);
            display.setWeight(bold ? QFont::DemiBold : QFont::Normal);
            return QFontMetrics(display).elidedText(value, Qt::ElideRight, qMax(0, qFloor(available)));
        };
        const qreal line = aboutMetric("about.lineHeight");
        const QRectF title = centeredText("about.titleTop", titleSize + line / 2);
        label(p, title, clipped(m_model, title.width(), titleSize, true), titleSize, true, text, Qt::AlignCenter);
        const auto subtitle = centeredText("about.subtitleTop", line);
        label(p, subtitle, clipped(m_subtitle, subtitle.width(), noteSize), noteSize, false, muted, Qt::AlignCenter);

        const qreal axis = frame.width() * aboutMetric("about.detailsAxis");
        const qreal halfGap = aboutMetric("about.detailsGap") / 2;
        qreal y = subtitle.bottom() + aboutMetric("about.sectionSpacing");
        for (const auto &pair : m_details) {
            const QRectF name(inset, y, axis - halfGap - inset, line);
            const QRectF value(axis + halfGap, y, frame.width() - axis - halfGap - inset, line);
            label(p, name, pair.first, bodySize, false, text, Qt::AlignRight | Qt::AlignVCenter);
            QString displayed = pair.second.isEmpty() ? QStringLiteral("—") : pair.second;
            const bool osRow = pair.first == QStringLiteral("系统");
            if (osRow && m_showSystemBuild) {
                const QString suffix = systemBuildSuffix();
                QFont bodyFont = font();
                bodyFont.setPixelSize(bodySize);
                const qreal buildWidth = QFontMetricsF(bodyFont).horizontalAdvance(suffix);
                displayed = clipped(displayed, value.width() - buildWidth, bodySize) + suffix;
            } else {
                displayed = clipped(displayed, value.width(), bodySize);
            }
            label(p, value, displayed, bodySize, false, muted);
            if (osRow && !m_showSystemBuild) {
                addHit(inputTransform.mapRect(value), "showSystemBuild", QStringLiteral("显示系统版本号"),
                       [this] {
                           m_showSystemBuild = true;
                           setAccessibleDescription(QSysInfo::prettyProductName() + systemBuildSuffix());
                           update();
                       });
            }
            if (pair.first == QStringLiteral("序列号") && !pair.second.isEmpty()) {
                addHit(inputTransform.mapRect(value), "copySerial", QStringLiteral("拷贝序列号"),
                       [serial = pair.second] { QGuiApplication::clipboard()->setText(serial); });
            }
            y += line + aboutMetric("about.detailSpacing");
        }

        const qreal buttonWidth = aboutMetric("about.buttonWidth");
        const qreal buttonTop = y - aboutMetric("about.detailSpacing") + aboutMetric("about.sectionSpacing");
        const QRectF more((frame.width() - buttonWidth) / 2, buttonTop,
                          buttonWidth, aboutMetric("about.buttonHeight"));
        const QRectF moreHit = inputTransform.mapRect(more);
        p.setPen(Qt::NoPen);
        p.setBrush(color(moreHit.contains(mapFromGlobal(QCursor::pos()))
                             ? "about.buttonHover" : "about.button"));
        const qreal buttonRadius = aboutMetric("about.buttonRadius");
        p.drawRoundedRect(more, buttonRadius, buttonRadius);
        label(p, more, QStringLiteral("更多信息…"), bodySize, true, text, Qt::AlignCenter);
        addHit(moreHit, "moreInfo", QStringLiteral("更多信息…"),
               [] { QDesktopServices::openUrl(QUrl("ms-settings:about")); });

        const QRectF report(inset, more.bottom() + aboutMetric("about.moreInfoSpacing"),
                            frame.width() - 2 * inset, line);
        const QString reportText = QStringLiteral("系统报告");
        QFont reportFont = font();
        reportFont.setPixelSize(noteSize);
        const qreal reportWidth = QFontMetricsF(reportFont).horizontalAdvance(reportText);
        const QRectF reportLink(report.center().x() - reportWidth / 2, report.y(), reportWidth, report.height());
        label(p, reportLink, reportText, noteSize, false, muted, Qt::AlignCenter);
        p.setPen(muted);
        p.drawLine(reportLink.left(), reportLink.bottom() - stroke, reportLink.right(), reportLink.bottom() - stroke);
        addHit(inputTransform.mapRect(reportLink), "systemReport", reportText,
               [] { QProcess::startDetached("msinfo32.exe", {}); });
        const QRectF notice(inset, report.bottom() + aboutMetric("about.legalSpacing"),
                            frame.width() - 2 * inset, line * 2);
        label(p, notice, QStringLiteral("© Microsoft Corporation\n保留所有权利。"), noteSize,
              false, muted, Qt::AlignCenter);
        p.restore();
    }

  private:
    static QString systemBuildSuffix() {
        return QStringLiteral(" (%1)").arg(QSysInfo::kernelVersion());
    }

    qreal panelScale() const {
        const auto design = referenceSize();
        return qMin(width() / qreal(design.width()), height() / qreal(design.height()));
    }

    QRect openingFrame(QSizeF sample) const {
        const QSize design = referenceSize();
        const QSize size(qRound(m_openFrame.width() * sample.width() / design.width()),
                         qRound(m_openFrame.height() * sample.height() / design.height()));
        const QPoint center = m_openFrame.topLeft() + QPoint(m_openFrame.width() / 2, m_openFrame.height() / 2);
        return QRect(center - QPoint(size.width() / 2, size.height() / 2), size);
    }

    QVariantAnimation m_opening;
    QRect m_openFrame;
    std::unique_ptr<QWindow> m_shadow;
    QImage m_device{QStringLiteral(":/desktop/about-computer.png")};
    QList<QPair<QString, QString>> m_details;
    QString m_model, m_subtitle;
    bool m_showSystemBuild = false;
};
} // namespace
DesktopController::DesktopController(QObject *parent, bool registerInput) : QObject(parent) {
    qApp->setProperty("desktopShellController", QVariant::fromValue<QObject *>(this));
    m_apps = new ApplicationCatalog(this);
    connect(m_apps, &ApplicationCatalog::finderRequested, this, [this](const QString &path) {
        if (!openFinderFolder(path))
            m_notices->post(QStringLiteral("文件资源管理器"), QStringLiteral("无法打开文件夹：%1").arg(path));
    });
    m_windows = new WindowModel(this);
    m_system = new SystemControls(this);
    m_notices = new NotificationStore(this);
    const auto action = [this](const QString &command) { dispatch(command); };
    m_dock = new DockWindow(m_apps, m_windows, action);
    m_windows->setMinimizeTarget(
        [this](const DesktopWindow &window) { return m_dock->minimizeTarget(window); }, registerInput);
    m_windows->setStageStripTarget([this](const QString &display, quintptr id, quintptr selected) {
        for (auto it = m_stageStrips.cbegin(); it != m_stageStrips.cend(); ++it) {
            if (WindowModel::stageDisplay(it.key()) == display)
                return it.value()->stageStripTarget(id, selected);
        }
        return DesktopWindowMotion::StagePreviewSlices{};
    });
    m_bar = new MenuBarWindow(m_apps, m_windows, m_system, action);
    connect(m_notices, &NotificationStore::posted, this, [this](const QString &title, const QString &body) {
        DesktopNotification notice;
        notice.app = QStringLiteral("macdowsOS Desktop");
        notice.title = title;
        notice.body = body;
        if (ShellPreferences::instance()->value("shell/notifications/enabled", true).toBool()
            && !ShellPreferences::instance()->value("shell/focus").toBool()
            && !NotificationStore::localAlertsMuted()
            && ShellPreferences::instance()->value("shell/notifications/sound").toBool())
            QApplication::beep();
        queueNotificationBanner(std::move(notice));
    });
    connect(m_notices, &NotificationStore::systemPosted, this, &DesktopController::queueNotificationBanner);
    connect(m_notices, &NotificationStore::changed, this, [this] {
        if (!m_notices->nativeBannersSuppressed())
            updateNotificationRouting();
    });
    connect(m_apps, &ApplicationCatalog::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("应用程序"), error); });
    connect(m_windows, &WindowModel::changed, this, [this] {
        if (!m_windows->stageEnabled())
            return;
        const auto *prefs = ShellPreferences::instance();
        if (!prefs->value("shell/stage/desktopItems", true).toBool())
            applyDesktopItems();
        if (!prefs->value("shell/widgets/stage", true).toBool())
            applyWidgets();
    });
    connect(m_windows, &WindowModel::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("窗口操作"), error); });
    connect(m_system, &SystemControls::failed, this,
            [this](const QString &error) { m_notices->post(QStringLiteral("系统控制"), error); });
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
            &DesktopController::apply);
    connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen *screen) {
        connect(screen, &QScreen::geometryChanged, this, [this] { apply("shell/display"); });
        connect(screen, &QScreen::availableGeometryChanged, this,
                [this] { apply("shell/display"); });
        apply("shell/display");
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] { apply("shell/display"); });
    for (auto *screen : QGuiApplication::screens()) {
        connect(screen, &QScreen::geometryChanged, this, [this] { apply("shell/display"); });
        connect(screen, &QScreen::availableGeometryChanged, this, [this] {
            if (!m_applying)
                QTimer::singleShot(0, this, [this] { apply("shell/display"); });
        });
    }
    qApp->installEventFilter(this);
    if (registerInput) {
        m_input = new DesktopInput(
            action,
            [this](const QString &error) { m_notices->post(QStringLiteral("快捷键"), error); },
            this);
        m_input->setDockPointerMotionHandler([this](QPoint delta) {
            m_dock->observeDisplayEdgeMotion(delta);
        });
        m_input->setStageDragHandler([this](quintptr id, QPoint pointer) {
            const auto *screen = id ? QGuiApplication::screenAt(pointer) : nullptr;
            for (auto it = m_stageStrips.cbegin(); it != m_stageStrips.cend(); ++it)
                it.value()->updateStageDropPreview(it.key() == screen ? id : 0, pointer);
        });
        m_input->setStageDropHandler([this](quintptr id, QPoint pointer, const QRect &originalBounds,
                                            int horizontalMovement) {
            auto *strip = m_stageStrips.value(QGuiApplication::screenAt(pointer));
            if (strip && strip->acceptStageDrop(id, pointer, horizontalMovement, originalBounds))
                return true;
            if (m_windows->stageEnabled())
                m_windows->refresh();
            return false;
        });
    }
}
DesktopController::~DesktopController() {
    m_started = false;
    delete std::exchange(m_desktopItems, nullptr);
    qApp->removeEventFilter(this);
    m_windows->restoreWallpaperWindows();
    delete m_input;
    m_input = nullptr;
    closePanels();
    delete m_about;
    m_notificationBanners.clear();
    delete m_toast;
    qDeleteAll(m_stageStrips);
    m_stageStrips.clear();
    delete m_overview;
    delete m_notificationPanel;
    delete m_control;
    delete m_search;
    delete m_bar;
    m_windows->setMinimizeTarget({});
    delete m_dock;
    m_windows->setStageEnabled(false);
    applyDesktopItems();
    if (qApp->property("desktopShellController").value<QObject *>() == this)
        qApp->setProperty("desktopShellController", {});
}
void DesktopController::start() {
    m_started = true;
    if (m_input) {
        m_notices->enableNativeBannerTakeover();
        m_dock->setDesktopIntegrationEnabled(true);
    }
    apply();
}
QScreen *DesktopController::targetScreen() const {
    const QString wanted = ShellPreferences::instance()->value("shell/display").toString();
    for (auto *screen : QGuiApplication::screens())
        if (screen->name() == wanted)
            return screen;
    return QGuiApplication::primaryScreen();
}
void DesktopController::apply(const QString &key) {
    if (m_applying)
        return;
    m_applying = true;
    auto *prefs = ShellPreferences::instance();
    if (key.isEmpty() || key == "shell/display")
        m_dock->applyPreferences();
    if (key.isEmpty() || key == "shell/display")
        m_bar->applyPreferences();
    if (key.isEmpty() || key == "shell/theme" || key == "shell/accent" ||
        key == "shell/highlight") {
        DesktopWidget::setGlobalDarkMode(prefs->dark());
        QPalette palette = qApp->palette();
        QColor accent = prefs->accent();
        qApp->setProperty("desktopAccent", accent);
        static const QStringList highlightColors = {"#0a84ff", "#0a84ff", "#af52de",
                                                    "#ff4fa3", "#ff453a", "#ff9f0a",
                                                    "#ffd60a", "#30d158", "#8e8e93"};
        const int highlight = prefs->value("shell/highlight").toInt();
        palette.setColor(QPalette::Highlight,
                         highlight ? QColor(highlightColors.value(highlight, highlightColors[0]))
                                   : accent);
        palette.setColor(QPalette::HighlightedText, Qt::white);
        qApp->setPalette(palette);
        for (auto *widget : QApplication::allWidgets()) {
            if (auto *settings = dynamic_cast<SettingsDialog *>(widget))
                settings->setDarkAppearance(prefs->dark());
            else if (auto *dialog = dynamic_cast<MacDialog *>(widget))
                dialog->setDarkAppearance(prefs->dark());
        }
    }
    if (key.isEmpty() || key == "shell/iconStyle" || key == "shell/accent" ||
        key == "shell/wallpaperTint")
        for (auto *widget : QApplication::allWidgets())
            if (auto *surface = qobject_cast<QtGlassFlowScene *>(widget))
                surface->reloadShellAppearance();
    if (key.isEmpty() || key == "shell/sidebarSize") {
        qApp->setProperty(
            "desktopSidebarScale",
            QList<qreal>{.82, 1., 1.2}.value(prefs->value("shell/sidebarSize", 1).toInt(), 1.));
        for (auto *w : QApplication::allWidgets())
            if (auto *settings = dynamic_cast<SettingsDialog *>(w))
                settings->refreshShellPreferences();
    }
    if (key.isEmpty() || key.startsWith("shell/stage/") || key.startsWith("shell/dock/") || key == "shell/display") {
        const bool stage = prefs->value("shell/stage/enabled").toBool();
        if (stage)
            applyStageScreens(true);
        m_windows->setStageEnabled(stage);
        if (!stage)
            applyStageScreens(false);
        applyDesktopItems();
    }
    if (key.isEmpty() || key == "shell/focus" || key.startsWith("shell/notifications/"))
        updateNotificationRouting();
    if (key == "shell/desktop/icons") {
        if (m_nativeDesktopIconsBeforeOverride)
            m_nativeDesktopIconsBeforeOverride = prefs->value(key).toBool();
        else if (!m_desktopItems && !m_windows->stageEnabled())
            WindowModel::setDesktopIconsVisible(prefs->value(key).toBool());
    }
    if (key.startsWith("shell/desktop/")) {
        if (key == "shell/desktop/takeover" || key == "shell/desktop/clickWallpaper")
            m_windows->restoreWallpaperWindows();
        applyDesktopItems();
    }
    if (key.isEmpty() || key == "shell/display" || key.startsWith("shell/widgets/") || key.startsWith("shell/stage/"))
        applyWidgets();
    if (key.isEmpty() || key == "shell/scrollbars" || key == "shell/scrollClick")
        for (auto *widget : QApplication::allWidgets())
            if (auto *area = qobject_cast<QScrollArea *>(widget)) {
                DesktopScrollPolicy::configure(area);
            }
    m_system->setEnabled(prefs->value("shell/dock/enabled", true).toBool() ||
                         prefs->value("shell/bar/enabled", true).toBool());
    m_applying = false;
}
bool DesktopController::allowsBanner(bool system) const {
    const auto *prefs = ShellPreferences::instance();
    return prefs->value("shell/notifications/enabled", true).toBool()
        && !prefs->value("shell/focus").toBool() && !NotificationStore::localAlertsMuted()
        && (system ? m_relayWindowsBanners && m_notices->nativeBannersSuppressed()
                   : prefs->value("shell/notifications/banner", true).toBool());
}

void DesktopController::updateNotificationRouting() {
    const auto *prefs = ShellPreferences::instance();
    const int mode = prefs->value(NotificationStore::relayBannerSetting, NotificationStore::defaultBannerRelayMode).toInt();
    m_relayWindowsBanners = mode == NotificationStore::RelayAlways;
    if (m_started && m_input) {
        m_notices->setSystemMonitoringEnabled(prefs->value("shell/notifications/enabled", true).toBool()
            && m_relayWindowsBanners);
    }
    m_notificationBanners.removeIf([this](const DesktopNotification &notice) {
        return !allowsBanner(notice.system);
    });
    if (m_toast) {
        if (allowsBanner(m_toast->property("systemNotification").toBool()))
            m_toast->update();
        else {
            m_toast->hide();
            m_toast->deleteLater();
        }
    }
}

void DesktopController::queueNotificationBanner(DesktopNotification notice) {
    if (!allowsBanner(notice.system) || (m_notificationPanel && m_notificationPanel->isVisible()))
        return;
    // The notification center retains history even when a burst exceeds the banner queue.
    if (m_notificationBanners.size() == 12)
        m_notificationBanners.dequeue();
    m_notificationBanners.enqueue(std::move(notice));
    presentNextNotificationBanner();
}

void DesktopController::presentNextNotificationBanner() {
    if (m_toast || m_notificationBanners.isEmpty() || (m_notificationPanel && m_notificationPanel->isVisible()))
        return;
    auto *screen = targetScreen();
    if (!screen)
        return;
    while (!m_notificationBanners.isEmpty()) {
        auto notice = m_notificationBanners.dequeue();
        if (!allowsBanner(notice.system))
            continue;
        auto *banner = new NotificationBanner(m_notices, std::move(notice), m_apps, [this] {
            if (!m_notificationPanel || !m_notificationPanel->isVisible() || m_notificationPanel->isClosing())
                dispatch("notifications");
        });
        m_toast = banner;
        connect(banner, &QObject::destroyed, this, [this] {
            QTimer::singleShot(0, this, &DesktopController::presentNextNotificationBanner);
        });
        const QRect area = screen->availableGeometry();
        const int menuBarBottom = screen->geometry().top() + MenuBarWindow::preferredHeight();
        const int gap = qRound(ShellAppearance::number("notificationPanel.anchorGap"));
        banner->showAt(area, qMax(area.top(), menuBarBottom) + gap);
        return;
    }
}

void DesktopController::applyStageScreens(bool enabled) {
    const auto screens = QGuiApplication::screens();
    for (auto it = m_stageStrips.begin(); it != m_stageStrips.end();) {
        if (screens.contains(it.key())) {
            if (!enabled)
                it.value()->setStageScreen(nullptr);
            ++it;
        } else {
            delete it.value();
            it = m_stageStrips.erase(it);
        }
    }
    if (!enabled)
        return;
    for (auto *screen : screens) {
        auto *&strip = m_stageStrips[screen];
        if (!strip) {
            strip = new WindowOverview(m_windows, true, [this](const QString &action) { dispatch(action); });
            strip->setStageDock(m_dock);
        }
        strip->setStageScreen(screen);
    }
}

void DesktopController::applyDesktopItems() {
    auto* prefs = ShellPreferences::instance();
    const bool takeover = m_started && m_input && prefs->value("shell/desktop/takeover").toBool();
    if (takeover && !m_desktopItems) {
        const QPointer<DesktopController> self(this);
        m_desktopItems = new DesktopItems([self] {
            if (self)
                self->applyDesktopItems();
        }, [self] {
            if (!self)
                return;
            const int policy = ShellPreferences::instance()->value("shell/desktop/clickWallpaper").toInt();
            if (policy == 1 || (policy == 2 && self->m_windows->stageEnabled()))
                self->dispatch(QStringLiteral("wallpaper:") + WindowModel::stageDisplay(self->targetScreen()));
        }, [self](const QString& action) {
            if (self)
                self->dispatch(action);
        }, [self](const QString& path) {
            if (self)
                self->revealFinderFile(path);
        }, [self](const QString& error) {
            if (self)
                self->m_notices->post(QStringLiteral("桌面"), error);
        });
    } else if (!takeover && m_desktopItems) {
        auto* items = std::exchange(m_desktopItems, nullptr);
        items->hide();
        items->deleteLater();
    }
    auto* screen = targetScreen();
    const bool staging = m_windows->stageEnabled();
    const bool stageVisible = !staging || m_windows->stageContentVisible(WindowModel::stageDisplay(screen))
        || prefs->value("shell/stage/desktopItems").toBool();
    const bool managed = m_desktopItems && m_desktopItems->ready() && screen;
    if (m_desktopItems) {
        m_desktopItems->apply(screen, true,
                             prefs->value("shell/desktop/columnWidth").toInt(),
                             prefs->value("shell/desktop/rowHeight").toInt(),
                             prefs->value("shell/desktop/iconSize").toInt(),
                             stageVisible && prefs->value("shell/desktop/icons").toBool());
    }
    if (managed || staging) {
        if (!m_nativeDesktopIconsBeforeOverride)
            m_nativeDesktopIconsBeforeOverride = WindowModel::desktopIconsVisible();
        const bool explorerVisible = !managed && stageVisible;
        if (WindowModel::desktopIconsVisible() != explorerVisible)
            WindowModel::setDesktopIconsVisible(explorerVisible);
    } else if (m_nativeDesktopIconsBeforeOverride) {
        WindowModel::setDesktopIconsVisible(*m_nativeDesktopIconsBeforeOverride);
        m_nativeDesktopIconsBeforeOverride.reset();
    }
}

void DesktopController::applyWidgets() {
    auto *p = ShellPreferences::instance();
    const bool stage = m_windows->stageEnabled();
    const bool visible = p->value(stage ? "shell/widgets/stage" : "shell/widgets/desktop", true).toBool();
    DesktopWidget::setShellVisibility([this, stage, visible](const QScreen *screen) {
        return visible || (stage && m_windows->stageContentVisible(WindowModel::stageDisplay(screen)));
    });
    DesktopWidget::setShellDimmed(p->value("shell/widgets/alwaysDim", false).toBool());
}
void DesktopController::closePanels(QWidget *except) {
    if (m_search && m_search != except)
        m_search->dismiss();
    if (m_notificationPanel && m_notificationPanel != except)
        m_notificationPanel->dismiss();
    for (QWidget *panel : QList<QWidget *>{m_control, m_overview})
        if (panel && panel != except)
            panel->hide();
}
bool DesktopController::openFinderFolder(const QString &path) {
    return ShellFileOperations::openInExplorer(path);
}

void DesktopController::revealFinderFile(const QString &path) {
    if (!path.isEmpty() && !ShellFileOperations::openInExplorer(path, true))
        m_notices->post(QStringLiteral("文件资源管理器"), QStringLiteral("无法定位文件：%1").arg(path));
}

void DesktopController::dispatch(const QString &action) {
    const auto callback = [this](const QString &command) { dispatch(command); };
    auto *prefs = ShellPreferences::instance();
    if (action == "finder:new") {
        if (!openFinderFolder({}))
            m_notices->post(QStringLiteral("文件资源管理器"), QStringLiteral("无法打开文件资源管理器"));
        return;
    }
    const QString finderSearch = QStringLiteral("finder:search:");
    const QString cloudSearch = QStringLiteral("finder:search-icloud:");
    if (action.startsWith(finderSearch) || action.startsWith(cloudSearch)) {
        const bool inCloud = action.startsWith(cloudSearch);
        const auto query = action.mid(inCloud ? cloudSearch.size() : finderSearch.size());
        if (!query.trimmed().isEmpty()) {
            const QString folder = inCloud ? ApplicationCatalog::iCloudDriveFolder() : QString{};
            if ((inCloud && folder.isEmpty()) || !ShellFileOperations::searchInExplorer(query, folder))
                m_notices->post(QStringLiteral("文件资源管理器"), QStringLiteral("无法开始文件搜索。"));
        }
        return;
    }
    if (action.startsWith(QStringLiteral("finder:reveal:"))) {
        revealFinderFile(action.mid(14));
        return;
    }
    if (action == "finder" || action.startsWith("finder:")) {
        m_apps->launch("builtin:finder", action.startsWith("finder:") ? QStringList{action.mid(7)} : QStringList{});
        return;
    }
    if (action == "search" || action == "launchpad" || action == "panel:search") {
        QScreen *output = targetScreen();
        if (prefs->value("shell/display").toString().isEmpty()) {
            if (auto *pointerScreen = QGuiApplication::screenAt(QCursor::pos()))
                output = pointerScreen;
        }
        if (!m_search)
            m_search = new SearchPanel(m_apps, callback, m_bar);
        if (action == "search") {
            if (!m_search->isVisible() || m_search->launchpadMode())
                closePanels(m_search);
            m_search->toggleFromShortcut(output);
            return;
        }
        if (m_search->isVisible() && !m_search->isDismissing()
            && m_search->launchpadMode() == (action == "launchpad")) {
            m_search->dismiss();
            return;
        }
        closePanels(m_search);
        m_search->open(action == "launchpad", output);
        return;
    }
    if (action == "notifications") {
        if (!m_notificationPanel)
            m_notificationPanel = new NotificationPanel(m_notices, callback, m_bar, m_apps);
        if (m_notificationPanel->isVisible() && !m_notificationPanel->isClosing()) {
            m_notificationPanel->dismiss();
            return;
        }
        m_notificationBanners.clear();
        if (auto *banner = m_toast.data()) {
            m_toast.clear();
            banner->hide();
            banner->deleteLater();
        }
        closePanels(m_notificationPanel);
        m_notificationPanel->open(targetScreen(), m_bar->anchorFor("clock"));
        return;
    }
    if (action.startsWith("panel:")) {
        QString id = action.mid(6);
        if (QStringList{"backup", "input", "user", "voice"}.contains(id)) {
            SystemControls::openSettings(id);
            return;
        }
        if (!m_control)
            m_control = new ControlCenter(m_system, callback, m_bar);
        if (m_control->isVisible() && !m_control->isDismissing() && id == "control" &&
            (!m_control->detail().isEmpty() || m_control->isEditing())) {
            m_control->back();
            return;
        }
        if (m_control->isVisible() && !m_control->isDismissing() &&
            (id == "control" || m_control->detail() == id)) {
            m_control->dismiss();
            return;
        }
        closePanels(m_control);
        m_control->open(id, {}, targetScreen());
        return;
    }
    if (action == "overview" || action.startsWith("overview:")) {
        if (!m_overview)
            m_overview = new WindowOverview(m_windows, false, callback);
        if (m_overview->isVisible()) {
            m_overview->hide();
            return;
        }
        closePanels(m_overview);
        m_overview->open(targetScreen(),
                         action.startsWith("overview:") ? action.mid(9) : QString{});
        return;
    }
    if (action.startsWith("settings")) {
        closePanels();
        const QString page = action.section(':', 1);
        if (!page.isEmpty())
            QTimer::singleShot(0, qApp, [page] {
                const QHash<QString, SettingsDialog::Page> pages = {
                    {"Desktop", SettingsDialog::Desktop},
                    {"DesktopTakeover", SettingsDialog::DesktopTakeover},
                    {"MenuBar", SettingsDialog::MenuBar},
                    {"Windows", SettingsDialog::Windows},
                    {"Controls", SettingsDialog::Controls},
                    {"Search", SettingsDialog::Search},
                    {"Notifications", SettingsDialog::Notifications},
                    {"Appearance", SettingsDialog::Appearance},
                    {"About", SettingsDialog::About}};
                for (auto *widget : QApplication::topLevelWidgets())
                    if (auto *dialog = dynamic_cast<SettingsDialog *>(widget)) {
                        dialog->selectPage(pages.value(page, SettingsDialog::General));
                        break;
                    }
            });
        DesktopWidget::showSettingsDialog();
        return;
    }
    if (action == "library") {
        DesktopWidget::openLibrary();
        return;
    }
    if (action.startsWith("pin:")) {
        m_dock->pin(action.mid(4));
        return;
    }
    if (action == "toggleStage") {
        prefs->setValue("shell/stage/enabled", !prefs->value("shell/stage/enabled").toBool());
        return;
    }
    if (action == "showDesktop" || action.startsWith("wallpaper:")) {
        closePanels();
        if (m_windows->stageEnabled()) {
            auto *screen = QGuiApplication::screenAt(QCursor::pos());
            if (action.startsWith("wallpaper:")) {
                const auto clickedDisplay = action.mid(10);
                for (auto *candidate : QGuiApplication::screens())
                    if (WindowModel::stageDisplay(candidate) == clickedDisplay) {
                        screen = candidate;
                        break;
                    }
            }
            if (!screen)
                screen = targetScreen();
            if (auto *strip = m_stageStrips.value(screen))
                strip->toggleStageDesktop();
            else if (screen)
                m_windows->toggleStageDesktop(WindowModel::stageDisplay(screen));
        } else if (action.startsWith("wallpaper:") && prefs->value("shell/desktop/takeover").toBool()) {
            for (auto* screen : QGuiApplication::screens()) {
                if (WindowModel::stageDisplay(screen) == action.mid(10)) {
                    m_windows->toggleWallpaper(screen);
                    break;
                }
            }
        } else {
            WindowModel::showDesktop();
        }
        return;
    }
    if (action == "hideApp") {
        m_windows->hideApplication(m_windows->activeWindow().executable);
        return;
    }
    if (action == "hideOthers") {
        m_windows->hideApplication(m_windows->activeWindow().executable, true);
        return;
    }
    if (action == "showAll") {
        m_windows->restoreHidden();
        return;
    }
    if (action == "closeActive") {
        const auto active = m_windows->activeWindow();
        auto *modal = QApplication::activeModalWidget();
        if (active.process == QCoreApplication::applicationPid()) {
            auto *window = QWidget::find(WId(active.id));
            if (!window || !window->isVisible() ||
                !window->property("desktopApplicationWindow").toBool())
                return;
            if (modal) {
                auto *owner = modal;
                while (owner && owner != window)
                    owner = owner->parentWidget();
                if (owner)
                    modal->close();
                return;
            }
            if (!window->isEnabled())
                return;
        } else if (modal) {
            // A local modal must not close an unrelated retained application.
            return;
        }
#ifdef Q_OS_WIN
        DWORD process = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(active.id), &process);
        if (!process || process != active.process)
            return;
#endif
        m_windows->closeWindow(active.id);
        return;
    }
    if (action == "revealActive") {
        const auto active = m_windows->activeWindow();
        m_apps->reveal(active.executable);
        return;
    }
    if (action.startsWith("window:")) {
        const quintptr id = m_windows->activeWindow().id;
        const QString operation = action.mid(7);
        if (operation == "minimize")
            m_windows->minimize(id);
        else
            m_windows->tile(id, operation);
        return;
    }
    if (action.startsWith("minimizeId:")) {
        m_windows->minimize(action.mid(11).toULongLong());
        return;
    }
    if (action.startsWith("tileId:")) {
        const QStringList parts = action.split(':');
        if (parts.size() == 3)
            m_windows->tile(parts[1].toULongLong(), parts[2].toInt());
        return;
    }
    if (action.startsWith("edit:")) {
        editCommand(action.mid(5));
        return;
    }
    if (action.startsWith("power:")) {
        power(action.mid(6));
        return;
    }
    if (action.startsWith("location:")) {
        const QString id = action.mid(9);
        const QHash<QString, QStandardPaths::StandardLocation> locations = {
            {"home", QStandardPaths::HomeLocation},
            {"desktop", QStandardPaths::DesktopLocation},
            {"documents", QStandardPaths::DocumentsLocation},
            {"downloads", QStandardPaths::DownloadLocation},
            {"pictures", QStandardPaths::PicturesLocation},
            {"music", QStandardPaths::MusicLocation},
            {"videos", QStandardPaths::MoviesLocation}};
        if (locations.contains(id))
            m_apps->launch("builtin:finder", {QStandardPaths::writableLocation(locations.value(id))});
        else if (id == "applications")
            openFinderFolder(QStringLiteral("shell:AppsFolder"));
        else if (id == "computer")
            openFinderFolder(QStringLiteral("shell:MyComputerFolder"));
        else if (id == "network")
            openFinderFolder(QStringLiteral("shell:NetworkPlacesFolder"));
        else if (id == "trash")
            m_apps->launch("builtin:trash");
        return;
    }
    if (action == "screenshot") {
        closePanels();
        QDesktopServices::openUrl(QUrl("ms-screenclip:"));
        return;
    }
    if (action == "clipboard") {
#ifdef Q_OS_WIN
        INPUT keys[4]{};
        for (auto &key : keys)
            key.type = INPUT_KEYBOARD;
        keys[0].ki.wVk = VK_LWIN;
        keys[1].ki.wVk = 'V';
        keys[2].ki.wVk = 'V';
        keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].ki.wVk = VK_LWIN;
        keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
#endif
        return;
    }
    if (action == "emptyTrash") {
        if (!ShellFileOperations::emptyRecycleBin(m_bar ? m_bar->winId() : 0))
            m_notices->post(QStringLiteral("文件资源管理器"), QStringLiteral("无法打开废纸篓操作。"));
        return;
    }
    if (action == "systemInformation") {
        QProcess::startDetached("msinfo32.exe", {});
        return;
    }
    if (action == "taskmanager") {
        QProcess::startDetached("taskmgr.exe", {});
        return;
    }
    if (action == "store") {
        QDesktopServices::openUrl(QUrl("ms-windows-store:"));
        return;
    }
    if (action == "aboutComputer") {
        if (!m_about)
            m_about = new ComputerPanel;
        auto *screen = targetScreen();
        if (!screen)
            return;
        const QRect area = screen->availableGeometry();
        QSize size = ComputerPanel::referenceSize();
        if (size.width() > area.width() || size.height() > area.height())
            size.scale(area.size(), Qt::KeepAspectRatio);
        const int x = area.left() + (area.width() - size.width()) / 2;
        const int offsetY = qRound(area.height() * aboutMetric("about.verticalPosition") - size.height() / 2.);
        const int y = area.top() + qBound(0, offsetY, area.height() - size.height());
        static_cast<ComputerPanel *>(m_about.data())->showAbout(QRect(QPoint(x, y), size));
        return;
    }
    if (action == "help") {
        QString file =
            QDir(QCoreApplication::applicationDirPath()).filePath("docs/desktop/使用说明.txt");
        if (!QFileInfo::exists(file))
            file = QDir(QCoreApplication::applicationDirPath())
                       .filePath("../../docs/desktop/使用说明.txt");
        ShellFileOperations::openInExplorer(file);
    }
}
void DesktopController::editCommand(const QString &command) {
#ifdef Q_OS_WIN
    const QHash<QString, int> keys = {{"undo", 'Z'}, {"redo", 'Y'},  {"cut", 'X'},
                                      {"copy", 'C'}, {"paste", 'V'}, {"all", 'A'}};
    if (!keys.contains(command))
        return;
    const auto active = m_windows->activeWindow();
    const quintptr target = active.id;
    if (active.process == QCoreApplication::applicationPid()) {
        auto *window = QWidget::find(WId(target));
        if (!window || !window->isVisible() ||
            !window->property("desktopApplicationWindow").toBool())
            return;
        if (auto *modal = QApplication::activeModalWidget()) {
            auto *owner = modal;
            while (owner && owner != window)
                owner = owner->parentWidget();
            if (!owner)
                return;
            window = modal;
        }
        if (!window->isEnabled())
            return;
        QPointer<QWidget> focus = window->focusWidget();
        if (!focus || !focus->isVisible() || !focus->isEnabled())
            return;
        // Menus already retain the owning editor. Deliver within this process
        // without global keyboard injection or a foreground-activation race.
        focus->setFocus(Qt::ShortcutFocusReason);
        QKeyEvent press(QEvent::KeyPress, keys.value(command), Qt::ControlModifier);
        QCoreApplication::sendEvent(focus, &press);
        if (focus) {
            QKeyEvent release(QEvent::KeyRelease, keys.value(command), Qt::ControlModifier);
            QCoreApplication::sendEvent(focus, &release);
        }
        return;
    }
    // A local modal sheet must never forward edits to a previously active app.
    if (QApplication::activeModalWidget())
        return;
    DWORD targetProcess = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(target), &targetProcess);
    if (!targetProcess || targetProcess == GetCurrentProcessId() ||
        (active.process && active.process != targetProcess) || !m_windows->activate(target))
        return;
    QTimer::singleShot(50, this, [target, targetProcess, key = keys.value(command)] {
        DWORD currentProcess = 0;
        GetWindowThreadProcessId(reinterpret_cast<HWND>(target), &currentProcess);
        if (currentProcess != targetProcess ||
            GetForegroundWindow() != reinterpret_cast<HWND>(target))
            return;
        INPUT input[4]{};
        for (auto &i : input)
            i.type = INPUT_KEYBOARD;
        input[0].ki.wVk = VK_CONTROL;
        input[1].ki.wVk = WORD(key);
        input[2].ki.wVk = WORD(key);
        input[2].ki.dwFlags = KEYEVENTF_KEYUP;
        input[3].ki.wVk = VK_CONTROL;
        input[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, input, sizeof(INPUT));
    });
#else
    Q_UNUSED(command);
#endif
}
void DesktopController::power(const QString &command) {
#ifdef Q_OS_WIN
    if (command == "lock") {
        LockWorkStation();
        return;
    }
    const QHash<QString, QString> titles = {
        {"sleep", "睡眠"}, {"restart", "重新启动"}, {"shutdown", "关机"}, {"signout", "退出登录"}};
    if (!titles.contains(command))
        return;
    if (!MacMessageDialog::confirm(nullptr, titles.value(command),
            QStringLiteral("确定要%1吗？请先保存正在编辑的内容。").arg(titles.value(command)),
            titles.value(command), true))
        return;
    if (command == "sleep")
        SetSuspendState(FALSE, FALSE, FALSE);
    else if (command == "signout")
        ExitWindowsEx(EWX_LOGOFF, 0);
    else
        QProcess::startDetached("shutdown.exe", {command == "restart" ? "/r" : "/s", "/t", "0"});
#else
    Q_UNUSED(command);
#endif
}
bool DesktopController::eventFilter(QObject *object, QEvent *event) {
    if (m_desktopItems && m_desktopItems->isVisible() && !m_desktopLayoutPending &&
        (event->type() == QEvent::Move || event->type() == QEvent::Resize ||
         event->type() == QEvent::Show || event->type() == QEvent::Hide) &&
        dynamic_cast<DesktopWidget *>(object)) {
        m_desktopLayoutPending = true;
        QTimer::singleShot(0, this, [this] {
            m_desktopLayoutPending = false;
            if (m_desktopItems)
                m_desktopItems->refreshLayout();
        });
    }
    if (event->type() == QEvent::Show) {
        if (auto *area = qobject_cast<QScrollArea *>(object))
            DesktopScrollPolicy::configure(area);
        if (auto *widget = dynamic_cast<DesktopWidget *>(object)) {
            if (!widget->instanceId().startsWith("gallery-preview") && !m_widgetsPending) {
                m_widgetsPending = true;
                QTimer::singleShot(0, this, [this] {
                    m_widgetsPending = false;
                    applyWidgets();
                });
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress) {
        if (auto *bar = qobject_cast<QScrollBar *>(object)) {
            if (bar->property("desktopAbsoluteTrackClick").toBool()) {
                auto *mouse = static_cast<QMouseEvent *>(event);
                QStyleOptionSlider option;
                option.initFrom(bar);
                option.orientation = bar->orientation();
                option.minimum = bar->minimum();
                option.maximum = bar->maximum();
                option.sliderPosition = bar->sliderPosition();
                option.sliderValue = bar->value();
                option.pageStep = bar->pageStep();
                const auto control = bar->style()->hitTestComplexControl(
                    QStyle::CC_ScrollBar, &option, mouse->position().toPoint(), bar);
                if (control == QStyle::SC_ScrollBarAddPage ||
                    control == QStyle::SC_ScrollBarSubPage) {
                    const int extent =
                        bar->orientation() == Qt::Vertical ? bar->height() : bar->width();
                    const int point = bar->orientation() == Qt::Vertical ? mouse->position().y()
                                                                         : mouse->position().x();
                    bar->setValue(QStyle::sliderValueFromPosition(bar->minimum(), bar->maximum(),
                                                                  point, extent));
                    return true;
                }
            }
        }
    }
    return QObject::eventFilter(object, event);
}



