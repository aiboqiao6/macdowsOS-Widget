#include "shellfileoperations.h"
#include "applicationcatalog.h"
#include <QDir>
#include <QDropEvent>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QStorageInfo>
#include <QUrl>
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
namespace {
struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool valid() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};
QImage bitmapImage(HBITMAP bitmap, bool requireAlpha) {
    BITMAP info{};
    if (!bitmap || !GetObject(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0)
        return {};
    QImage result(info.bmWidth, info.bmHeight, QImage::Format_ARGB32);
    if (result.isNull()) return {};
    BITMAPINFO description{};
    description.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    description.bmiHeader.biWidth = info.bmWidth;
    description.bmiHeader.biHeight = -info.bmHeight;
    description.bmiHeader.biPlanes = 1;
    description.bmiHeader.biBitCount = 32;
    description.bmiHeader.biCompression = BI_RGB;
    HDC device = GetDC(nullptr);
    const bool read = device && GetDIBits(device, bitmap, 0, UINT(info.bmHeight), result.bits(),
                                         &description, DIB_RGB_COLORS);
    if (device) ReleaseDC(nullptr, device);
    if (!read) return {};
    bool alpha = false;
    for (int y = 0; y < result.height() && !alpha; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(result.constScanLine(y));
        for (int x = 0; x < result.width(); ++x) if (qAlpha(row[x])) { alpha = true; break; }
    }
    if (!alpha && requireAlpha)
        return {};
    if (!alpha) {
        for (int y = 0; y < result.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(result.scanLine(y));
            for (int x = 0; x < result.width(); ++x) row[x] |= 0xff000000;
        }
    }
    // Shell bitmaps carrying alpha already contain premultiplied RGB values.
    return result.reinterpretAsFormat(QImage::Format_ARGB32_Premultiplied) ? result : QImage{};
}
}
ShellFileOperations::TransferResult ShellFileOperations::transfer(
    const QStringList &paths, const QString &destination, Qt::DropAction action, WId owner)
{
    TransferResult result;
    const QString executable = ApplicationCatalog::filesExecutable();
    if (executable.isEmpty()) {
        result.error = QStringLiteral("找不到 macdowsOS Files。");
        return result;
    }
    const QByteArray request = QJsonDocument(QJsonObject{
        {QStringLiteral("destination"), destination},
        {QStringLiteral("action"), action == Qt::MoveAction ? QStringLiteral("move") : QStringLiteral("copy")},
        {QStringLiteral("paths"), QJsonArray::fromStringList(paths)}
    }).toJson(QJsonDocument::Compact);
    if ((action != Qt::MoveAction && action != Qt::CopyAction) || request.size() > 8 * 1024 * 1024) {
        result.error = QStringLiteral("无效的文件拖放请求。");
        return result;
    }
    QProcess child;
    QEventLoop waiting;
    QObject::connect(&child, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), &waiting, &QEventLoop::quit);
    child.start(executable, {QStringLiteral("--transfer"), QStringLiteral("--owner-hwnd"),
                             QStringLiteral("0x%1").arg(owner, 0, 16)});
    if (!child.waitForStarted(5000)) {
        result.error = QStringLiteral("无法启动 macdowsOS Files。");
        return result;
    }
    AllowSetForegroundWindow(DWORD(child.processId()));
    child.write(request);
    child.closeWriteChannel();
    if (child.state() != QProcess::NotRunning)
        waiting.exec(QEventLoop::ExcludeUserInputEvents);

    const auto reply = QJsonDocument::fromJson(child.readAllStandardOutput()).object();
    if (child.state() != QProcess::NotRunning || child.exitStatus() != QProcess::NormalExit
        || child.exitCode() != 0 || !reply.value(QStringLiteral("completed")).isBool()
        || !reply.value(QStringLiteral("skipped")).isBool()) {
        result.error = QStringLiteral("macdowsOS Files 未返回有效的文件操作结果。");
        return result;
    }
    result.completed = reply.value(QStringLiteral("completed")).toBool();
    result.skipped = reply.value(QStringLiteral("skipped")).toBool();
    result.error = reply.value(QStringLiteral("error")).toString();
    return result;
}

std::optional<qint64> ShellFileOperations::recycleBinCount() {
    SHQUERYRBINFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(SHQueryRecycleBinW(nullptr, &info)))
        return std::nullopt;
    return info.i64NumItems;
}

QImage ShellFileOperations::fileImage(const QString& path, int pixels, bool thumbnail) {
    if (pixels < 1 || pixels > 1024) return {};
    Apartment apartment;
    if (!apartment.valid()) return {};
    ComPtr<IShellItemImageFactory> factory;
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    QImage result;
    const QFileInfo file(path);
    const QString suffix = file.suffix().toCaseFolded();
    const bool useThumbnail = thumbnail && !file.isDir() && suffix != "lnk"
        && suffix != "url" && suffix != "exe" && suffix != "ico";
    if (SUCCEEDED(SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&factory)))) {
        const auto readBitmap = [&](SIIGBF flags, bool requireAlpha) {
            HBITMAP bitmap = nullptr;
            const HRESULT status = factory->GetImage(SIZE{pixels, pixels}, flags, &bitmap);
            QImage image = SUCCEEDED(status) ? bitmapImage(bitmap, requireAlpha) : QImage{};
            if (bitmap)
                DeleteObject(bitmap);
            return image;
        };
        if (useThumbnail)
            result = readBitmap(SIIGBF(SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK), false);
        const auto iconFlags = SIIGBF(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK);
        if (result.isNull() && suffix != "lnk" && suffix != "url")
            result = readBitmap(iconFlags, true);
        // Icon handles retain the mask and shortcut overlay when the bitmap cannot supply them.
        if (result.isNull()) {
            PIDLIST_ABSOLUTE item = nullptr;
            if (SUCCEEDED(SHParseDisplayName(native.c_str(), nullptr, &item, 0, nullptr))) {
                SHFILEINFOW icon{};
                if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(item), 0, &icon, sizeof(icon),
                                   SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON | SHGFI_ADDOVERLAYS)) {
                    result = QImage::fromHICON(icon.hIcon);
                    DestroyIcon(icon.hIcon);
                }
                CoTaskMemFree(item);
            }
        }
        if (result.isNull())
            result = readBitmap(iconFlags, true);
    }
    if (!result.isNull() && (result.width() > pixels || result.height() > pixels))
        result = result.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return result;
}

QImage ShellFileOperations::fallbackImage(bool directory) {
    static const QImage folder(QStringLiteral(":/desktop/folder.png"));
    static const QImage document = [] {
        QImage image(96, 96, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath sheet;
        sheet.moveTo(22, 10);
        sheet.lineTo(59, 10);
        sheet.lineTo(76, 28);
        sheet.lineTo(76, 84);
        sheet.quadTo(76, 89, 71, 89);
        sheet.lineTo(25, 89);
        sheet.quadTo(20, 89, 20, 84);
        sheet.lineTo(20, 15);
        sheet.quadTo(20, 10, 22, 10);
        painter.fillPath(sheet, QColor(240, 243, 250));
        painter.setPen(QPen(QColor(133, 149, 172), 2));
        painter.drawPath(sheet);
        painter.drawLine(QPoint(59, 11), QPoint(59, 27));
        painter.drawLine(QPoint(59, 27), QPoint(75, 27));
        for (int y : {43, 54, 65})
            painter.drawLine(QPoint(33, y), QPoint(63, y));
        painter.end();
        return image;
    }();
    return directory ? folder : document;
}

bool ShellFileOperations::validDropSources(const QMimeData* mime) {
    if (!mime||!mime->hasUrls()||mime->urls().isEmpty()||mime->urls().size()>4096) return false;
    for (const auto& url:mime->urls()) if (!url.isLocalFile()||url.toLocalFile().contains(QChar::Null)) return false;
    return true;
}
static Qt::DropAction preferredTransferAction(const QStringList& paths,const QString& destination) {
    if (paths.isEmpty()) return Qt::CopyAction;
    const QStorageInfo target(destination);
    if (!target.isValid()||!target.isReady()) return Qt::CopyAction;
    for (const auto& path:paths) {
        const QStorageInfo source(QFileInfo(path).absolutePath());
        if (!source.isValid()||!source.isReady()||source.rootPath().compare(target.rootPath(),Qt::CaseInsensitive)!=0) return Qt::CopyAction;
    }
    return Qt::MoveAction;
}
Qt::DropAction ShellFileOperations::dropAction(const QDropEvent* event,const QString& destination) {
    if (!event||!validDropSources(event->mimeData())||event->modifiers().testFlag(Qt::AltModifier)) return Qt::IgnoreAction;
    const bool explicitAction=event->modifiers().testFlag(Qt::ControlModifier)||event->modifiers().testFlag(Qt::ShiftModifier);
    QStringList paths; for (const auto& url:event->mimeData()->urls()) paths.append(url.toLocalFile());
    Qt::DropAction action=event->modifiers().testFlag(Qt::ControlModifier)?Qt::CopyAction
        :event->modifiers().testFlag(Qt::ShiftModifier)?Qt::MoveAction:preferredTransferAction(paths,destination);
    if (event->possibleActions().testFlag(action)) return action;
    if (!explicitAction) {
        if (event->possibleActions().testFlag(Qt::CopyAction)) return Qt::CopyAction;
        if (event->possibleActions().testFlag(Qt::MoveAction)) return Qt::MoveAction;
    }
    return Qt::IgnoreAction;
}
