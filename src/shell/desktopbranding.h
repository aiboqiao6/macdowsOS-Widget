#pragma once
#include <QString>
namespace DesktopBranding {
// Must run after QApplication construction, before any settings or diagnostics.
bool initialize(QString *error = nullptr);
bool copyConfiguration(const QString &previous, const QString &current, QString *error = nullptr);
} // namespace DesktopBranding
