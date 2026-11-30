#pragma once
#include <QString>
namespace StartupRegistration {
bool enabled();
bool configure(bool enabled, const QString &executable, QString *error = nullptr);
bool migrateLegacy(const QString &executable, QString *error = nullptr);
}
