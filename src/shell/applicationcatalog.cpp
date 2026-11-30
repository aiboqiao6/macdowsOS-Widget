#include "applicationcatalog.h"
#include "shellpreferences.h"
#include "finder/FileLocations.h"
#include <QCollator>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFileInfo>
#include <QDateTime>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QPointer>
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
} // namespace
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
    SHFILEINFOW file{};
    if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(source.utf16()), 0, &file, sizeof(file),
                       SHGFI_ICON | SHGFI_LARGEICON)) {
        app.icon = QImage::fromHICON(file.hIcon);
        DestroyIcon(file.hIcon);
    }
#endif
    const QImage custom = packagedIcon(app.name + " " + QFileInfo(app.target).completeBaseName());
    if (!custom.isNull()) {
        app.nativeIcon = app.icon;
        app.icon = custom.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (app.icon.isNull())
        app.icon = QImage(app.folder ? ":/desktop/folder.png" : ":/desktop/application.png");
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
    QSet<QString> names;
    auto append = [&](DesktopApplication app) {
        const QString key = app.name.toCaseFolded();
        if (!names.contains(key)) {
            names.insert(key);
            apps.append(std::move(app));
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
                    QImage custom = packagedIcon(app.name);
                    if (!custom.isNull()) {
                        app.nativeIcon = app.icon;
                        app.icon = custom.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    }
                    if (app.icon.isNull())
                        app.icon = QImage(":/desktop/application.png");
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
                QStringLiteral("Finder"),
                id,
                QStringLiteral("工具"),
                QImage(":/desktop/finder.png"),
                false};
    if (id == "builtin:launchpad")
        return {id,
                QStringLiteral("启动台"),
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
    const QStringList words = query.trimmed().split(' ', Qt::SkipEmptyParts);
    QVector<DesktopApplication> found;
    const auto overrides = ShellPreferences::instance()->value("shell/search/categories").toMap();
    for (auto app : m_apps) {
        app.category = overrides.value(app.id, app.category).toString();
        if (!category.isEmpty() && app.category != category)
            continue;
        bool match = true;
        for (const QString &word : words)
            if (!(app.name + " " + app.target).contains(word, Qt::CaseInsensitive)) {
                match = false;
                break;
            }
        if (match) {
            found.append(app);
            if (found.size() >= limit)
                break;
        }
    }
    return found;
}
bool ApplicationCatalog::launch(const QString &id, const QStringList &documents) {
    if (id.isEmpty() || id.contains(QChar::Null) || documents.size() > 256) {
        emit failed(QStringLiteral("无效的应用程序或文档打开请求"));
        return false;
    }
    if (id == QStringLiteral("builtin:finder")) {
        if (documents.isEmpty()) emit finderRequested({});
        else for (const auto &folder : documents) emit finderRequested(folder);
        return true;
    }
    if (id == QStringLiteral("builtin:trash")) {
        emit finderRequested(FileLocations::trashUrl());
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
void ApplicationCatalog::reveal(const QString &id) {
    const auto app = application(id);
#ifdef Q_OS_WIN
    const QString target = app.target.startsWith("::{") ? app.id : app.target;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(target.utf16()), nullptr, &pidl, 0,
                                     nullptr))) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        CoTaskMemFree(pidl);
    } else
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(target).absolutePath()));
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(app.target).absolutePath()));
#endif
}


