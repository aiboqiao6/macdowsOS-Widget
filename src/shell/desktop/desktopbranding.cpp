#include "desktopbranding.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace DesktopBranding {
bool copyConfiguration(const QString &previous, const QString &current, QString *error) {
    if (QDir::cleanPath(previous) == QDir::cleanPath(current) || !QDir(previous).exists())
        return true;
    QDirIterator it(previous, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString source = it.next();
        const QString relative = QDir(previous).relativeFilePath(source);
        // Settings and user definitions only; do not migrate transient logs or web
        // profiles.
        if (relative.startsWith("logs/") || relative.startsWith("WebView2/"))
            continue;
        const QString target = QDir(current).filePath(relative);
        if (QFileInfo::exists(target))
            continue;
        QFile input(source);
        if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !input.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("无法读取旧配置：%1").arg(source);
            return false;
        }
        QSaveFile output(target);
        if (!output.open(QIODevice::WriteOnly)) {
            if (error)
                *error = output.errorString();
            return false;
        }
        while (!input.atEnd()) {
            const QByteArray data = input.read(65536);
            if (data.isEmpty() && input.error() != QFile::NoError) {
                if (error)
                    *error = input.errorString();
                return false;
            }
            if (output.write(data) != data.size()) {
                if (error)
                    *error = output.errorString();
                return false;
            }
        }
        if (!output.commit()) {
            if (error)
                *error = output.errorString();
            return false;
        }
    }
    return true;
}
bool initialize(QString *error) {
    QCoreApplication::setOrganizationName(QStringLiteral("macdowsOS"));
    QCoreApplication::setApplicationName(QStringLiteral("macdowsOS Widget"));
    const QString previous = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QCoreApplication::setApplicationName(QStringLiteral("macdowsOS Desktop"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("macdowsOS Desktop"));
    const QString current = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!copyConfiguration(previous, current, error))
        return false;
#ifdef Q_OS_WIN
    QSettings legacy(QSettings::NativeFormat, QSettings::UserScope, "macdowsOS",
                     "macdowsOS Widget");
    QSettings migrated;
    for (const QString &key : legacy.allKeys())
        if (!migrated.contains(key))
            migrated.setValue(key, legacy.value(key));
    migrated.sync();
    QSettings run(QStringLiteral("HKEY_CURRENT_"
                                 "USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    if (run.contains("macdowsOS Widget") || run.contains("macdowsOSBattery")) {
        run.setValue("macdowsOS Desktop", QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(
                                              QCoreApplication::applicationFilePath())));
        run.sync();
        if (run.status() == QSettings::NoError) {
            run.remove("macdowsOS Widget");
            run.remove("macdowsOSBattery");
            run.sync();
        }
    }
#endif
    return true;
}
} // namespace DesktopBranding
