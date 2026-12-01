#include "visualaccessibility.h"
#include <QApplication>
#include <QEvent>
#include <QAccessibilityHints>
#include <QStyleHints>
#include <QPalette>
#include <QPointer>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif

VisualAccessibility *VisualAccessibility::instance() {
    static QPointer<VisualAccessibility> monitor;
    if (!monitor) monitor=new VisualAccessibility(qApp);
    return monitor;
}
VisualAccessibility::VisualAccessibility(QObject *parent) : QObject(parent) {
    qApp->installNativeEventFilter(this);
    connect(qApp->styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged,
            this, [this] {queueRefresh();});
    qApp->installEventFilter(this);
    refresh();
}
VisualAccessibility::~VisualAccessibility() {
    if (qApp) {
        qApp->removeNativeEventFilter(this);
        qApp->removeEventFilter(this);
    }
}
void VisualAccessibility::queueRefresh() {
    if (m_refreshQueued) return;
    m_refreshQueued=true;
    QTimer::singleShot(0,this,[this] {m_refreshQueued=false;refresh();});
}
bool VisualAccessibility::eventFilter(QObject *object, QEvent *event) {
    if (event->type()==QEvent::ApplicationPaletteChange) queueRefresh();
    return QObject::eventFilter(object,event);
}
bool VisualAccessibility::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *) {
#ifdef Q_OS_WIN
    if (message && (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG")) {
        const auto *native=static_cast<MSG *>(message);
        if (native->message==WM_SETTINGCHANGE || native->message==WM_THEMECHANGED
            || native->message==WM_DWMCOLORIZATIONCOLORCHANGED || native->message==WM_SYSCOLORCHANGE)
            queueRefresh();
    }
#else
    Q_UNUSED(message); Q_UNUSED(eventType);
#endif
    return false;
}
void VisualAccessibility::refresh() {
    State next;
    next.increasedContrast=qApp->styleHints()->accessibility()->contrastPreference()==Qt::ContrastPreference::HighContrast;
    const auto palette=qApp->palette();
    next.ink=palette.color(QPalette::WindowText);
    next.surface = palette.color(QPalette::Window);
#ifdef Q_OS_WIN
    HIGHCONTRASTW contrast{sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0))
        next.highContrastTheme=(contrast.dwFlags&HCF_HIGHCONTRASTON)!=0;
    BOOL animate=TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0)) next.reduceMotion=!animate;
    DWORD transparency = 1, size = sizeof(transparency);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                    L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparency, &size) == ERROR_SUCCESS)
        next.reduceTransparency = transparency == 0;
    if (next.highContrastTheme) {
        next.increasedContrast=true;
        next.reduceTransparency = true;
        const COLORREF surface = GetSysColor(COLOR_WINDOW);
        next.surface = QColor(GetRValue(surface), GetGValue(surface), GetBValue(surface));
        const COLORREF ink=GetSysColor(COLOR_WINDOWTEXT);
        next.ink=QColor(GetRValue(ink),GetGValue(ink),GetBValue(ink));
    }
#endif
    next.ink.setAlpha(255);
    if (next==m_state) return;
    m_state=next;emit changed();
}
