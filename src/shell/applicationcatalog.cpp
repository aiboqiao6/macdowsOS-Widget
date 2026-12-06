#include "applicationcatalog.h"
#include "searchquery.h"
#include "shellpreferences.h"
#include <QCollator>
#include <QCoreApplication>
#include <QTimer>
#include <QProcess>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QDateTime>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QPointer>
#include <algorithm>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <propkey.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace {
QString normalized(const QString &path) { return QDir::cleanPath(path).toCaseFolded(); }
QString startupLink(const QString &id) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation))
        .filePath("Startup/macdowsOS-" +
                  QString(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256)
                              .toHex()
                              .left(20)) +
                  ".lnk");
}
QImage packagedIcon(const QString &name) {
    static const QList<QPair<QString, QString>> aliases = {
        {"explorer", "finder"},   {"资源管理器", "finder"},  {"finder", "finder"},
        {"edge", "edge"},         {"chatgpt", "chatgpt"},    {"launchpad", "launchpad"},
        {"启动台", "launchpad"},  {"设置", "settings"},      {"settings", "settings"},
        {"code", "vscode"},       {"chrome", "chrome"},      {"qq音乐", "music"},
        {"terminal", "terminal"}, {"powershell", "terminal"}};
    for (const auto &pair : aliases)
        if (name.contains(pair.first, Qt::CaseInsensitive))
            return QImage(":/desktop/" + pair.second + ".png");
    return {};
}
#ifdef Q_OS_WIN
QImage stockIcon(SHSTOCKICONID id) {
    SHSTOCKICONINFO stock{sizeof(stock)};
    if (FAILED(SHGetStockIconInfo(id, SHGSI_ICON | SHGSI_LARGEICON, &stock)) || !stock.hIcon)
        return {};
    const auto image = QImage::fromHICON(stock.hIcon);
    DestroyIcon(stock.hIcon);
    return image;
}

QImage itemIcon(IShellItem *item) {
    Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
    HBITMAP bitmap = nullptr;
    if (FAILED(item->QueryInterface(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->GetImage({128, 128}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap)) ||
        !bitmap)
        return {};
    const auto image = QImage::fromHBITMAP(bitmap);
    DeleteObject(bitmap);
    return image;
}

QString itemUserModelId(IShellItem *item) {
    Microsoft::WRL::ComPtr<IShellItem2> details;
    PWSTR identity = nullptr;
    if (FAILED(item->QueryInterface(IID_PPV_ARGS(&details))) ||
        FAILED(details->GetString(PKEY_AppUserModel_ID, &identity)))
        return {};
    const auto result = QString::fromWCharArray(identity);
    CoTaskMemFree(identity);
    return result;
}
#endif
} // namespace

QImage ApplicationCatalog::applicationPlaceholder() {
    static const QImage icon = [] {
#ifdef Q_OS_WIN
        if (const auto image = stockIcon(SIID_APPLICATION); !image.isNull())
            return image;
#endif
        return QImage(":/dock/launchpad.png");
    }();
    return icon;
}

bool ApplicationCatalog::isApplicationPlaceholder(const QImage &icon) {
    static const QImage document(":/desktop/application.png");
    if (icon.isNull() || icon == document || icon == applicationPlaceholder())
        return true;
#ifdef Q_OS_WIN
    static const QImage unassociated = stockIcon(SIID_DOCNOASSOC);
    static const QImage associated = stockIcon(SIID_DOCASSOC);
    if (icon == unassociated || icon == associated)
        return true;
#endif
    if (icon.hasAlphaChannel()) {
        const auto pixels = icon.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < pixels.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
            for (int x = 0; x < pixels.width(); ++x)
                if (qAlpha(row[x]))
                    return false;
        }
        return true;
    }
    return false;
}

QImage ApplicationCatalog::systemApplicationIcon(const QString &userModelId) {
#ifdef Q_OS_WIN
    if (userModelId.isEmpty())
        return {};
    const QString prefix = QStringLiteral("shell:AppsFolder\\");
    const QString path = userModelId.startsWith(prefix, Qt::CaseInsensitive) ? userModelId : prefix + userModelId;
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr,
                                             IID_PPV_ARGS(&item)))) {
        const auto image = itemIcon(item.Get());
        if (!isApplicationPlaceholder(image))
            return image;
    }
#else
    Q_UNUSED(userModelId);
#endif
    return {};
}

QString ApplicationCatalog::categoryFor(const QString &name) {
    const QList<QPair<QStringList, QString>> groups = {
        {{"studio", "code", "git", "python", "开发", "terminal", "powershell", "cmd", "qt",
          "docker"},
         "开发者工具"},
        {{"wechat", "微信", "qq", "telegram", "discord", "slack", "teams", "聊天"}, "社交"},
        {{"office", "word", "excel", "wps", "notion", "财务", "记账", "obsidian", "onenote"},
         "效率与财务"},
        {{"music", "音乐", "视频", "player", "steam", "game", "游戏", "spotify", "vlc"}, "娱乐"},
        {{"photo", "adobe", "photoshop", "figma", "设计", "画图", "blender", "剪辑", "paint"},
         "创意"},
        {{"edge", "chrome", "firefox", "浏览器", "reader", "pdf", "阅读", "news", "kindle"},
         "信息与阅读"},
        {{"7-zip", "设置", "管理", "工具", "explorer", "control", "清理", "finder", "calculator"},
         "工具"}};
    for (const auto &group : groups)
        for (const QString &word : group.first)
            if (name.contains(word, Qt::CaseInsensitive))
                return group.second;
    return QStringLiteral("其他");
}
DesktopApplication ApplicationCatalog::fromPath(const QString &source) {
    DesktopApplication app;
    QFileInfo info(source);
    app.id = QDir::cleanPath(source);
    app.name = info.completeBaseName();
    app.target = app.id;
    app.folder = info.isDir();
#ifdef Q_OS_WIN
    if (info.suffix().compare("lnk", Qt::CaseInsensitive) == 0) {
        Microsoft::WRL::ComPtr<IShellLinkW> link;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&link)))) {
            Microsoft::WRL::ComPtr<IPersistFile> persistence;
            if (SUCCEEDED(link.As(&persistence)) &&
                SUCCEEDED(
                    persistence->Load(reinterpret_cast<LPCWSTR>(source.utf16()), STGM_READ))) {
                wchar_t target[32768]{};
                WIN32_FIND_DATAW data{};
                if (SUCCEEDED(link->GetPath(target, 32768, &data, SLGP_RAWPATH)) && target[0])
                    app.target = QString::fromWCharArray(target);
            }
        }
    }
    const auto fileIcon = [](const QString &path) {
        SHFILEINFOW file{};
        const auto native = QDir::toNativeSeparators(path);
        if (!SHGetFileInfoW(reinterpret_cast<LPCWSTR>(native.utf16()), 0, &file, sizeof(file),
                            SHGFI_ICON | SHGFI_LARGEICON) || !file.hIcon)
            return QImage{};
        const auto icon = QImage::fromHICON(file.hIcon);
        DestroyIcon(file.hIcon);
        return icon;
    };
    app.icon = fileIcon(source);
    if (!app.folder && isApplicationPlaceholder(app.icon) && app.target != app.id)
        app.icon = fileIcon(app.target);
    if (!app.folder && (info.suffix().compare("lnk", Qt::CaseInsensitive) == 0)) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(source.utf16()), nullptr,
                                                 IID_PPV_ARGS(&item))))
            app.userModelId = itemUserModelId(item.Get());
    }
#endif
    const QImage custom = packagedIcon(app.name + " " + QFileInfo(app.target).completeBaseName());
    if (!custom.isNull()) {
        if (!isApplicationPlaceholder(app.icon))
            app.nativeIcon = app.icon;
        app.icon = custom.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (app.folder && app.icon.isNull())
        app.icon = QImage(":/desktop/folder.png");
    else if (!app.folder && isApplicationPlaceholder(app.icon))
        app.icon = applicationPlaceholder();
    app.category = categoryFor(app.name);
    return app;
}
QVector<DesktopApplication> ApplicationCatalog::scan(const QStringList &dirs,
                                                     bool includePackaged) {
#ifdef Q_OS_WIN
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct Cleanup {
        HRESULT hr;
        ~Cleanup() {
            if (SUCCEEDED(hr))
                CoUninitialize();
        }
    } cleanup{com};
#endif
    QVector<DesktopApplication> apps;
    QHash<QString, qsizetype> names;
    auto append = [&](DesktopApplication app) {
        const QString key = app.name.toCaseFolded();
        const auto position = names.constFind(key);
        if (position == names.cend()) {
            names.insert(key, apps.size());
            apps.append(std::move(app));
            return;
        }
        auto &existing = apps[*position];
        if (!existing.userModelId.isEmpty() && !app.userModelId.isEmpty()
            && existing.userModelId.compare(app.userModelId, Qt::CaseInsensitive) != 0)
            return;
        // Keep the shortcut's invocation and arguments when AppsFolder supplies its artwork.
        if (existing.userModelId.isEmpty())
            existing.userModelId = app.userModelId;
        if (isApplicationPlaceholder(existing.icon) && !isApplicationPlaceholder(app.icon)) {
            existing.icon = std::move(app.icon);
            existing.nativeIcon = std::move(app.nativeIcon);
        }
    };
    for (const QString &dir : dirs) {
        QDirIterator it(dir, {"*.lnk", "*.url", "*.appref-ms", "*.desktop"}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext() && apps.size() < 3000)
            append(fromPath(it.next()));
    }
#ifdef Q_OS_WIN
    Microsoft::WRL::ComPtr<IShellItem> folder;
    if (includePackaged && SUCCEEDED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, nullptr,
                                                               IID_PPV_ARGS(&folder)))) {
        Microsoft::WRL::ComPtr<IEnumShellItems> items;
        if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
            Microsoft::WRL::ComPtr<IShellItem> item;
            ULONG fetched = 0;
            while (items->Next(1, &item, &fetched) == S_OK && apps.size() < 3000) {
                PWSTR label = nullptr, parsing = nullptr;
                item->GetDisplayName(SIGDN_NORMALDISPLAY, &label);
                item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &parsing);
                if (label && parsing) {
                    DesktopApplication app;
                    app.name = QString::fromWCharArray(label);
                    app.id = QString::fromWCharArray(parsing);
                    app.target = app.id;
                    app.category = categoryFor(app.name);
                    PIDLIST_ABSOLUTE pidl = nullptr;
                    SHFILEINFOW file{};
                    if (SUCCEEDED(SHGetIDListFromObject(item.Get(), &pidl))) {
                        if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &file, sizeof(file),
                                           SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON)) {
                            app.icon = QImage::fromHICON(file.hIcon);
                            DestroyIcon(file.hIcon);
                        }
                        CoTaskMemFree(pidl);
                    }
                    app.userModelId = itemUserModelId(item.Get());
                    if (isApplicationPlaceholder(app.icon))
                        app.icon = itemIcon(item.Get());
                    QImage custom = packagedIcon(app.name);
                    if (!custom.isNull()) {
                        if (!isApplicationPlaceholder(app.icon))
                            app.nativeIcon = app.icon;
                        app.icon = custom.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    }
                    if (isApplicationPlaceholder(app.icon))
                        app.icon = applicationPlaceholder();
                    append(std::move(app));
                }
                CoTaskMemFree(label);
                CoTaskMemFree(parsing);
                item.Reset();
            }
        }
    }
#endif
    QCollator collator;
    collator.setNumericMode(true);
    std::sort(apps.begin(), apps.end(),
              [&](const auto &a, const auto &b) { return collator.compare(a.name, b.name) < 0; });
    return apps;
}
ApplicationCatalog::ApplicationCatalog(QObject *parent, bool autoScan, Launcher launcher)
    : QObject(parent), m_launcher(std::move(launcher)) {
    m_delay.setSingleShot(true);
    m_delay.setInterval(350);
    connect(&m_delay, &QTimer::timeout, this, &ApplicationCatalog::refresh);
    connect(&m_directories, &QFileSystemWatcher::directoryChanged, &m_delay,
            qOverload<>(&QTimer::start));
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        m_apps = m_scan.result();
        emit changed();
        if (m_rescan) {
            m_rescan = false;
            refresh();
        }
    });
    connect(&m_launchWorker, &QFutureWatcherBase::finished, this, [this] {
        const auto result = m_launchWorker.result();
        const auto request = m_activeLaunch;
        QPointer<ApplicationCatalog> alive(this);
        if (result.launched) {
            auto *prefs = ShellPreferences::instance();
            QStringList recent = prefs->value("shell/recent").toStringList();
            recent.removeAll(request.id);
            recent.prepend(request.id);
            while (recent.size() > 50)
                recent.removeLast();
            prefs->setValue("shell/recent", recent);
            if (!alive)
                return;
            emit launched(request.id);
            if (!alive)
                return;
        }
        if (!result.launched) {
            emit launchFailed(request.id);
            if (!alive)
                return;
        }
        if (!result.error.isEmpty()) {
            emit failed(result.error);
            if (!alive)
                return;
        }
        m_launchBusy = false;
        m_activeLaunch = {};
        startNextLaunch();
    });
    if (autoScan)
        QTimer::singleShot(0, this, &ApplicationCatalog::refresh);
}
ApplicationCatalog::~ApplicationCatalog() {
    // The reader captures paths by value and never accesses this object. Shell
    // icon handlers may stall, so closing a window must not join that reader.
    m_delay.stop();
    disconnect(&m_scan, nullptr, this, nullptr);
    m_scan.cancel();
    m_launchQueue.clear();
    disconnect(&m_launchWorker, nullptr, this, nullptr);
    m_launchWorker.cancel();
}
void ApplicationCatalog::refresh() {
    if (m_scan.isRunning()) {
        m_rescan = true;
        return;
    }
    QStringList dirs = QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
#ifdef Q_OS_WIN
    const QString global =
        qEnvironmentVariable("ProgramData") + "/Microsoft/Windows/Start Menu/Programs";
    if (QDir(global).exists() && !dirs.contains(global))
        dirs.append(global);
#endif
    for (const QString &dir : dirs)
        if (QDir(dir).exists() && !m_directories.directories().contains(dir))
            m_directories.addPath(dir);
    m_scan.setFuture(QtConcurrent::run([dirs] { return scan(dirs, true); }));
}
DesktopApplication ApplicationCatalog::application(const QString &id) const {
    if (id == "builtin:finder")
        return {id,
                QStringLiteral("macdowsOS Files"),
                id,
                QStringLiteral("工具"),
                QImage(":/desktop/finder.png"),
                false};
    if (id == "builtin:launchpad")
        return {id,
                QStringLiteral("App"),
                id,
                QStringLiteral("工具"),
                QImage(":/desktop/launchpad.png"),
                false};
    if (id == "builtin:settings")
        return {id,
                QStringLiteral("系统设置"),
                id,
                QStringLiteral("工具"),
                QImage(":/desktop/settings.png"),
                false};
    if (id == "builtin:trash")
        return {id,
                QStringLiteral("废纸篓"),
                "shell:RecycleBinFolder",
                QStringLiteral("工具"),
                QImage(":/desktop/trash.png"),
                true};
    for (const auto &app : m_apps)
        if (normalized(app.id) == normalized(id))
            return app;
    const QFileInfo file(id);
    if (file.exists()) {
        const QString key = normalized(id);
        const qint64 stamp = file.lastModified().toMSecsSinceEpoch();
        const auto cached = m_pathCache.constFind(key);
        if (cached != m_pathCache.cend() && cached->first == stamp)
            return cached->second;
        auto app = fromPath(id);
        if (m_pathCache.size() >= 256)
            m_pathCache.clear();
        m_pathCache.insert(key, {stamp, app});
        return app;
    }
    return {};
}
QVector<DesktopApplication> ApplicationCatalog::search(const QString &query,
                                                       const QString &category, int limit) const {
    return search(DesktopSearch::Query(query, DesktopSearch::Query::Syntax::ApplicationName), category, limit);
}

QVector<DesktopApplication> ApplicationCatalog::search(const DesktopSearch::Query &terms,
                                                       const QString &category, int limit) const {
    if (limit <= 0)
        return {};
    QVector<QPair<int, DesktopApplication>> matches;
    const auto overrides = ShellPreferences::instance()->value("shell/search/categories").toMap();
    for (auto app : m_apps) {
        app.category = overrides.value(app.id, app.category).toString();
        if (!category.isEmpty() && app.category != category)
            continue;
        int rank = terms.matchApplicationName(app.name);
        if (rank == DesktopSearch::NoMatch) {
            const QString alias = QFileInfo(app.target).completeBaseName();
            if (terms.matchApplicationName(alias) == DesktopSearch::NoMatch)
                continue;
            rank = int(DesktopSearch::WordPrefix) + 1;
        }
        matches.append({rank, std::move(app)});
        if (terms.isEmpty() && matches.size() == limit)
            break;
    }
    if (!terms.isEmpty()) {
        std::stable_sort(matches.begin(), matches.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
    }
    QVector<DesktopApplication> found;
    const auto count = qMin<qsizetype>(limit, matches.size());
    found.reserve(count);
    for (qsizetype i = 0; i < count; ++i)
        found.append(std::move(matches[i].second));
    return found;
}
bool ApplicationCatalog::launch(const QString &id, const QStringList &documents) {
    if (id.isEmpty() || id.contains(QChar::Null) || documents.size() > 256) {
        emit failed(QStringLiteral("无效的应用程序或文档打开请求"));
        return false;
    }
    if (id == QStringLiteral("builtin:finder")) {
        emit launchStarted(id);
        if (documents.isEmpty()) emit finderRequested({});
        else for (const auto &folder : documents) emit finderRequested(folder);
        return true;
    }
    if (id == QStringLiteral("builtin:trash")) {
        emit launchStarted(id);
        emit finderRequested(QStringLiteral("shell:RecycleBinFolder"));
        return true;
    }
    if (m_launchQueue.size() + int(m_launchBusy) >= 16) {
        emit failed(QStringLiteral("等待打开的项目过多，请稍后重试"));
        return false;
    }
    LaunchRequest request{id, QFileInfo(id).completeBaseName(), id, documents};
    if (id.startsWith("builtin:")) {
        emit failed(QStringLiteral("此项目需要在桌面中打开"));
        return false;
    } else {
        // The scan has already resolved these identities. Do not fetch an icon or
        // query a remote path on the GUI thread just to submit an open request.
        const auto key = normalized(id);
        for (const auto &app : m_apps)
            if (normalized(app.id) == key) {
                request.name = app.name;
                request.target = app.id; // Keep shortcut arguments and packaged-app identities.
                request.virtualTarget = app.id.startsWith("shell:") || app.id.startsWith("::{");
                break;
            }
    }
    m_launchQueue.enqueue(std::move(request));
    startNextLaunch();
    return true;
}
void ApplicationCatalog::startNextLaunch() {
    if (m_launchBusy || m_launchQueue.isEmpty())
        return;
    m_launchBusy = true;
    m_activeLaunch = m_launchQueue.dequeue();
    const auto request = m_activeLaunch;
    const auto launcher = m_launcher;
    const QPointer<ApplicationCatalog> alive(this);
    emit launchStarted(request.id);
    if (!alive)
        return;
    m_launchWorker.setFuture(QtConcurrent::run([request, launcher] {
        // No worker owns or calls back into the catalog. Destruction never joins
        // a shell handler, and queued requests have not started any side effects.
        try {
            return executeLaunch(request, launcher);
        } catch (...) {
            return LaunchResult{false, QStringLiteral("无法完成打开请求：%1").arg(request.name)};
        }
    }));
}
ApplicationCatalog::LaunchResult ApplicationCatalog::executeLaunch(const LaunchRequest &request,
                                                                  const Launcher &launcher) {
    const auto failure = [&] {
        return LaunchResult{false, QStringLiteral("Windows 无法打开 %1").arg(request.name)};
    };
    if (launcher)
        return launcher(request.target, request.documents) ? LaunchResult{true, {}} : failure();
    if (!request.virtualTarget && !QFileInfo::exists(request.target))
        return {false, QStringLiteral("应用程序或文件已经移走：%1").arg(request.id)};
#ifdef Q_OS_WIN
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct Cleanup {
        HRESULT result;
        ~Cleanup() { if (SUCCEEDED(result)) CoUninitialize(); }
    } cleanup{com};
    const auto quoteArgument = [](const QString &value) {
        QString argument(QLatin1Char('"'));
        int slashes = 0;
        for (const auto ch : QDir::toNativeSeparators(value)) {
            if (ch == QLatin1Char('\\')) {
                ++slashes;
                continue;
            }
            argument += QString(slashes * (ch == QLatin1Char('"') ? 2 : 1), QLatin1Char('\\'));
            slashes = 0;
            if (ch == QLatin1Char('"'))
                argument += QLatin1Char('\\');
            argument += ch;
        }
        argument += QString(slashes * 2, QLatin1Char('\\'));
        argument += QLatin1Char('"');
        return argument;
    };
    const auto open = [&](const QString &parameters) {
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        // Error UI belongs to our notification layer. NOASYNC keeps this worker
        // and its COM apartment alive until shell/DDE submission has completed.
        info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        info.lpVerb = L"open";
        info.lpFile = reinterpret_cast<LPCWSTR>(request.target.utf16());
        info.lpParameters = parameters.isEmpty() ? nullptr
                                                : reinterpret_cast<LPCWSTR>(parameters.utf16());
        info.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&info) != FALSE;
    };
    if (request.documents.isEmpty())
        return open({}) ? LaunchResult{true, {}} : failure();
    bool anyOpened = false;
    QStringList rejected;
    for (const auto &document : request.documents) {
        if (!document.isEmpty() && !document.contains(QChar::Null) &&
            QFileInfo::exists(document) && open(quoteArgument(document)))
            anyOpened = true;
        else if (rejected.size() < 3)
            rejected.append(QDir::toNativeSeparators(document));
    }
    return {anyOpened, rejected.isEmpty() ? QString{}
                         : QStringLiteral("部分项目无法用 %1 打开：%2")
                               .arg(request.name, rejected.join(QStringLiteral("、")))};
#else
    return QDesktopServices::openUrl(QUrl::fromLocalFile(request.target))
               ? LaunchResult{true, {}} : failure();
#endif
}
bool ApplicationCatalog::loginStartup(const QString &id) const {
    return QFileInfo::exists(startupLink(id));
}
bool ApplicationCatalog::setLoginStartup(const QString &id, bool enabled) {
    const auto app = application(id);
    if (app.id.isEmpty() || app.folder || id.startsWith("builtin:"))
        return false;
    const QString destination = startupLink(id);
    if (!enabled)
        return !QFileInfo::exists(destination) || QFile::remove(destination);
#ifdef Q_OS_WIN
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&link)))) {
        link->SetPath(reinterpret_cast<LPCWSTR>(app.id.utf16()));
        Microsoft::WRL::ComPtr<IPersistFile> file;
        if (SUCCEEDED(link.As(&file)) && QDir().mkpath(QFileInfo(destination).absolutePath()))
            ok = SUCCEEDED(file->Save(reinterpret_cast<LPCWSTR>(destination.utf16()), TRUE));
    }
    if (SUCCEEDED(hr))
        CoUninitialize();
    if (!ok)
        emit failed(QStringLiteral("无法创建登录启动快捷方式"));
    return ok;
#else
    return false;
#endif
}
bool ApplicationCatalog::createDockShortcut(const QString &source, const QString &directory) {
#ifdef Q_OS_WIN
    const QFileInfo info(source);
    const QDir destination(directory);
    if (!info.isAbsolute() || !info.exists() || !destination.exists()
        || normalized(source) == normalized(directory))
        return false;

    const auto name = info.isDir() ? info.fileName() : info.completeBaseName();
    QTemporaryDir pending(destination.filePath(QStringLiteral(".dock-XXXXXX")));
    if (!pending.isValid())
        return false;
    const auto staging = pending.filePath(QStringLiteral("shortcut.lnk"));

    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool saved = [&] {
        Microsoft::WRL::ComPtr<IShellLinkW> link;
        Microsoft::WRL::ComPtr<IPersistFile> file;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))
            || FAILED(link.As(&file)))
            return false;
        const auto path = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
        const HRESULT configured = !info.isDir() && info.suffix().compare("lnk", Qt::CaseInsensitive) == 0
            ? file->Load(path.c_str(), STGM_READ) : link->SetPath(path.c_str());
        return SUCCEEDED(configured) &&
            SUCCEEDED(file->Save(QDir::toNativeSeparators(staging).toStdWString().c_str(), TRUE));
    }();
    if (SUCCEEDED(apartment))
        CoUninitialize();
    if (!saved)
        return false;

    for (int number = 1; number <= 999; ++number) {
        const auto filename = number == 1 ? name : QStringLiteral("%1 (%2)").arg(name).arg(number);
        const auto target = destination.filePath(filename + QStringLiteral(".lnk"));
        if (QFile::rename(staging, target))
            return true;
        if (!QFileInfo::exists(target))
            break;
    }
#else
    Q_UNUSED(source);
    Q_UNUSED(directory);
#endif
    return false;
}

QString ApplicationCatalog::iCloudDriveFolder() {
    const auto home = QDir::home();
    for (const auto *name : {"iCloud Drive", "iCloudDrive"}) {
        const auto path = home.filePath(QString::fromLatin1(name));
        if (QFileInfo(path).isDir())
            return path;
    }
    return {};
}

QString ApplicationCatalog::filesExecutable() {
    const auto name = QStringLiteral("macdowsOS Files.exe");
    const QString configured = qEnvironmentVariable("MACDOWSOS_FILES_EXE");
    if (!configured.isEmpty()) {
        const QFileInfo executable(configured);
        return executable.isAbsolute() && executable.isFile() ? executable.absoluteFilePath() : QString{};
    }

    QDir directory(QCoreApplication::applicationDirPath());
    const QFileInfo adjacent(directory.filePath(name));
    if (adjacent.isFile()) return adjacent.absoluteFilePath();
    const auto installed = QStandardPaths::findExecutable(name);
    if (!installed.isEmpty()) return installed;

    // Developer builds use the sibling repository's Release output.
    for (int depth = 0; depth <= 5; ++depth) {
        const QFileInfo sibling(directory.filePath(QStringLiteral("macdowsOS Files/x64/Release/") + name));
        if (sibling.isFile()) return sibling.absoluteFilePath();
        if (!directory.cdUp()) break;
    }
    return {};
}

bool ApplicationCatalog::launchFiles(const QStringList &arguments) {
    const auto program = filesExecutable();
    return !program.isEmpty() && QProcess::startDetached(program, arguments);
}

void ApplicationCatalog::reveal(const QString &id) {
    const auto app = application(id);
    const QFileInfo target(app.target.startsWith(QStringLiteral("::{")) ? app.id : app.target);
    if (target.exists() && launchFiles({QStringLiteral("--reveal"), target.absoluteFilePath()}))
        return;
    emit failed(QStringLiteral("无法在 macdowsOS Files 中定位：%1").arg(app.name));
}
