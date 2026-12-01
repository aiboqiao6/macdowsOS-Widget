#include "shellicons.h"
#include "shellpreferences.h"
#include "shellappearance.h"
#include "applicationcatalog.h"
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

QImage dockIcon(const DesktopApplication &app) {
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
            if (asset == "finder" && !artwork.isNull()) {
                // Finder's source still has the menu icon's inset; Dock artwork
                // uses the full tile. Keep a pixel around its antialiased edges.
                artwork = artwork.copy(23, 24, 210, 210).scaled(256, 256,
                    Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            bundled.insert(asset, artwork);
            icon = bundled.constFind(asset);
        }
        if (!icon.value().isNull()) return icon.value();
    }
    const auto &source = app.nativeIcon.isNull() ? app.icon : app.nativeIcon;
    static const QImage generic(":/desktop/application.png");
    return maskedDockIcon(source.isNull() ? generic : source, app.folder);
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
