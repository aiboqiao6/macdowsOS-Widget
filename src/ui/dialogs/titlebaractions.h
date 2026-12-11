#pragma once

#include "shell/settings/shellpreferences.h"
#include "shell/windows/windowmotion.h"
#include <QWidget>

namespace MacUi {
inline void toggleTitleZoom(QWidget* window)
{
    if (window->isMaximized())
        window->showNormal();
    else if (!DesktopWindowMotion::maximize(window->winId()))
        window->showMaximized();
}

inline void minimizeTitleWindow(QWidget* window)
{
    DesktopWindowMotion::cancelMaximize(window->winId());
    window->showMinimized();
}

// Custom chrome must honor the same live choice as external native title bars.
// Fixed and modal dialogs retain the restrictions of their traffic-light buttons.
inline void applyTitleDoubleClick(QWidget* window, bool canMinimize, bool canZoom)
{
    const int behavior = ShellPreferences::instance()->value("shell/windows/titleDoubleClick").toInt();
    if (behavior == 1) {
        if (canMinimize) minimizeTitleWindow(window);
    } else if (behavior != 2 && canZoom) {
        toggleTitleZoom(window);
    }
}
}
