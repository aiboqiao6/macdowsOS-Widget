#pragma once

#include "shell/shellpreferences.h"
#include <QWidget>

namespace MacUi {
// Custom chrome must honor the same live choice as external native title bars.
// Fixed and modal dialogs retain the restrictions of their traffic-light buttons.
inline void applyTitleDoubleClick(QWidget* window, bool canMinimize, bool canZoom)
{
    const int behavior = ShellPreferences::instance()->value("shell/windows/titleDoubleClick").toInt();
    if (behavior == 1) {
        if (canMinimize) window->showMinimized();
    } else if (behavior != 2 && canZoom) {
        window->isMaximized() ? window->showNormal() : window->showMaximized();
    }
}
}
