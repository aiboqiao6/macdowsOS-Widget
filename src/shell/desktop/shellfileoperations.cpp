#include "shellfileoperations.h"
#include <QDesktopServices>
#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QStorageInfo>
#include <QUrl>
#include <QUrlQuery>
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
bool ShellFileOperations::openInExplorer(const QString& path, bool select) {
    const QUrl url(path);
    const QString target = url.isLocalFile() ? url.toLocalFile() : path;
    if (target.contains(QChar::Null) || (select && target.isEmpty()))
        return false;

    const bool shellLocation = target.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive)
        || target.startsWith(QStringLiteral("::{"));
    const QFileInfo info(target);
    if (!target.isEmpty() && !shellLocation && !info.exists())
        return false;
    if (!target.isEmpty() && !shellLocation && (select || info.isFile())) {
        Apartment apartment;
        if (!apartment.valid())
            return false;
        const auto native = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
        PIDLIST_ABSOLUTE item = nullptr;
        if (FAILED(SHParseDisplayName(native.c_str(), nullptr, &item, 0, nullptr)))
            return false;
        const HRESULT opened = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        CoTaskMemFree(item);
        return SUCCEEDED(opened);
    }

    wchar_t windowsPath[MAX_PATH];
    const auto length = GetWindowsDirectoryW(windowsPath, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return false;
    const QString explorer = QDir(QString::fromWCharArray(windowsPath, int(length)))
        .filePath(QStringLiteral("explorer.exe"));
    QStringList arguments;
    if (!target.isEmpty())
        arguments.append(shellLocation ? target : QDir::toNativeSeparators(info.absoluteFilePath()));
    return QProcess::startDetached(explorer, arguments);
}

bool ShellFileOperations::searchInExplorer(const QString& query, const QString& folder) {
    if (query.trimmed().isEmpty() || (!folder.isEmpty() && !QFileInfo(folder).isDir()))
        return false;
    QUrl url(QStringLiteral("search-ms:"));
    QUrlQuery arguments;
    arguments.addQueryItem(QStringLiteral("query"), query);
    if (!folder.isEmpty())
        arguments.addQueryItem(QStringLiteral("crumb"), QStringLiteral("location:")
                               + QDir::toNativeSeparators(QFileInfo(folder).absoluteFilePath()));
    url.setQuery(arguments);
    return QDesktopServices::openUrl(url);
}

bool ShellFileOperations::emptyRecycleBin(WId owner) {
    const HRESULT result = SHEmptyRecycleBinW(reinterpret_cast<HWND>(owner), nullptr, 0);
    return SUCCEEDED(result) || result == HRESULT_FROM_WIN32(ERROR_CANCELLED);
}

ShellFileOperations::TransferResult ShellFileOperations::transfer(
    const QStringList& paths, const QString& destination, Qt::DropAction action, WId owner)
{
    if (paths.isEmpty() || !QFileInfo(destination).isDir()
        || (action != Qt::CopyAction && action != Qt::MoveAction))
        return {false, false, QStringLiteral("无效的文件拖放请求。")};

    Apartment apartment;
    ComPtr<IFileOperation> operation;
    ComPtr<IShellItem> folder;
    const auto target = QDir::toNativeSeparators(QFileInfo(destination).absoluteFilePath()).toStdWString();
    if (!apartment.valid()
        || FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation)))
        || FAILED(operation->SetOwnerWindow(reinterpret_cast<HWND>(owner)))
        || FAILED(operation->SetOperationFlags(FOF_ALLOWUNDO | FOFX_ADDUNDORECORD | FOFX_EARLYFAILURE))
        || FAILED(SHCreateItemFromParsingName(target.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        return {false, false, QStringLiteral("无法开始 Windows 文件操作。")};

    for (const auto& path : paths) {
        ComPtr<IShellItem> source;
        const auto native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
        if (path.isEmpty() || FAILED(SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&source))))
            return {false, false, QStringLiteral("无法找到文件：%1").arg(path)};
        const HRESULT queued = action == Qt::CopyAction
            ? operation->CopyItem(source.Get(), folder.Get(), nullptr, nullptr)
            : operation->MoveItem(source.Get(), folder.Get(), nullptr, nullptr);
        if (FAILED(queued))
            return {false, false, QStringLiteral("无法处理文件：%1").arg(path)};
    }
    const HRESULT performed = operation->PerformOperations();
    BOOL aborted = FALSE;
    if (performed == HRESULT_FROM_WIN32(ERROR_CANCELLED)
        || (SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && aborted))
        return {};
    if (FAILED(performed))
        return {false, false, QStringLiteral("Windows 文件操作未能完成。")};
    return {true, false, {}};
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
