#include "shellicons.h"
#include "shell/settings/shellpreferences.h"
#include "shellappearance.h"
#include "shell/search/applicationcatalog.h"
#include "shell/notifications/notificationstore.h"
#include <algorithm>
#include <QCache>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
namespace {
QCache<quint64, QImage> images(16 * 1024);
QCache<quint64, QImage> dockTiles(16 * 1024);
QCache<quint64, QImage> dockFileIcons(4 * 1024);

QImage maskedDockIcon(const QImage &original, bool fileIcon) {
    auto &cache = fileIcon ? dockFileIcons : dockTiles;
    if (const auto *cached = cache.object(original.cacheKey()))
        return *cached;

    const auto source = original.convertToFormat(QImage::Format_ARGB32);
    int left = source.width(), top = source.height(), right = -1, bottom = -1;
    for (int y = 0; y < source.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            if (qAlpha(row[x]) < 16) continue;
            left = qMin(left, x);
            top = qMin(top, y);
            right = qMax(right, x);
            bottom = qMax(bottom, y);
        }
    }

    constexpr int pixels = 256;
    QImage tile(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    tile.fill(Qt::transparent);
    QPainter painter(&tile);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const qreal edge = 1;
    const QRectF face(edge, edge, pixels - 2 * edge, pixels - 2 * edge);
    QPainterPath mask;
    const qreal radius = face.width() * ShellAppearance::number("dock.fallbackCornerRatio");
    mask.addRoundedRect(face, radius, radius);
    QLinearGradient fill(0, 0, 0, pixels);
    fill.setColorAt(0, ShellAppearance::color("dock.fallbackTop", false));
    fill.setColorAt(1, ShellAppearance::color("dock.fallbackBottom", false));
    if (!fileIcon) painter.fillPath(mask, fill);

    const QRect bounds(QPoint(left, top), QPoint(right, bottom));
    if (!bounds.isEmpty()) {
        const bool opaqueArtwork = bounds.size() == source.size()
            && qAlpha(source.pixel(0, 0)) > 240 && qAlpha(source.pixel(source.width() - 1, 0)) > 240
            && qAlpha(source.pixel(0, source.height() - 1)) > 240
            && qAlpha(source.pixel(source.width() - 1, source.height() - 1)) > 240;
        const int extent = fileIcon || opaqueArtwork ? pixels
            : qRound(pixels * ShellAppearance::number("dock.fallbackArtworkRatio"));
        const auto aspect = !fileIcon && opaqueArtwork ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio;
        const QSize fitted = bounds.size().scaled(QSize(extent, extent), aspect);
        if (!fileIcon) painter.setClipPath(mask);
        painter.drawImage(QRectF((pixels - fitted.width()) / 2., (pixels - fitted.height()) / 2.,
                                 fitted.width(), fitted.height()), source, bounds);
    }
    painter.end();
    cache.insert(original.cacheKey(), new QImage(tile), int(tile.sizeInBytes() / 1024));
    return tile;
}
}
namespace ShellIcons {
void clear() { images.clear(); }

QImage dockTrashIcon(bool full) {
    static const QImage empty(QStringLiteral(":/dock/trash.png"));
    static const QImage filled(QStringLiteral(":/dock/trash-full.png"));
    const int style = ShellPreferences::instance()->value("shell/iconStyle").toInt();
    if (style == 1) {
        static const QImage darkEmpty(QStringLiteral(":/dock/trash-dark.png"));
        static const QImage darkFilled(QStringLiteral(":/dock/trash-full-dark.png"));
        return full ? darkFilled : darkEmpty;
    }
    if (style == 2 && full) {
        static const QImage clearFilled(QStringLiteral(":/dock/trash-full-clear.png"));
        return clearFilled;
    }
    if (style == 3 && full) {
        const QColor accent = ShellPreferences::instance()->accent();
        static const QImage background(QStringLiteral(":/dock/trash-tint-background.png"));
        static const QImage foreground(QStringLiteral(":/dock/trash-tint-foreground.png"));
        const quint64 key = background.cacheKey() ^ (quint64(accent.rgba()) << 13);
        if (const auto *cached = images.object(key))
            return *cached;

        // Dock's YCC matrices reduce to this transform for the grayscale trash asset.
        const auto channel = [](qreal light, qreal tint) {
            return qBound(0, qRound((light * (1 - tint) + tint) * 255), 255);
        };
        QImage result = background.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < result.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
            for (int x = 0; x < result.width(); ++x) {
                const QRgb pixel = row[x];
                const qreal light = 1.5 * qRed(pixel) / 255. - 1.;
                row[x] = qRgba(channel(light, accent.redF()), channel(light, accent.greenF()),
                              channel(light, accent.blueF()), qAlpha(pixel));
            }
        }
        result = result.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&result);
        painter.drawImage(QPoint(), foreground);
        painter.end();
        images.insert(key, new QImage(result), qMax(1, int(result.sizeInBytes() / 1024)));
        return result;
    }
    return full ? filled : empty;
}

QImage stageWindowIcon(const QString &executable, const QImage &icon) {
    const DesktopApplication application{executable, QFileInfo(executable).completeBaseName(), executable, {}, icon};
    return styled(dockIcon(application));
}

QImage dockIcon(const DesktopApplication &app) {
    if (app.id == QStringLiteral("builtin:trash"))
        return dockTrashIcon(false);
    static const QHash<QString, QString> assets = {
        {"builtin:finder", "finder"}, {"builtin:launchpad", "launchpad"},
        {"builtin:settings", "settings"},
        {"wechat", "wechat"}, {"weixin", "wechat"}, {"微信", "wechat"},
        {"claude", "claude"}, {"claude desktop", "claude"},
        {"telegram", "telegram"}, {"telegram desktop", "telegram"},
        {"code", "vscode"}, {"visual studio code", "vscode"},
        {"chrome", "chrome"}, {"google chrome", "chrome"},
        {"chatgpt", "chatgpt"}, {"windows app", "windows-app"},
        {"msrdc", "windows-app"}, {"mail", "mail"}, {"邮件", "mail"},
        {"safari", "safari"}, {"firefox", "firefox"}, {"mozilla firefox", "firefox"},
        {"discord", "discord"},
        {"obsidian", "obsidian"}, {"spotify", "spotify"}, {"steam", "steam"},
        {"whatsapp", "whatsapp"}, {"zoom", "zoom"}, {"zoom workplace", "zoom"},
        {"ghostty", "ghostty"}, {"kitty", "kitty"}
    };
    QString asset = assets.value(app.id.toCaseFolded());
    if (asset.isEmpty() && !app.folder)
        asset = assets.value(QFileInfo(app.target).completeBaseName().toCaseFolded());
    if (asset.isEmpty() && !app.folder)
        asset = assets.value(app.name.toCaseFolded());
    if (!asset.isEmpty()) {
        static QHash<QString, QImage> bundled;
        auto icon = bundled.constFind(asset);
        if (icon == bundled.cend()) {
            QImage artwork(":/dock/" + asset + ".png");
            bundled.insert(asset, artwork);
            icon = bundled.constFind(asset);
        }
        if (!icon.value().isNull()) return icon.value();
    }
    if (app.folder)
        return maskedDockIcon(app.icon.isNull() ? QImage(":/desktop/folder.png") : app.icon, true);
    const auto &source = ApplicationCatalog::isApplicationPlaceholder(app.nativeIcon) ? app.icon : app.nativeIcon;
    return maskedDockIcon(ApplicationCatalog::isApplicationPlaceholder(source)
                              ? ApplicationCatalog::applicationPlaceholder() : source, false);
}

QImage notificationIcon(const DesktopNotification &notice, const ApplicationCatalog *catalog) {
    if (!notice.system)
        return styled(dockIcon({QStringLiteral("builtin:finder")}));
    DesktopApplication source{notice.appId, notice.app, {}, {}, notice.icon};
    if (catalog && !notice.appId.isEmpty()) {
        const auto matchesId = [&notice](const DesktopApplication &app) {
            const QString prefix = QStringLiteral("shell:AppsFolder\\");
            const auto matches = [&](const QString &identity) {
                const auto id = identity.startsWith(prefix, Qt::CaseInsensitive)
                    ? QStringView(identity).mid(prefix.size()) : QStringView(identity);
                return id.compare(notice.appId, Qt::CaseInsensitive) == 0;
            };
            return matches(app.userModelId) || matches(app.id) || matches(app.target);
        };
        const auto &applications = catalog->applications();
        const auto app = std::find_if(applications.cbegin(), applications.cend(), matchesId);
        if (app != applications.cend() && (!ApplicationCatalog::isApplicationPlaceholder(app->nativeIcon)
            || !ApplicationCatalog::isApplicationPlaceholder(app->icon)))
            source = *app;
    }
    return styled(dockIcon(source));
}

QImage styled(const QImage &original, bool folder) {
    if (original.isNull())
        return original;
    auto *prefs = ShellPreferences::instance();
    const int style = prefs->value("shell/iconStyle").toInt();
    const int folderColor = folder ? prefs->value("shell/folderColor").toInt() : 0;
    if (style == 0 && folderColor == 0)
        return original;
    const QStringList colors = {"#0a84ff", "#0a84ff", "#af52de", "#ff4fa3", "#ff453a",
                                "#ff9f0a", "#ffd60a", "#30d158", "#8e8e93"};
    const QColor accent =
        folderColor ? QColor(colors.value(folderColor, colors[0])) : prefs->accent();
    const quint64 key = original.cacheKey() ^ (quint64(style + 1) << 57) ^
                        (quint64(accent.rgba()) << 13) ^ (quint64(folderColor) << 4);
    if (const auto *cached = images.object(key))
        return *cached;
    QImage result = original.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < result.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const QRgb pixel = row[x];
            if (!qAlpha(pixel))
                continue;
            const qreal luminance =
                (qRed(pixel) * .2126 + qGreen(pixel) * .7152 + qBlue(pixel) * .0722) / 255.;
            int r = qRed(pixel), g = qGreen(pixel), b = qBlue(pixel), a = qAlpha(pixel);
            if (style == 1) {
                const qreal factor = .45 + .30 * luminance;
                r = qRound(r * factor);
                g = qRound(g * factor);
                b = qRound(b * factor);
            }
            if (style == 2) {
                r = g = b = qRound(145 + 95 * luminance);
                a = qRound(a * .76);
            }
            if (style == 3 || folderColor) {
                const qreal light = .24 + .76 * luminance;
                r = qRound(light * (70 + accent.red() * .72));
                g = qRound(light * (70 + accent.green() * .72));
                b = qRound(light * (70 + accent.blue() * .72));
            }
            row[x] = qRgba(qBound(0, r, 255), qBound(0, g, 255), qBound(0, b, 255), a);
        }
    }
    result = result.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    result.setDevicePixelRatio(original.devicePixelRatio());
    images.insert(key, new QImage(result), qMax(1, int(result.sizeInBytes() / 1024)));
    return result;
}
} // namespace ShellIcons
