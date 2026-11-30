#include "NativeShell.h"
#include "FileLocations.h"
#include "FileFilterModel.h"
#include "WidgetGlass.h"
#include "ui/liquidglassmenu.h"
#include "ui/macfiledialog.h"
#include "shell/shellappearance.h"
#include "shell/shellpreferences.h"
#include "shell/shellfileoperations.h"
#include "rendering/nativewindows.h"

#include <QCoreApplication>
#include <QSet>
#include <QClipboard>
#include <QDir>
#include <QDrag>
#include <QMap>
#include <QMimeData>
#include <QFile>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>
#include <QPlatformSurfaceEvent>
#include <QSettings>
#include <QStorageInfo>
#include <QQmlEngine>
#include <QTimer>
#include <QScopeGuard>
#include <QUrl>
#include <QAction>
#include <QApplication>
#include <QFontMetrics>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QRegularExpression>
#include <QStyle>

#include <Windows.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <functional>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
struct FinderTransfer {
    QString sourceKey;
    QString destinationKey;
    QVariantMap placeholder;
    int percent = 0;
    bool stopped = false;
};

// Finder backends and progress notifications are confined to the GUI thread.
QList<FinderTransfer *> activeFinderTransfers;
QSet<NativeShell *> finderBackends;

void notifyTransferProgress(bool itemsChanged)
{
    for (auto *backend : finderBackends) {
        QMetaObject::invokeMethod(backend, &NativeShell::transferProgressChanged, Qt::QueuedConnection);
        if (itemsChanged)
            QMetaObject::invokeMethod(backend, &NativeShell::transferPlaceholdersChanged, Qt::QueuedConnection);
    }
}

struct PidlDeleter {
    using pointer = PIDLIST_ABSOLUTE;
    void operator()(pointer value) const { CoTaskMemFree(value); }
};
struct MenuDeleter { void operator()(HMENU__ *value) const { DestroyMenu(value); } };
using Pidl = std::unique_ptr<ITEMIDLIST, PidlDeleter>;
using Menu = std::unique_ptr<HMENU__, MenuDeleter>;

// The optional Windows compositor entry point supports Acrylic on Qt's
// frameless HWND without adding a native caption underneath translucent pixels.
// Resolve it at runtime; unsupported systems keep the opaque QML sidebar.
struct AccentPolicy { int state; int flags; DWORD color; int animation; };
struct CompositionAttributeData { int attribute; void *data; SIZE_T size; };
bool setAcrylic(HWND hwnd, bool enabled)
{
    using SetComposition = BOOL(WINAPI *)(HWND, CompositionAttributeData *);
    static const auto setComposition = reinterpret_cast<SetComposition>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!setComposition) return false;
    // ACCENT_ENABLE_ACRYLICBLURBEHIND / ACCENT_DISABLED; color is AABBGGRR.
    AccentPolicy policy = {enabled ? 4 : 0, 2, 0x991c1c1c, 0};
    CompositionAttributeData data = {19, &policy, sizeof(policy)};
    return setComposition(hwnd, &data) != FALSE;
}

bool transparencyEnabled()
{
    QSettings settings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"), QSettings::NativeFormat);
    return settings.value(QStringLiteral("EnableTransparency"), true).toBool();
}

// Region-clipped windows lose DWM shadows. A transparent, input-pass-through
// companion supplies the Windows shadow without painting a second outline.
class ShadowWindow final : public QQuickWindow {
public:
    ShadowWindow()
    {
        setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        setColor(Qt::transparent);
    }
    void configure()
    {
        const HWND hwnd = reinterpret_cast<HWND>(winId());
        SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_THICKFRAME);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~WS_EX_LAYERED);
        const DWMNCRENDERINGPOLICY policy = DWMNCRP_ENABLED;
        DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
        const COLORREF border = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
        const MARGINS margins = {-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd, &margins);
        const HRGN empty = CreateRectRgn(0, 0, 0, 0);
        DWM_BLURBEHIND alpha = {};
        alpha.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        alpha.fEnable = TRUE;
        alpha.hRgnBlur = empty;
        DwmEnableBlurBehindWindow(hwnd, &alpha);
        DeleteObject(empty);
    }
protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override
    {
        if (static_cast<MSG *>(message)->message == WM_NCCALCSIZE) { *result = 0; return true; }
        return QQuickWindow::nativeEvent(type, message, result);
    }
};

QImage menuBitmap(HBITMAP bitmap)
{
    if (reinterpret_cast<quintptr>(bitmap) <= 11 || bitmap == HBMMENU_CALLBACK) return {};
    BITMAP info = {};
    if (!GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0) return {};
    QImage result(info.bmWidth, info.bmHeight, QImage::Format_ARGB32);
    BITMAPINFO dib = {};
    dib.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    dib.bmiHeader.biWidth = info.bmWidth;
    dib.bmiHeader.biHeight = -info.bmHeight;
    dib.bmiHeader.biPlanes = 1;
    dib.bmiHeader.biBitCount = 32;
    dib.bmiHeader.biCompression = BI_RGB;
    const HDC dc = GetDC(nullptr);
    const bool copied = GetDIBits(dc, bitmap, 0, info.bmHeight, result.bits(), &dib, DIB_RGB_COLORS) != 0;
    ReleaseDC(nullptr, dc);
    if (!copied) return {};
    bool alpha = false;
    for (int y = 0; y < result.height(); ++y)
        for (int x = 0; x < result.width(); ++x) alpha |= qAlpha(result.pixel(x, y)) != 0;
    if (!alpha) result = result.convertToFormat(QImage::Format_RGB32);
    return result;
}

QString menuText(const std::wstring &value)
{
    QString text = QString::fromWCharArray(value.c_str());
    // Preserve mnemonic markers for Qt's keyboard handling, but omit the extra
    // Windows "(&X)" suffix from the visible label using Qt's ampersand syntax.
    const QRegularExpression suffix(QStringLiteral("\\(&([^&])\\)"));
    const auto match = suffix.match(text);
    if (match.hasMatch()) {
        const QString key = match.captured(1);
        text.remove(match.capturedStart(), match.capturedLength());
        const int index = text.indexOf(key, 0, Qt::CaseInsensitive);
        if (index >= 0) text.insert(index, '&');
        else text += QStringLiteral(" (&") + key + ')';
    }
    return text;
}

QString localPath(const QString &value)
{
    const QUrl url(value);
    return QDir::toNativeSeparators(url.isLocalFile() ? url.toLocalFile() : value);
}

class FileOperationResultSink final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink>
{
public:
    QString itemUrl;
    HRESULT itemResult = E_PENDING;
    IFACEMETHODIMP StartOperations() override { return S_OK; }
    IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT result, IShellItem* renamed) override {
        return recordResult(result, renamed);
    }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreDeleteItem(DWORD, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT result, IShellItem* created) override {
        return recordResult(result, created);
    }
    IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }

private:
    HRESULT recordResult(HRESULT result, IShellItem *item) {
        itemResult = result;
        PWSTR path = nullptr;
        if (SUCCEEDED(result) && item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            itemUrl = QUrl::fromLocalFile(QString::fromWCharArray(path)).toString();
            CoTaskMemFree(path);
        }
        return S_OK;
    }
};

constexpr DWORD finderFileOperationFlags = FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE
                                         | FOF_ALLOWUNDO | FOFX_ADDUNDORECORD;

bool multipleParents(const QStringList &paths)
{
    if (paths.isEmpty()) return false;
    const auto parent = QFileInfo(paths.first()).absolutePath();
    for (const auto &path : paths)
        if (QFileInfo(path).absolutePath().compare(parent, Qt::CaseInsensitive) != 0) return true;
    return false;
}

UINT shellVerb(IContextMenu *context, HMENU menu, const QString &verb)
{
    if (!context || !menu) return 0;
    for (int row = 0; row < GetMenuItemCount(menu); ++row) {
        MENUITEMINFOW item = {};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE;
        if (!GetMenuItemInfoW(menu, row, TRUE, &item) || (item.fType & MFT_SEPARATOR)
            || (item.fState & (MFS_DISABLED | MFS_GRAYED)) || item.wID < 1 || item.wID >= 0x7fff) continue;
        char canonical[256] = {};
        if (SUCCEEDED(context->GetCommandString(item.wID - 1, GCS_VERBA, nullptr, canonical, sizeof(canonical)))
            && QString::fromLatin1(canonical).compare(verb, Qt::CaseInsensitive) == 0) return item.wID;
    }
    return 0;
}

ComPtr<IContextMenu> shellMenu(HWND owner, const QStringList& paths, bool background)
{
    std::vector<Pidl> pidls;
    std::vector<PCUITEMID_CHILD> children;
    ComPtr<IShellFolder> folder;
    Pidl commonParent;
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE rawPidl = nullptr;
        const auto native = path.toStdWString();
        if (FAILED(SHParseDisplayName(native.c_str(), nullptr, &rawPidl, 0, nullptr))) return {};
        Pidl pidl(rawPidl);
        if (background) {
            ComPtr<IContextMenu> context;
            if (SUCCEEDED(SHBindToObject(nullptr, pidl.get(), nullptr, IID_PPV_ARGS(&folder))))
                folder->CreateViewObject(owner, IID_PPV_ARGS(&context));
            return context;
        }
        ComPtr<IShellFolder> itemParent;
        PCUITEMID_CHILD child = nullptr;
        if (FAILED(SHBindToParent(pidl.get(), IID_PPV_ARGS(&itemParent), &child))) return {};
        Pidl parent(ILCloneFull(pidl.get()));
        if (!parent || !ILRemoveLastID(parent.get())) return {};
        if (commonParent && !ILIsEqual(commonParent.get(), parent.get())) return {};
        if (!commonParent) {
            commonParent = std::move(parent);
            folder = itemParent;
        }
        children.push_back(child);
        pidls.push_back(std::move(pidl)); // Child pointers stay valid through GetUIObjectOf.
    }
    ComPtr<IContextMenu> context;
    if (folder && !children.empty())
        folder->GetUIObjectOf(owner, UINT(children.size()), children.data(), IID_IContextMenu,
            nullptr, reinterpret_cast<void**>(context.GetAddressOf()));
    return context;
}

QString recycleItemKey(PCUIDLIST_RELATIVE child)
{
    if (!child || ILIsEmpty(child))
        return {};
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(child), ILGetSize(child)).toHex());
}

struct RecycleBinItems {
    Pidl root;
    ComPtr<IShellFolder> folder;
    ComPtr<IEnumIDList> items;

    HRESULT open()
    {
        PIDLIST_ABSOLUTE id = nullptr;
        HRESULT result = SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &id);
        root.reset(id);
        if (FAILED(result))
            return result;
        result = SHBindToObject(nullptr, id, nullptr, IID_PPV_ARGS(&folder));
        if (FAILED(result))
            return result;
        return folder->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, &items);
    }
};

QVariantMap readRecycleBin()
{
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(result))
        return {{QStringLiteral("failed"), true}};
    const auto apartment = qScopeGuard([] { CoUninitialize(); });
    RecycleBinItems bin;
    result = bin.open();
    QVariantList rows;
    if (SUCCEEDED(result) && bin.items) {
        for (;;) {
            PITEMID_CHILD id = nullptr;
            result = bin.items->Next(1, &id, nullptr);
            Pidl child(id);
            if (result != S_OK)
                break;

            ComPtr<IShellItem> item;
            const QString key = recycleItemKey(id);
            if (key.isEmpty() || FAILED(SHCreateItemWithParent(bin.root.get(), bin.folder.Get(), id, IID_PPV_ARGS(&item))))
                continue;
            PWSTR label = nullptr;
            item->GetDisplayName(SIGDN_NORMALDISPLAY, &label);
            const QString name = label ? QString::fromWCharArray(label) : QString{};
            CoTaskMemFree(label);
            if (name.isEmpty())
                continue;
            SFGAOF attributes = 0;
            item->GetAttributes(SFGAO_FOLDER, &attributes);
            rows.append(QVariantMap{{QStringLiteral("key"), key}, {QStringLiteral("name"), name},
                                    {QStringLiteral("folder"), bool(attributes & SFGAO_FOLDER)}});
        }
        std::stable_sort(rows.begin(), rows.end(), [](const QVariant &left, const QVariant &right) {
            return QString::localeAwareCompare(left.toMap().value(QStringLiteral("name")).toString(),
                                              right.toMap().value(QStringLiteral("name")).toString()) < 0;
        });
    }
    return {{QStringLiteral("rows"), rows}, {QStringLiteral("failed"), FAILED(result)}};
}

ComPtr<IContextMenu> recycleBinMenu(HWND owner, const QStringList &keys)
{
    RecycleBinItems bin;
    if (FAILED(bin.open()) || !bin.items)
        return {};
    QSet<QString> remaining(keys.cbegin(), keys.cend());
    std::vector<Pidl> selected;
    std::vector<PCUITEMID_CHILD> ids;
    while (!remaining.isEmpty()) {
        PITEMID_CHILD id = nullptr;
        const HRESULT result = bin.items->Next(1, &id, nullptr);
        Pidl child(id);
        if (result != S_OK)
            return {};
        if (!remaining.remove(recycleItemKey(id)))
            continue;
        ids.push_back(id);
        selected.push_back(std::move(child));
    }
    ComPtr<IContextMenu> menu;
    bin.folder->GetUIObjectOf(owner, UINT(ids.size()), ids.data(), IID_IContextMenu,
                              nullptr, reinterpret_cast<void **>(menu.GetAddressOf()));
    return menu;
}

}

struct FinderShellMenuSession {
    // A Shell command can run a nested native dialog after its Finder closes.
    // Keep this apartment initialized until the last session reference is gone.
    bool comInitialized = SUCCEEDED(OleInitialize(nullptr));
    ~FinderShellMenuSession() {
        populate = {};
        menu.reset();
        menu3.Reset();
        menu2.Reset();
        context.Reset();
        if (comInitialized) OleUninitialize();
    }
    ComPtr<IContextMenu> context;
    ComPtr<IContextMenu2> menu2;
    ComPtr<IContextMenu3> menu3;
    Menu menu;
    QPointer<QQuickWindow> owner;
    HWND ownerHandle = nullptr;
    POINT screen = {};
    QString path;
    QStringList paths;
    bool background = false;
    bool info = false;
    bool quickLook = false;
    bool reveal = false;
    bool copyPath = false;
    bool newFolder = false;
    UINT command = 0;
    static constexpr UINT firstCommand = 1;
    std::function<void(LiquidGlassMenu*, HMENU)> populate;

    HRESULT invoke(bool keyboardModifiers = false) const {
        if (!command || !context || !owner || !owner->isVisible()
            || owner->visibility() == QWindow::Minimized
            || owner->winId() != WId(ownerHandle) || !IsWindow(ownerHandle)) return E_ABORT;
        const UINT offset = command - firstCommand;
        CMINVOKECOMMANDINFOEX invoke = {};
        invoke.cbSize = sizeof(invoke);
        invoke.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
        if (keyboardModifiers && GetKeyState(VK_CONTROL) < 0) invoke.fMask |= CMIC_MASK_CONTROL_DOWN;
        if (keyboardModifiers && GetKeyState(VK_SHIFT) < 0) invoke.fMask |= CMIC_MASK_SHIFT_DOWN;
        invoke.hwnd = ownerHandle;
        invoke.lpVerb = MAKEINTRESOURCEA(offset);
        invoke.lpVerbW = MAKEINTRESOURCEW(offset);
        invoke.nShow = SW_SHOWNORMAL;
        invoke.ptInvoke = screen;
        const auto directory = (background ? path : QFileInfo(path).absolutePath()).toStdWString();
        invoke.lpDirectoryW = directory.c_str();
        return context->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&invoke));
    }

    HRESULT message(UINT type, WPARAM wParam, LPARAM lParam) const {
        LRESULT ignored = 0;
        if (menu3) return menu3->HandleMenuMsg2(type, wParam, lParam, &ignored);
        return menu2 ? menu2->HandleMenuMsg(type, wParam, lParam) : E_NOTIMPL;
    }
};

QString NativeShell::trashItemKey(IShellItem *item)
{
    PIDLIST_ABSOLUTE id = nullptr;
    const HRESULT result = SHGetIDListFromObject(item, &id);
    Pidl owner(id);
    return SUCCEEDED(result) && id ? recycleItemKey(ILFindLastID(id)) : QString{};
}

void NativeShell::readTrash(QObject *receiver)
{
    if (!receiver)
        return;
    auto *watcher = new QFutureWatcher<QVariantMap>(receiver);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, receiver, [watcher, receiver] {
        const QVariant result = watcher->result();
        watcher->deleteLater();
        QMetaObject::invokeMethod(receiver, "receiveTrash", Q_ARG(QVariant, result));
    });
    watcher->setFuture(QtConcurrent::run(readRecycleBin));
}

bool NativeShell::restoreTrash(const QStringList &keys)
{
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_commandPending
        || keys.isEmpty() || keys.size() > 4096)
        return false;
    m_commandPending = true;
    QTimer::singleShot(0, this, [this, keys] {
        const QPointer<NativeShell> guard(this);
        auto session = std::make_shared<FinderShellMenuSession>();
        session->owner = m_window;
        HRESULT result = E_ABORT;
        if (session->comInitialized && session->owner && session->owner->isVisible()) {
            session->ownerHandle = reinterpret_cast<HWND>(session->owner->winId());
            session->context = recycleBinMenu(session->ownerHandle, keys);
            result = E_FAIL;
            if (session->context && session->owner && session->owner->isVisible()
                && session->owner->winId() == WId(session->ownerHandle)) {
                CMINVOKECOMMANDINFOEX invocation{};
                invocation.cbSize = sizeof(invocation);
                invocation.fMask = CMIC_MASK_UNICODE;
                invocation.hwnd = session->ownerHandle;
                invocation.lpVerb = "undelete";
                invocation.lpVerbW = L"undelete";
                invocation.nShow = SW_SHOWNORMAL;
                result = session->context->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&invocation));
            }
        }
        if (!guard)
            return;
        guard->m_commandPending = false;
        guard->notifyFilesChanged();
        if (FAILED(result) && result != E_ABORT && result != HRESULT_FROM_WIN32(ERROR_CANCELLED) && guard)
            emit guard->operationFailed(guard->tr("无法将所选项目放回原处。"));
    });
    return true;
}

NativeShell::NativeShell(QObject *parent) : QObject(parent)
{
    finderBackends.insert(this);
    m_comInitialized = SUCCEEDED(OleInitialize(nullptr));
    QCoreApplication::instance()->installNativeEventFilter(this);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this,
        [this](const QString&) { applyBackdrop(); });
}

NativeShell::~NativeShell()
{
    finderBackends.remove(this);
    if (m_dragActive) QDrag::cancel();
    if (m_popup) {
        QObject::disconnect(m_popup, nullptr, this, nullptr);
        delete m_popup;
    }
    m_menu2 = nullptr;
    m_menu3 = nullptr;
    m_menuSession.reset();
    if (m_shadowWindow) NativeWindows::unregisterGlassWindow(m_shadowWindow->winId());
    delete m_shadowWindow;
    delete m_glassWindow;
    QCoreApplication::instance()->removeNativeEventFilter(this);
    if (m_comInitialized) OleUninitialize();
}

void NativeShell::attachWindow(QQuickWindow *window)
{
    if (m_window != window) {
        if (m_window) m_window->removeEventFilter(this);
        m_window = window;
        m_owner = 0;
        m_cornerSize = {};
        m_cornerRadius = -1;
        if (m_window) m_window->installEventFilter(this);
    }
    applyBackdrop();
}

void NativeShell::updateShadow()
{
    if (!m_window) return;
    const HWND owner = reinterpret_cast<HWND>(m_window->winId());
    if (!m_window->isVisible() || IsIconic(owner) || IsZoomed(owner)) {
        if (m_shadowWindow) m_shadowWindow->hide();
        return;
    }
    if (!m_shadowWindow) {
        m_shadowWindow = new ShadowWindow;
        NativeWindows::registerGlassWindow(m_shadowWindow->winId());
    }
    m_shadowWindow->setGeometry(m_window->geometry());
    if (!m_shadowWindow->isVisible()) m_shadowWindow->show();
    static_cast<ShadowWindow *>(m_shadowWindow)->configure();
    RECT bounds = {};
    GetWindowRect(owner, &bounds);
    SetWindowPos(reinterpret_cast<HWND>(m_shadowWindow->winId()), owner,
                 bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

bool NativeShell::updateAcrylic(bool enabled)
{
    if (!m_window || !enabled || !m_window->isVisible() || m_window->visibility() == QWindow::Minimized) {
        if (m_glassWindow) m_glassWindow->hide();
        return false;
    }
    if (!m_glassWindow) {
        m_glassWindow = new WidgetGlass;
        m_glassWindow->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
                                     | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint);
    }
    const auto visibility = m_window->visibility();
    const bool fullScreen = visibility == QWindow::FullScreen;
    const int radius = fullScreen || visibility == QWindow::Maximized
        ? 0 : m_window->property("windowCornerRadius").toInt();
    const auto backdropWidth = m_window->property("sidebarBackdropWidth");
    const int sidebarWidth = backdropWidth.isValid() ? backdropWidth.toInt()
                                                      : m_window->property("sidebarWidth").toInt();
    if (sidebarWidth <= 0) { m_glassWindow->hide(); return false; }
    // Keep Acrylic clear of the rounded cutouts. The QML tint fades to opaque
    // at the top/bottom ends, so the material has no visible rectangular seam.
    const QRect area(m_window->x(), m_window->y() + radius, sidebarWidth, qMax(1, m_window->height() - 2 * radius));
    // AppKit uses abuttedSidebar with zero intrinsic radius for ordinary and
    // full-screen sidebars (26B131, wrapView / _glassVariant).
    const qreal glassRadius = fullScreen ? 0 : ShellAppearance::number("finder.sidebar.glassRadius");
    m_glassWindow->fit(area, glassRadius, m_window->winId());
    if (!m_glassWindow->isVisible()) m_glassWindow->show();
    const HWND owner = reinterpret_cast<HWND>(m_window->winId());
    const HWND acrylic = reinterpret_cast<HWND>(m_glassWindow->winId());
    SetWindowPos(acrylic, owner, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (m_shadowWindow && m_shadowWindow->isVisible())
        SetWindowPos(reinterpret_cast<HWND>(m_shadowWindow->winId()), acrylic, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return m_glassWindow->isValid();
}

void NativeShell::applyBackdrop()
{
    if (!m_window) return;
    const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
    m_owner = reinterpret_cast<quintptr>(hwnd);
    const BOOL dark = ShellPreferences::instance()->dark() ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const bool systemTransparency = transparencyEnabled();
    // Keep native resize/snap behavior; only the companion renders DWM's
    // shadow. The content HWND paints no non-client frame at its corners.
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR extendedStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!(style & WS_THICKFRAME) || !(extendedStyle & WS_EX_LAYERED)) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_THICKFRAME);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, extendedStyle | WS_EX_LAYERED);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    const DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
    DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    // The content mask owns the large radius. Disable DWM's fixed small
    // corner and border so it cannot add a second silhouette.
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    const COLORREF border = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
    const DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    setAcrylic(hwnd, false);
    const MARGINS margins = {};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    RECT bounds = {};
    GetWindowRect(hwnd, &bounds);
    const QSize cornerSize(bounds.right - bounds.left, bounds.bottom - bounds.top);
    const int logicalRadius = m_window->property("windowCornerRadius").toInt();
    const int radius = IsZoomed(hwnd) || m_window->visibility() == QWindow::FullScreen
        ? 0 : qRound(logicalRadius * m_window->devicePixelRatio());
    if (m_cornerSize != cornerSize || m_cornerRadius != radius) {
        QPainterPath shape;
        shape.addRoundedRect(QRectF(QPointF(), m_window->size()), radius ? logicalRadius : 0, radius ? logicalRadius : 0);
        m_window->setMask(radius ? QRegion(shape.toFillPolygon().toPolygon()) : QRegion());
        m_cornerSize = cornerSize;
        m_cornerRadius = radius;
    }
    updateShadow();
    const bool available = updateAcrylic(systemTransparency);
    if (m_backdropAvailable != available) {
        m_backdropAvailable = available;
        emit backdropAvailableChanged();
    }
}

bool NativeShell::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && m_dragActive && (event->type() == QEvent::Hide || event->type() == QEvent::Close)) QDrag::cancel();
    if (watched == m_window && event->type() == QEvent::PlatformSurface) {
        const auto *surface = static_cast<QPlatformSurfaceEvent *>(event);
        if (surface->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated)
            QTimer::singleShot(0, this, &NativeShell::applyBackdrop);
    } else if (watched == m_window && (event->type() == QEvent::Resize || event->type() == QEvent::Move || event->type() == QEvent::Show
                                     || event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange
                                     || event->type() == QEvent::DevicePixelRatioChange
                                     || event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate)) {
        // Restore the material after Qt updates its transparent window surface.
        QTimer::singleShot(0, this, &NativeShell::applyBackdrop);
    }
    return QObject::eventFilter(watched, event);
}

bool NativeShell::nativeEventFilter(const QByteArray &, void *message, qintptr *result)
{
    const auto *msg = static_cast<MSG *>(message);
    if (!m_window || !m_owner || msg->hwnd != reinterpret_cast<HWND>(m_owner)) return false;
    if (msg->message == WM_NCCALCSIZE) {
        if (msg->wParam && IsZoomed(msg->hwnd)) {
            auto *parameters = reinterpret_cast<NCCALCSIZE_PARAMS *>(msg->lParam);
            MONITORINFO monitor = {sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
                parameters->rgrc[0] = monitor.rcWork;
        }
        *result = 0;
        return true;
    }
    if (msg->message == WM_DWMCOMPOSITIONCHANGED || msg->message == WM_SETTINGCHANGE) {
        QTimer::singleShot(0, this, &NativeShell::applyBackdrop);
        return false;
    }
    switch (msg->message) {
    case WM_INITMENUPOPUP:
    case WM_DRAWITEM:
    case WM_MEASUREITEM:
    case WM_MENUCHAR:
        if (m_menu3) {
            LRESULT menuResult = 0;
            if (SUCCEEDED(m_menu3->HandleMenuMsg2(msg->message, msg->wParam, msg->lParam, &menuResult))) {
                *result = menuResult;
                return true;
            }
        } else if (m_menu2 && SUCCEEDED(m_menu2->HandleMenuMsg(msg->message, msg->wParam, msg->lParam))) {
            *result = 0;
            return true;
        }
        break;
    }
    return false;
}

void NativeShell::notifyFilesChanged()
{
    // Model resets must wait until the originating QML/native event has returned.
    QTimer::singleShot(0, this, [this] { emit filesChanged(); });
}

bool NativeShell::showContextMenu(const QString &value, QQuickItem *anchor, qreal x, qreal y, bool background)
{
    return showSelectionMenu({value}, anchor, x, y, background);
}

bool NativeShell::showSelectionMenu(const QStringList& values, QQuickItem* anchor,
                                    qreal x, qreal y, bool background)
{
    if (!m_comInitialized || !anchor || !anchor->window() || m_menuOpen || m_commandPending
        || QApplication::activePopupWidget()) return false;
    const QPointer<NativeShell> live(this);
    attachWindow(anchor->window());
    if (values.size() > 4096) {
        emit operationFailed(tr("The selection is too large for a single Shell menu (maximum 4096 items)."));
        return false;
    }
    if (values.isEmpty() || (background && values.size() != 1)) return false;
    QStringList paths;
    for (const auto& value : values) {
        const QString path = QDir::cleanPath(QFileInfo(localPath(value)).absoluteFilePath());
        if (!QFileInfo::exists(path) || (background && !QFileInfo(path).isDir())) return false;
        if (!paths.contains(path, Qt::CaseInsensitive)) paths.append(path);
    }
    if (!background && multipleParents(paths)) return showMixedSelectionMenu(paths, anchor, x, y);
    const QString path = paths.first();
    auto session = std::make_shared<FinderShellMenuSession>();
    if (!session->comInitialized) return false;
    session->owner = m_window;
    session->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    session->path = path;
    session->paths = paths;
    session->background = background;
    session->context = shellMenu(session->ownerHandle, paths, background);
    if (!live || !session->owner || !session->owner->isVisible()) return false;
    session->menu.reset(CreatePopupMenu());
    if (!session->context || !session->menu) {
        emit operationFailed(tr("Unable to load the Windows context menu."));
        return false;
    }
    UINT flags = CMF_NORMAL | (!background && paths.size() == 1 ? CMF_CANRENAME : 0);
    if (GetKeyState(VK_SHIFT) < 0) flags |= CMF_EXTENDEDVERBS;
    const HRESULT queried = session->context->QueryContextMenu(session->menu.get(), 0,
            FinderShellMenuSession::firstCommand, 0x7fff, flags);
    if (!live || !session->owner || !session->owner->isVisible()) return false;
    if (FAILED(queried)) {
        emit operationFailed(tr("Unable to load the Windows context menu."));
        return false;
    }
    session->context.As(&session->menu3);
    if (!session->menu3) session->context.As(&session->menu2);
    const QPointF point = anchor->mapToScene(QPointF(x, y));
    const qreal scale = m_window->devicePixelRatio();
    session->screen = {qRound(point.x() * scale), qRound(point.y() * scale)};
    ClientToScreen(session->ownerHandle, &session->screen);
    const std::weak_ptr<FinderShellMenuSession> weak(session);
    session->populate = [weak](LiquidGlassMenu *target, HMENU native) {
        const auto session = weak.lock();
        if (!session) return;
        target->clear();
        const int count = GetMenuItemCount(native);
        for (int position = 0; position < count; ++position) {
            MENUITEMINFOW item = {};
            item.cbSize = sizeof(item);
            item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_SUBMENU | MIIM_BITMAP | MIIM_DATA;
            GetMenuItemInfoW(native, position, TRUE, &item);
            std::wstring text(item.cch + 1, L'\0');
            item.dwTypeData = text.data();
            item.cch = static_cast<UINT>(text.size());
            if (!GetMenuItemInfoW(native, position, TRUE, &item)) continue;
            if (item.fType & MFT_SEPARATOR) { target->addSeparator(); continue; }
            QAction *action = nullptr;
            if (item.hSubMenu) {
                auto *submenu = new LiquidGlassMenu(target->font(), target);
                submenu->setTitle(menuText(text));
                // Populate on opening: extensions such as 7-Zip and New can
                // generate their commands lazily in WM_INITMENUPOPUP.
                const HMENU child = item.hSubMenu;
                QObject::connect(submenu, &QMenu::aboutToShow, target, [weak, submenu, child, position] {
                    if (const auto session = weak.lock()) {
                        session->message(WM_INITMENUPOPUP, reinterpret_cast<WPARAM>(child), MAKELPARAM(position, FALSE));
                        session->populate(submenu, child);
                    }
                });
                action = target->addMenu(submenu);
            } else if (text[0] == L'\0' && (item.fType & MFT_OWNERDRAW)) {
                // Preserve owner-drawn extension entries that provide no label.
                MEASUREITEMSTRUCT measured = {ODT_MENU, 0, item.wID,
                    UINT(qRound(ShellAppearance::number("menu.nativeRasterWidth"))),
                    UINT(qRound(ShellAppearance::number("menu.nativeRasterHeight"))), item.dwItemData};
                session->message(WM_MEASUREITEM, 0, reinterpret_cast<LPARAM>(&measured));
                const int width = qBound(qRound(ShellAppearance::number("menu.nativeRasterMinimumWidth")), static_cast<int>(measured.itemWidth), qRound(ShellAppearance::number("menu.nativeRasterMaximumWidth")));
                const int height = qBound(qRound(ShellAppearance::number("menu.nativeRasterMinimumHeight")), static_cast<int>(measured.itemHeight), qRound(ShellAppearance::number("menu.nativeRasterMaximumHeight")));
                BITMAPINFO dib = {};
                dib.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
                void *pixels = nullptr;
                const HDC dc = CreateCompatibleDC(nullptr);
                const HBITMAP bitmap = CreateDIBSection(dc, &dib, DIB_RGB_COLORS, &pixels, nullptr, 0);
                if (bitmap && pixels) {
                    const HGDIOBJ old = SelectObject(dc, bitmap);
                    RECT bounds = {0, 0, width, height};
                    const QColor canvas = ShellAppearance::color("menu.nativeRasterCanvas", ShellPreferences::instance()->dark());
                    const HBRUSH brush = CreateSolidBrush(RGB(canvas.red(), canvas.green(), canvas.blue()));
                    FillRect(dc, &bounds, brush);
                    DeleteObject(brush);
                    DRAWITEMSTRUCT drawn = {ODT_MENU, 0, item.wID, ODA_DRAWENTIRE, 0,
                        reinterpret_cast<HWND>(native), dc, bounds, item.dwItemData};
                    session->message(WM_DRAWITEM, 0, reinterpret_cast<LPARAM>(&drawn));
                    QImage rendered(static_cast<uchar *>(pixels), width, height, QImage::Format_RGB32);
                    const qreal scale = session->owner ? session->owner->devicePixelRatio() : 1;
                    action = target->addRasterAction(QStringLiteral("扩展命令"),
                        rendered.copy(), QSizeF(width / scale, height / scale));
                    SelectObject(dc, old);
                }
                if (bitmap) DeleteObject(bitmap);
                DeleteDC(dc);
            }
            if (!action) action = target->addAction(menuText(text));
            action->setData(item.wID);
            action->setEnabled(!(item.fState & (MFS_DISABLED | MFS_GRAYED)));
            action->setCheckable(item.fState & MFS_CHECKED);
            action->setChecked(item.fState & MFS_CHECKED);
            const QImage icon = menuBitmap(item.hbmpItem);
            if (!icon.isNull()) action->setIcon(QPixmap::fromImage(icon));
            if (item.fState & MFS_DEFAULT) target->setDefaultAction(action);
        }
    };

    auto font = QApplication::font();
    font.setPixelSize(qRound(ShellAppearance::number("finder.menuFont")));
    auto *popup = new LiquidGlassMenu(font);
    popup->setHostWindow(m_window);
    session->message(WM_INITMENUPOPUP, reinterpret_cast<WPARAM>(session->menu.get()), 0);
    session->populate(popup, session->menu.get());
    if (!live || !session->owner || !session->owner->isVisible()) { delete popup; return false; }
    if (background) {
        QAction *first = popup->actions().isEmpty() ? nullptr : popup->actions().first();
        if (first) popup->insertSeparator(first);
        auto *newFolder = new QAction(tr("新建文件夹"), popup);
        newFolder->setProperty("finderNewFolder", true);
        popup->insertAction(popup->actions().isEmpty() ? nullptr : popup->actions().first(), newFolder);
    } else if (paths.size() == 1) {
        popup->insertSeparator(popup->actions().isEmpty() ? nullptr : popup->actions().first());
        auto *info = new QAction(QStringLiteral("显示简介"), popup);
        info->setProperty("fileInfo", true);
        popup->insertAction(popup->actions().first(), info);
        if (QFileInfo(session->path).isFile()) {
            auto *quickLook = new QAction(tr("快速查看"), popup);
            quickLook->setProperty("quickLook", true);
            popup->insertAction(info, quickLook);
        }
        auto *reveal = new QAction(tr("在上层文件夹中显示"), popup);
        reveal->setProperty("enclosingFolder", true);
        popup->insertAction(info, reveal);
        auto *copyPath = new QAction(tr("拷贝为路径名称"), popup);
        copyPath->setProperty("copyPath", true);
        popup->insertAction(info, copyPath);
    }
    if (popup->isEmpty())
        popup->addAction(QStringLiteral("无可用命令"))->setEnabled(false);
    m_menuSession = session;
    m_popup = popup;
    m_menu2 = session->menu2.Get();
    m_menu3 = session->menu3.Get();
    m_menuOpen = true;
    connect(popup, &QMenu::triggered, this, [weak](QAction *action) {
        if (const auto session = weak.lock()) {
            session->info = action->property("fileInfo").toBool();
            session->quickLook = action->property("quickLook").toBool();
            session->reveal = action->property("enclosingFolder").toBool();
            session->copyPath = action->property("copyPath").toBool();
            session->newFolder = action->property("finderNewFolder").toBool();
            session->command = action->data().toUInt();
        }
    });
    connect(popup, &QMenu::aboutToHide, this, [this, weak, popup] {
        m_menu2 = nullptr;
        m_menu3 = nullptr;
        popup->deleteLater();
        // QMenu emits its triggered signal after it starts hiding. Read the
        // selected command next turn, before releasing the menu's COM session.
        QTimer::singleShot(0, this, [this, weak] {
            const auto session = weak.lock();
            if (!session || m_menuSession != session) return;
            m_menuOpen = false;
            m_menuSession.reset();
            if (!session->owner || !session->owner->isVisible()
                || session->owner->visibility() == QWindow::Minimized
                || session->owner->winId() != WId(session->ownerHandle)
                || !IsWindow(session->ownerHandle)) return;
            PostMessageW(session->ownerHandle, WM_NULL, 0, 0);
            if (session->newFolder) {
                emit newFolderRequested(QUrl::fromLocalFile(session->path).toString());
                return;
            }
            if (session->reveal) {
                emit enclosingFolderRequested(QUrl::fromLocalFile(session->path).toString());
                return;
            }
            if (session->copyPath) {
                FileLocations().copyToClipboard(QUrl::fromLocalFile(session->path).toString());
                return;
            }
            if (session->quickLook) {
                const QFileInfo file(session->path);
                emit quickLookRequested(QUrl::fromLocalFile(file.filePath()).toString(), file.fileName());
                return;
            }
            if (session->info) {
                emit infoRequested(QUrl::fromLocalFile(session->path).toString());
                return;
            }
            if (!session->command) return; // Dismissed without invoking anything.
            const UINT offset = session->command - FinderShellMenuSession::firstCommand;
            char verb[256] = {};
            session->context->GetCommandString(offset, GCS_VERBA, nullptr, verb, sizeof(verb));
            const QString canonical = QString::fromLatin1(verb);
            if (canonical == QStringLiteral("open") && !session->background
                && std::all_of(session->paths.cbegin(), session->paths.cend(),
                               [](const auto &path) { return QFileInfo(path).isDir(); })) {
                const QPointer<NativeShell> guard(this);
                for (const auto &path : session->paths) {
                    if (!guard) break;
                    emit guard->itemOpenRequested(QUrl::fromLocalFile(path).toString());
                }
                return;
            }
            if (canonical == QStringLiteral("paste") || canonical == QStringLiteral("delete")
                || canonical == QStringLiteral("copy") || canonical == QStringLiteral("cut")) {
                QStringList paths;
                for (const auto &path : session->paths)
                    paths.append(QUrl::fromLocalFile(path).toString());
                queueFileCommand(canonical, paths, session->background);
                return;
            }
            if (!session->background && session->paths.size() == 1 && qstrcmp(verb, "rename") == 0) {
                emit renameRequested(QUrl::fromLocalFile(session->path).toString(),
                                     QFileInfo(session->path).fileName());
                return;
            }
            const QPointer<NativeShell> guard(this);
            const HRESULT invoked = session->invoke(true);
            if (SUCCEEDED(invoked) && guard) guard->notifyFilesChanged();
            if (FAILED(invoked) && invoked != E_ABORT
                && invoked != HRESULT_FROM_WIN32(ERROR_CANCELLED) && guard)
                emit guard->operationFailed(tr("Windows could not complete this action."));
        });
    });
    SetForegroundWindow(session->ownerHandle);
    popup->popup(m_window->mapToGlobal(point.toPoint()));
    return true;
}

bool NativeShell::queueFileCommand(const QString& command, const QStringList& values, bool background)
{
    // These are Shell verbs, never executable names or a command line.
    const QPointer<NativeShell> live(this);
    const QString verb = command.toLower();
    const bool moveHere = verb == QStringLiteral("movehere");
    const bool paste = verb == QStringLiteral("paste") || moveHere;
    const QStringList allowed = {QStringLiteral("copy"), QStringLiteral("cut"),
        QStringLiteral("paste"), QStringLiteral("movehere"), QStringLiteral("delete"), QStringLiteral("undo"), QStringLiteral("redo")};
    if (!allowed.contains(verb) || background != (paste || verb == QStringLiteral("undo") || verb == QStringLiteral("redo"))
        || !m_comInitialized || !m_window || !m_window->isVisible() || m_menuOpen || m_commandPending
        || values.isEmpty() || values.size() > 4096 || (background && values.size() != 1)) return false;
    QStringList paths;
    for (const auto& value : values) {
        const QString path = QDir::cleanPath(QFileInfo(localPath(value)).absoluteFilePath());
        if (!QFileInfo::exists(path) || (background && !QFileInfo(path).isDir())) return false;
        if (!paths.contains(path, Qt::CaseInsensitive)) paths.append(path);
    }
    if (!background)
        return queueMixedSelectionCommand(verb, paths);
    if (paste) {
        const auto *clipboard = QApplication::clipboard();
        const auto *mime = clipboard->mimeData();
        if (!ShellFileOperations::validDropSources(mime))
            return false;
        QStringList urls;
        for (const auto &url : mime->urls())
            urls.append(url.toString());
        const auto effectBytes = mime->data(QStringLiteral("application/x-qt-windows-mime;value=\"Preferred DropEffect\""));
        DWORD effect = DROPEFFECT_COPY;
        if (effectBytes.size() >= sizeof(effect))
            std::memcpy(&effect, effectBytes.constData(), sizeof(effect));
        const bool move = moveHere || ((effect & DROPEFFECT_MOVE) && !(effect & DROPEFFECT_COPY));
        const DWORD clipboardSequence = GetClipboardSequenceNumber();
        const QString target = QUrl::fromLocalFile(paths.first()).toString();
        QTimer::singleShot(0, this, [this, urls, target, move, clipboardSequence] {
            const QPointer<NativeShell> guard(this);
            QStringList skippedPaths;
            if (!transferItems(urls, target, move ? Qt::MoveAction : Qt::CopyAction, skippedPaths)
                || !guard || !move || GetClipboardSequenceNumber() != clipboardSequence)
                return;
            if (skippedPaths.isEmpty())
                QApplication::clipboard()->clear();
            else
                guard->queueMixedSelectionCommand(QStringLiteral("cut"), skippedPaths);
        });
        return true;
    }
    auto session = std::make_shared<FinderShellMenuSession>();
    if (!session->comInitialized) return false;
    session->owner = m_window;
    session->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    session->paths = paths;
    session->path = paths.first();
    session->background = background;
    const qreal scale = m_window->devicePixelRatio();
    session->screen = {qRound(m_window->width() * scale / 2), qRound(m_window->height() * scale / 2)};
    ClientToScreen(session->ownerHandle, &session->screen);
    session->context = shellMenu(session->ownerHandle, paths, background);
    if (!live || !session->owner || !session->owner->isVisible()) return false;
    session->menu.reset(CreatePopupMenu());
    const HRESULT queried = session->context && session->menu
        ? session->context->QueryContextMenu(session->menu.get(), 0,
            FinderShellMenuSession::firstCommand, 0x7fff, CMF_NORMAL) : E_FAIL;
    if (!live || !session->owner || !session->owner->isVisible()) return false;
    if (FAILED(queried)) {
        emit operationFailed(tr("This file action is currently unavailable."));
        return false;
    }
    // Match the canonical verb, independent of the system display language.
    session->command = shellVerb(session->context.Get(), session->menu.get(), verb);
    if (!live || !session->owner || !session->owner->isVisible()) return false;
    if (!session->command) {
        emit operationFailed(tr("This file action is currently unavailable."));
        return false;
    }
    // Native dialogs may reenter Qt or close their Finder. Keep the COM session
    // alive independently, and leave QML's key event before invoking the command.
    m_commandPending = true;
    QTimer::singleShot(0, this, [this, session, verb] {
        const QPointer<NativeShell> guard(this);
        const HRESULT result = session->invoke();
        if (SUCCEEDED(result) && guard && verb != QStringLiteral("copy") && verb != QStringLiteral("cut")) guard->notifyFilesChanged();
        if (guard) guard->m_commandPending = false;
        if (FAILED(result) && result != E_ABORT && result != HRESULT_FROM_WIN32(ERROR_CANCELLED) && guard)
            emit guard->operationFailed(tr("Windows could not complete this action."));
    });
    return true; // Accepted for dispatch, not evidence that a file action completed.
}

bool NativeShell::showMixedSelectionMenu(const QStringList &paths, QQuickItem *anchor, qreal x, qreal y)
{
    auto font = QApplication::font();
    font.setPixelSize(qRound(ShellAppearance::number("finder.menuFont")));
    auto *popup = new LiquidGlassMenu(font);
    popup->setHostWindow(m_window);
    popup->setMinimumWidth(qRound(ShellAppearance::number("finder.menuWidth")));
    popup->addAction(QStringLiteral("打开"))->setData(QStringLiteral("open"));
    popup->addSeparator();
    popup->addAction(QStringLiteral("复制"))->setData(QStringLiteral("copy"));
    popup->addAction(QStringLiteral("剪切"))->setData(QStringLiteral("cut"));
    popup->addSeparator();
    popup->addAction(QStringLiteral("移到废纸篓"))->setData(QStringLiteral("delete"));
    auto command = std::make_shared<QString>();
    const QPointer<QQuickWindow> owner = m_window;
    m_menuOpen = true;
    m_popup = popup;
    connect(popup, &QMenu::triggered, this, [command](QAction *action) { *command = action->data().toString(); });
    connect(popup, &QMenu::aboutToHide, this, [this, popup, owner, paths, command] {
        popup->deleteLater();
        QTimer::singleShot(0, this, [this, owner, paths, command] {
            m_menuOpen = false;
            if (!owner || !owner->isVisible() || owner->visibility() == QWindow::Minimized || command->isEmpty()) return;
            if (*command == QStringLiteral("open")) {
                const QPointer<NativeShell> guard(this);
                for (const auto &path : paths) {
                    if (!guard) break;
                    emit guard->itemOpenRequested(QUrl::fromLocalFile(path).toString());
                }
            } else queueMixedSelectionCommand(*command, paths);
        });
    });
    popup->popup(anchor->mapToGlobal(QPointF(x, y)).toPoint());
    return true;
}

bool NativeShell::queueMixedSelectionCommand(const QString &command, const QStringList &paths)
{
    if (!m_window || !m_window->isVisible() || m_commandPending || paths.isEmpty()) return false;
    if (command == QStringLiteral("copy") || command == QStringLiteral("cut")) {
        auto *mime = new QMimeData;
        QList<QUrl> urls;
        for (const auto &path : paths) urls.append(QUrl::fromLocalFile(path));
        mime->setUrls(urls);
        const DWORD effect = command == QStringLiteral("cut") ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
        mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"Preferred DropEffect\""),
            QByteArray(reinterpret_cast<const char*>(&effect), sizeof(effect)));
        QApplication::clipboard()->setMimeData(mime);
        return true;
    }
    if (command != QStringLiteral("delete")) return false;
    auto lifetime = std::make_shared<FinderShellMenuSession>();
    if (!lifetime->comInitialized) return false;
    lifetime->owner = m_window;
    lifetime->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    m_commandPending = true;
    QTimer::singleShot(0, this, [this, lifetime, paths] {
        const QPointer<NativeShell> guard(this);
        if (!lifetime->owner || !lifetime->owner->isVisible()) { m_commandPending = false; return; }
        ComPtr<IFileOperation> operation;
        HRESULT result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
        if (SUCCEEDED(result)) result = operation->SetOwnerWindow(lifetime->ownerHandle);
        if (SUCCEEDED(result)) result = operation->SetOperationFlags(FOF_SILENT | FOF_NOERRORUI | FOFX_EARLYFAILURE | FOF_ALLOWUNDO | FOFX_ADDUNDORECORD | FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING);
        for (const auto &path : paths) {
            if (FAILED(result)) break;
            ComPtr<IShellItem> item;
            const auto native = QDir::toNativeSeparators(path).toStdWString();
            result = SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&item));
            if (SUCCEEDED(result)) result = operation->DeleteItem(item.Get(), nullptr);
        }
        if (SUCCEEDED(result)) result = operation->PerformOperations();
        BOOL aborted = FALSE;
        if (operation) operation->GetAnyOperationsAborted(&aborted);
        if (!guard) return;
        guard->m_commandPending = false;
        if (SUCCEEDED(result) && !aborted) guard->notifyFilesChanged();
        if (FAILED(result) && !aborted && result != E_ABORT && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)
            && lifetime->owner && lifetime->owner->isVisible())
            emit guard->operationFailed(QStringLiteral("无法移除所选项目。请检查文件权限。"));
    });
    return true;
}

QVariantMap NativeShell::backgroundCommands(const QString &value)
{
    const QPointer<NativeShell> guard(this);
    QVariantMap result;
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_commandPending) return result;
    const QFileInfo info(localPath(value));
    if (!info.exists() || !info.isDir()) return result;
    if (ShellFileOperations::validDropSources(QApplication::clipboard()->mimeData()))
        result.insert(QStringLiteral("paste"), tr("粘贴"));
    auto session = std::make_shared<FinderShellMenuSession>();
    if (!session->comInitialized) return result;
    session->owner = m_window;
    session->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    session->context = shellMenu(session->ownerHandle, {info.absoluteFilePath()}, true);
    session->menu.reset(CreatePopupMenu());
    if (!guard || !session->owner || !session->owner->isVisible() || !session->context || !session->menu) return result;
    if (FAILED(session->context->QueryContextMenu(session->menu.get(), 0, 1, 0x7fff, CMF_NORMAL))) return result;
    if (!guard || !session->owner || !session->owner->isVisible()) return result;
    for (const auto &verb : {QStringLiteral("undo"), QStringLiteral("redo")}) {
        const UINT command = shellVerb(session->context.Get(), session->menu.get(), verb);
        if (!command) continue;
        wchar_t label[1024] = {};
        if (GetMenuStringW(session->menu.get(), command, label, int(std::size(label)), MF_BYCOMMAND))
            result.insert(verb, menuText(label).section('	', 0, 0));
    }
    return result;
}

int NativeShell::preferredTransferAction(const QStringList &values, const QString &target) const
{
    const QUrl destination(target);
    if (!destination.isLocalFile() || values.isEmpty()) return Qt::CopyAction;
    QStringList paths;
    for (const auto& value:values) {
        const QUrl url(value); if (!url.isLocalFile()) return Qt::CopyAction;
        paths.append(url.toLocalFile());
    }
    return ShellFileOperations::preferredTransferAction(paths,destination.toLocalFile());
}

bool NativeShell::beginFileDrag(const QStringList &values)
{
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_dragActive || m_commandPending
        || values.isEmpty() || values.size() > 4096) return false;
    QList<QUrl> urls;
    for (const auto &value : values) {
        const QUrl url(value);
        if (!url.isLocalFile() || !QFileInfo::exists(url.toLocalFile())) return false;
        if (!urls.contains(url)) urls.append(url);
    }
    auto lifetime = std::make_shared<FinderShellMenuSession>();
    if (!lifetime->comInitialized) return false;
    lifetime->owner = m_window;
    m_dragActive = true;
    QTimer::singleShot(0, this, [this, lifetime, urls] {
        const QPointer<NativeShell> guard(this);
        if (!lifetime->owner || !lifetime->owner->isVisible()) { m_dragActive = false; return; }
        QPointer<QDrag> drag = new QDrag(lifetime->owner);
        auto *mime = new QMimeData;
        mime->setUrls(urls);
        drag->setMimeData(mime);
        const int size = qMax(1, qRound(ShellAppearance::number("finder.drag.iconSize")));
        QFileIconProvider icons;
        drag->setPixmap(icons.icon(QFileInfo(urls.first().toLocalFile())).pixmap(size, size));
        drag->setHotSpot(QPoint(size / 2, size / 2));
        drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
        if (drag) drag->deleteLater();
        if (guard) guard->m_dragActive = false;
    });
    return true;
}

QString NativeShell::transferKey(const QString &value) const
{
    const QUrl url(value);
    return url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()).toCaseFolded() : QString{};
}

QVariantMap NativeShell::transferProgress() const
{
    QVariantMap progress;
    for (const auto *transfer : activeFinderTransfers) {
        for (const auto &key : {transfer->sourceKey, transfer->destinationKey}) {
            if (!key.isEmpty() && !progress.contains(key))
                progress.insert(key, transfer->percent);
        }
    }
    return progress;
}

QVariantList NativeShell::transferPlaceholders() const
{
    QVariantList placeholders;
    QSet<QString> destinations;
    for (const auto *transfer : activeFinderTransfers) {
        if (transfer->placeholder.isEmpty() || destinations.contains(transfer->destinationKey))
            continue;
        destinations.insert(transfer->destinationKey);
        placeholders.append(transfer->placeholder);
    }
    return placeholders;
}

void NativeShell::stopTransfer(const QString &value)
{
    const QString key = transferKey(value);
    if (key.isEmpty()) return;
    for (auto *transfer : activeFinderTransfers) {
        if (transfer->sourceKey != key && transfer->destinationKey != key) continue;
        transfer->stopped = true;
        return;
    }
}

bool NativeShell::hasTransferWindow() const
{
    return ShellFileOperations::hasFinderTransferWindow();
}

bool NativeShell::showTransferWindow()
{
    return ShellFileOperations::showFinderTransferWindow();
}

bool NativeShell::transferItems(const QStringList &values, const QString &target, int action)
{
    QStringList skippedPaths;
    const bool completed = transferItems(values, target, action, skippedPaths);
    // A drop source may delete its original files when the target reports a successful move.
    return completed && (action != Qt::MoveAction || skippedPaths.isEmpty());
}

bool NativeShell::transferItems(const QStringList &values, const QString &target, int action,
                                QStringList &skippedPaths)
{
    const QPointer<NativeShell> guard(this);
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_commandPending
        || (action != Qt::CopyAction && action != Qt::MoveAction) || values.isEmpty() || values.size() > 4096) return false;
    const QUrl targetUrl(target);
    const QFileInfo destinationInfo(targetUrl.isLocalFile() ? targetUrl.toLocalFile() : QString());
    if (!targetUrl.isLocalFile() || !destinationInfo.exists() || !destinationInfo.isDir()) return false;
    QStringList paths;
    for (const auto &value : values) {
        const QUrl url(value);
        if (!url.isLocalFile()) return false;
        const QFileInfo info(url.toLocalFile());
        if (!info.exists()) return false;
        const QString path = info.absoluteFilePath();
        if (action == Qt::MoveAction && info.absolutePath().compare(destinationInfo.absoluteFilePath(), Qt::CaseInsensitive) == 0) return false;
        if (!paths.contains(path, Qt::CaseInsensitive)) paths.append(path);
    }
    m_commandPending = true;
    FinderTransfer activity;
    activeFinderTransfers.append(&activity);
    const auto result = ShellFileOperations::transfer(paths, destinationInfo.absoluteFilePath(),
        Qt::DropAction(action), m_window->winId(), ShellFileOperations::Naming::Standard,
        [guard, &activity](const QString &source, const QString &destination, int percent) {
            if (!guard) return true;
            const QString sourceKey = QDir::cleanPath(source).toCaseFolded();
            const QString destinationKey = QDir::cleanPath(destination).toCaseFolded();
            const bool changedItem = activity.sourceKey != sourceKey || activity.destinationKey != destinationKey;
            if (changedItem) {
                activity.sourceKey = sourceKey;
                activity.destinationKey = destinationKey;
                activity.placeholder.clear();
                const QFileInfo target(destination);
                if (!target.exists() && !target.isSymLink()) {
                    activity.placeholder = {
                        {QStringLiteral("folderKey"), QDir::cleanPath(target.absolutePath()).toCaseFolded()},
                        {QStringLiteral("url"), QUrl::fromLocalFile(destination).toString()},
                        {QStringLiteral("iconUrl"), QUrl::fromLocalFile(source).toString()},
                        {QStringLiteral("name"), target.fileName()},
                        {QStringLiteral("directory"), QFileInfo(source).isDir()}
                    };
                }
            }
            if (changedItem || activity.percent != percent) {
                activity.percent = percent;
                notifyTransferProgress(changedItem);
            }
            return activity.stopped;
        });
    activeFinderTransfers.removeOne(&activity);
    skippedPaths = result.skippedPaths;
    if (!activity.sourceKey.isEmpty())
        notifyTransferProgress(true);
    if (guard) {
        guard->m_commandPending = false;
        if (result.changed) guard->notifyFilesChanged();
        if (!result.error.isEmpty()) QTimer::singleShot(0, guard, [guard, error=result.error] {
            if (guard && guard->m_window && guard->m_window->isVisible()) emit guard->operationFailed(error);
        });
    }
    return result.completed;
}

QStringList NativeShell::duplicateItems(const QStringList &values)
{
    if (values.isEmpty() || values.size() > 4096 || m_commandPending || m_menuOpen
        || !m_window || !m_window->isVisible())
        return {};
    // Search results and Recent can select items from several parent folders.
    QMap<QString, QStringList> folders;
    for (const auto &value : values) {
        const QUrl url(value);
        const QFileInfo info(url.toLocalFile());
        if (!url.isLocalFile() || !info.exists() || info.isRoot())
            return {};
        folders[info.absolutePath()].append(info.absoluteFilePath());
    }
    const QPointer<NativeShell> guard(this);
    m_commandPending = true;
    QStringList copies;
    bool changed = false;
    for (auto folder = folders.cbegin(); folder != folders.cend(); ++folder) {
        if (!guard || !guard->m_window || !guard->m_window->isVisible())
            break;
        const auto result = ShellFileOperations::transfer(folder.value(), folder.key(), Qt::CopyAction,
            guard->m_window->winId(), ShellFileOperations::Naming::FinderDuplicate);
        for (const auto &path : result.publishedPaths)
            copies.append(QUrl::fromLocalFile(path).toString());
        changed |= result.changed;
        if (!result.completed) {
            if (guard && !result.error.isEmpty())
                emit guard->operationFailed(result.error);
            break;
        }
    }
    if (guard) {
        guard->m_commandPending = false;
        if (changed)
            guard->notifyFilesChanged();
    }
    return copies;
}

QStringList NativeShell::createAliases(const QStringList &values)
{
    if (values.isEmpty() || values.size() > 4096 || m_commandPending || m_menuOpen
        || !m_window || !m_window->isVisible())
        return {};

    QList<QFileInfo> sources;
    for (const auto &value : values) {
        const QUrl url(value);
        const QFileInfo info(url.toLocalFile());
        if (!url.isLocalFile() || !info.exists() || info.isRoot())
            return {};
        sources.append(info);
    }

    QStringList aliases;
    QString failedName;
    for (const auto &source : sources) {
        const QDir folder(source.absolutePath());
        const QString base = source.fileName() + QStringLiteral("的替身");
        QString destination = folder.filePath(base + QStringLiteral(".lnk"));
        for (int number = 2; QFileInfo::exists(destination); ++number)
            destination = folder.filePath(base + QStringLiteral(" %1.lnk").arg(number));
        if (!QFile::link(source.absoluteFilePath(), destination)) {
            failedName = source.fileName();
            break;
        }
        aliases.append(QUrl::fromLocalFile(destination).toString());
    }
    if (!aliases.isEmpty())
        notifyFilesChanged();
    if (!failedName.isEmpty())
        emit operationFailed(tr("无法为“%1”制作替身。").arg(failedName));
    return aliases;
}

namespace {
QString openWithPath(const QString &value)
{
    const QUrl url(value);
    if (!url.isLocalFile())
        return {};
    const QFileInfo info(url.toLocalFile());
    return info.isFile() ? QDir::toNativeSeparators(info.absoluteFilePath()) : QString();
}

ComPtr<IEnumAssocHandlers> openWithHandlers(const QString &path)
{
    ComPtr<IEnumAssocHandlers> handlers;
    const auto suffix = QFileInfo(path).suffix();
    if (!suffix.isEmpty()) {
        const auto extension = (QStringLiteral(".") + suffix).toStdWString();
        SHAssocEnumHandlers(extension.c_str(), ASSOC_FILTER_RECOMMENDED, &handlers);
    }
    return handlers;
}

QString handlerString(IAssocHandler *handler, HRESULT (STDMETHODCALLTYPE IAssocHandler::*getter)(LPWSTR *))
{
    LPWSTR value = nullptr;
    const HRESULT result = (handler->*getter)(&value);
    const auto text = SUCCEEDED(result) && value ? QString::fromWCharArray(value) : QString();
    CoTaskMemFree(value);
    return text;
}
}

QVariantList NativeShell::openWithApplications(const QString &value) const
{
    QVariantList applications;
    const auto path = openWithPath(value);
    auto handlers = m_comInitialized && !path.isEmpty() ? openWithHandlers(path) : nullptr;
    if (!handlers)
        return applications;

    QSet<QString> seen;
    for (ComPtr<IAssocHandler> handler; handlers->Next(1, &handler, nullptr) == S_OK; handler.Reset()) {
        const auto id = handlerString(handler.Get(), &IAssocHandler::GetName);
        const auto name = handlerString(handler.Get(), &IAssocHandler::GetUIName);
        if (id.isEmpty() || name.isEmpty() || seen.contains(id.toCaseFolded()))
            continue;
        seen.insert(id.toCaseFolded());
        applications.append(QVariantMap{{"id", id}, {"name", name}});
    }
    return applications;
}

void NativeShell::openWithApplication(const QString &value, const QString &id)
{
    if (!m_comInitialized || !m_window || !m_window->isVisible())
        return;
    QTimer::singleShot(0, this, [this, value, id] {
        if (!m_window || !m_window->isVisible())
            return;
        const auto path = openWithPath(value);
        if (path.isEmpty())
            return;
        const QPointer<NativeShell> guard(this);
        const auto native = path.toStdWString();
        HRESULT result = E_FAIL;
        if (id.isEmpty()) {
            const OPENASINFO options{native.c_str(), nullptr, OAIF_EXEC};
            result = SHOpenWithDialog(reinterpret_cast<HWND>(m_window->winId()), &options);
        } else if (auto handlers = openWithHandlers(path)) {
            for (ComPtr<IAssocHandler> handler; handlers->Next(1, &handler, nullptr) == S_OK; handler.Reset()) {
                if (handlerString(handler.Get(), &IAssocHandler::GetName) != id)
                    continue;
                ComPtr<IShellItem> item;
                ComPtr<IDataObject> data;
                result = SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&item));
                if (SUCCEEDED(result))
                    result = item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
                if (SUCCEEDED(result))
                    result = handler->Invoke(data.Get());
                break;
            }
        }
        if (guard && FAILED(result) && result != E_ABORT && result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
            emit guard->operationFailed(tr("无法使用所选应用打开文件。"));
    });
}

bool NativeShell::saveSmartFolder(const QString &scope, const QString &query, int kind, bool recursive)
{
    const QUrl directory(scope);
    const bool computerScope = directory == QUrl(FileLocations::computerUrl());
    if (!m_window || !m_window->isVisible()
        || (!computerScope && (!directory.isLocalFile() || !QFileInfo(directory.toLocalFile()).isDir()))
        || !FileFilterModel::validSearchKind(kind) || (kind < 0 && query.trimmed().isEmpty())
        || query.size() > 4096)
        return false;

    const QPointer<NativeShell> guard(this);
    MacFileDialog dialog(nullptr, tr("存储智能文件夹"), MacFileDialog::Save,
                         computerScope ? QDir::homePath() : directory.toLocalFile(),
                         tr("智能文件夹 (*.savedSearch)"));
    dialog.winId();
    dialog.windowHandle()->setTransientParent(m_window);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setDarkAppearance(ShellPreferences::instance()->dark());
    if (dialog.exec() != QDialog::Accepted || !guard)
        return false;

    const QJsonObject search{{"version", 1}, {"scope", directory.toString(QUrl::FullyEncoded)},
                             {"query", query}, {"kind", kind}, {"recursive", recursive}};
    const QByteArray contents = QJsonDocument(search).toJson(QJsonDocument::Compact);
    QSaveFile file(dialog.selectedFile());
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit()) {
        emit operationFailed(tr("无法存储智能文件夹。请检查目标位置的权限。"));
        return false;
    }
    notifyFilesChanged();
    return true;
}

QVariantMap NativeShell::readSmartFolder(const QString &value) const
{
    const QUrl url(value);
    if (!url.isLocalFile())
        return {};
    const QString path = url.toLocalFile();
    if (!path.endsWith(QStringLiteral(".savedSearch"), Qt::CaseInsensitive))
        return {};
    QFile file(path);
    // A saved search contains a small launch descriptor, not cached search results.
    const auto invalid = QVariantMap{{"invalid", true}};
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
        return invalid;
    const auto search = QJsonDocument::fromJson(file.read(65537)).object();
    const QUrl scope(search.value("scope").toString(), QUrl::StrictMode);
    const QString query = search.value("query").toString();
    const int kind = search.value("kind").toInt(-1);
    const bool recursive = search.value("recursive").toBool(true);
    const bool computerScope = scope == QUrl(FileLocations::computerUrl());
    if (search.value("version").toInt() != 1
        || (!computerScope && (!scope.isLocalFile() || !QFileInfo(scope.toLocalFile()).isDir()))
        || !FileFilterModel::validSearchKind(kind) || (kind < 0 && query.trimmed().isEmpty())
        || query.size() > 4096)
        return invalid;
    return {{"scope", scope.toString()}, {"query", query}, {"kind", kind}, {"recursive", recursive}};
}

bool NativeShell::connectToServer(const QString &address)
{
    const QString input = address.trimmed();
    QUrl url(input, QUrl::StrictMode);
    if (input.startsWith(QStringLiteral("\\\\")) || input.startsWith(QStringLiteral("//")))
        url = QUrl::fromLocalFile(QDir::fromNativeSeparators(input));

    const QString host = url.host();
    const QString path = url.path();
    const auto components = path.split('/', Qt::SkipEmptyParts);
    if (!url.isValid() || (url.scheme() != QStringLiteral("smb") && !url.isLocalFile())
        || host.isEmpty() || host == QStringLiteral(".") || host.contains(':')
        || url.authority().contains('@') || url.port() != -1 || url.hasQuery() || url.hasFragment()
        || components.isEmpty() || path.contains('\\') || path.contains(QChar::Null)
        || components.contains(QStringLiteral(".")) || components.contains(QStringLiteral("..")))
        return false;

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        const QString folder = watcher->result();
        watcher->deleteLater();
        emit serverConnectionFinished(folder);
    });
    const QString uncPath = QStringLiteral("//") + host + '/' + components.join('/');
    watcher->setFuture(QtConcurrent::run([uncPath] {
        const auto path = QDir::toNativeSeparators(uncPath).toStdWString();
        const DWORD attributes = GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)
            ? QUrl::fromLocalFile(uncPath).toString() : QString();
    }));
    return true;
}

bool NativeShell::createFolder(const QString &value, const QStringList &selection)
{
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_commandPending || m_menuOpen) return false;
    const QFileInfo info(localPath(value));
    if (!info.exists() || !info.isDir()) { emit operationFailed(QStringLiteral("当前文件夹不可用。")); return false; }
    const QString parentPath = info.absoluteFilePath();
    if (selection.size() > 4096)
        return false;
    QStringList sources;
    for (const auto &value : selection) {
        const QFileInfo item(localPath(value));
        if (!item.exists() || item.absolutePath().compare(parentPath, Qt::CaseInsensitive) != 0)
            return false;
        sources.append(item.absoluteFilePath());
    }
    const QDir directory(parentPath);
    const QString base = sources.isEmpty() ? QStringLiteral("未命名文件夹")
                                           : QStringLiteral("用所选项目新建的文件夹");
    QString name = base;
    for (int suffix = 2; directory.exists(name); ++suffix) {
        if (suffix > 100000) { emit operationFailed(QStringLiteral("无法生成可用的文件夹名称。")); return false; }
        name = base + ' ' + QString::number(suffix);
    }
    auto lifetime = std::make_shared<FinderShellMenuSession>();
    if (!lifetime->comInitialized) return false;
    lifetime->owner = m_window;
    lifetime->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    m_commandPending = true;
    QTimer::singleShot(0, this, [this, lifetime, parentPath, name, sources] {
        const QPointer<NativeShell> guard(this);
        if (!lifetime->owner || !lifetime->owner->isVisible() || !IsWindow(lifetime->ownerHandle)) {
            m_commandPending = false;
            return;
        }
        ComPtr<IShellItem> parent;
        ComPtr<IFileOperation> operation;
        auto sink = Microsoft::WRL::Make<FileOperationResultSink>();
        if (!sink) {
            m_commandPending = false;
            emit operationFailed(tr("无法创建文件夹。请检查位置和文件权限。"));
            return;
        }
        const auto nativeParent = QDir::toNativeSeparators(parentPath).toStdWString();
        const auto nativeName = name.toStdWString();
        HRESULT result = SHCreateItemFromParsingName(nativeParent.c_str(), nullptr, IID_PPV_ARGS(&parent));
        if (SUCCEEDED(result)) result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
        if (SUCCEEDED(result)) result = operation->SetOwnerWindow(lifetime->ownerHandle);
        if (SUCCEEDED(result)) result = operation->SetOperationFlags(finderFileOperationFlags | FOF_RENAMEONCOLLISION);
        if (SUCCEEDED(result)) result = operation->NewItem(parent.Get(), FILE_ATTRIBUTE_DIRECTORY, nativeName.c_str(), nullptr, sink.Get());
        if (SUCCEEDED(result)) result = operation->PerformOperations();
        if (!guard) return;
        const bool created = SUCCEEDED(result) && SUCCEEDED(sink->itemResult) && !sink->itemUrl.isEmpty();
        ShellFileOperations::TransferResult moved;
        if (created && !sources.isEmpty()) {
            const QString destination = QUrl(sink->itemUrl).toLocalFile();
            moved = ShellFileOperations::transfer(sources, destination, Qt::MoveAction,
                                                  reinterpret_cast<WId>(lifetime->ownerHandle));
            if (!moved.completed)
                QDir().rmdir(destination);
        }
        if (!guard) return;
        guard->m_commandPending = false;
        if (created)
            guard->notifyFilesChanged();
        if (!guard || !lifetime->owner || !lifetime->owner->isVisible()) return;
        if (created && (sources.isEmpty() || moved.completed))
            emit guard->folderCreated(QUrl::fromLocalFile(parentPath).toString(), sink->itemUrl);
        else if (!moved.error.isEmpty())
            emit guard->operationFailed(moved.error);
        else if (!created)
            emit guard->operationFailed(tr("无法创建文件夹。请检查位置和文件权限。"));
    });
    return true;
}

QString NativeShell::renameItem(const QString &value, const QString &newName)
{
    const QPointer<NativeShell> guard(this);
    if (!m_comInitialized || !m_window || !m_window->isVisible() || m_commandPending || newName.isEmpty()
        || newName == "." || newName == ".." || newName.contains('/') || newName.contains('\\')) return {};
    const auto sink = Microsoft::WRL::Make<FileOperationResultSink>();
    if (!sink) return {};
    auto lifetime = std::make_shared<FinderShellMenuSession>();
    if (!lifetime->comInitialized) return {};
    lifetime->owner = m_window;
    lifetime->ownerHandle = reinterpret_cast<HWND>(m_window->winId());
    const auto path = localPath(value).toStdWString();
    const auto name = newName.toStdWString();
    ComPtr<IShellItem> item;
    ComPtr<IFileOperation> operation;
    HRESULT result = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
    if (SUCCEEDED(result)) result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
    if (!guard) return {};
    m_commandPending = true;
    if (SUCCEEDED(result)) result = operation->SetOwnerWindow(lifetime->ownerHandle);
    if (SUCCEEDED(result)) result = operation->SetOperationFlags(finderFileOperationFlags);
    if (SUCCEEDED(result)) result = operation->RenameItem(item.Get(), name.c_str(), sink.Get());
    if (SUCCEEDED(result)) result = operation->PerformOperations();
    const QString renamedUrl = SUCCEEDED(result) && SUCCEEDED(sink->itemResult) ? sink->itemUrl : QString{};
    if (guard) {
        guard->m_commandPending = false;
        if (!renamedUrl.isEmpty()) guard->notifyFilesChanged();
    }
    return renamedUrl;
}

// Each browser window owns its compositor surfaces and Shell operation signals.
static const int nativeShellRegistration = qmlRegisterType<NativeShell>(
    "macdowsOS.Locations", 1, 0, "NativeShellBackend");
