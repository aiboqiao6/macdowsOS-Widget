#include "FileLocations.h"
#include "app/appsettings.h"
#include "shell/shellpreferences.h"
#include <QSet>

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QClipboard>
#include <QQmlEngine>
#include <QJSEngine>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QProcess>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>
#include <QLocale>
#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>

QVariantMap FileLocations::fileInfo(const QString &value) const
{
    const QUrl url(value);
    const QFileInfo info(url.isLocalFile() ? url.toLocalFile() : value);
    if (!info.exists()) return {};
    const auto path = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
    SHFILEINFOW shellInfo = {};
    SHGetFileInfoW(path.c_str(), 0, &shellInfo, sizeof(shellInfo), SHGFI_TYPENAME);
    const auto date = [](const QDateTime &value) {
        return value.isValid() ? QLocale(QLocale::Chinese, QLocale::China).toString(value, QStringLiteral("yyyy年M月d日 dddd HH:mm")) : QStringLiteral("—");
    };
    QString app;
    if (!info.isDir() && !info.suffix().isEmpty()) {
        const std::wstring extension = (QStringLiteral(".") + info.suffix()).toStdWString();
        wchar_t name[1024] = {};
        DWORD length = 1024;
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYAPPNAME, extension.c_str(), nullptr, name, &length)))
            app = QString::fromWCharArray(name);
    }
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return {{"path", QUrl::fromLocalFile(info.absoluteFilePath()).toString()},
            {"parentUrl", QUrl::fromLocalFile(info.absolutePath() + '/').toString()},
            {"name", info.fileName()}, {"kind", QString::fromWCharArray(shellInfo.szTypeName)},
            {"directory", info.isDir()}, {"bytes", info.size()},
            {"size", info.isDir() ? QStringLiteral("—") : QLocale().formattedDataSize(info.size())},
            {"location", QDir::toNativeSeparators(info.absolutePath())},
            {"created", date(info.birthTime())}, {"modified", date(info.lastModified())},
            {"accessed", date(info.lastRead())}, {"application", app},
            {"readOnly", attributes != INVALID_FILE_ATTRIBUTES && bool(attributes & FILE_ATTRIBUTE_READONLY)},
            {"hidden", info.isHidden()}, {"readable", info.isReadable()}, {"writable", info.isWritable()}};
}

namespace {
// Keep each sidebar entry in one QVariantMap so the C++ model and QML
// delegate share the same role names and do not need parallel structures.
QVariantMap item(const QString &name, const QString &path, const QString &icon, const QString &section,
                const QVariantMap &extra = {})
{
    QVariantMap result = extra;
    result.insert(QStringLiteral("name"), name);
    result.insert(QStringLiteral("path"), QUrl::fromLocalFile(path).toString());
    result.insert(QStringLiteral("icon"), icon);
    result.insert(QStringLiteral("section"), section);
    return result;
}
}

namespace {
QString favoriteKey(const QString &value)
{
    const QUrl url(value);
    if (!url.isLocalFile()) return {};
    const QFileInfo info(url.toLocalFile());
    const QString canonical = info.canonicalFilePath();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical).toCaseFolded();
}
}

FileLocations::FileLocations(QObject *parent)
    : QAbstractListModel(parent),
      m_discoveredLocations(discoverLocations()),
      m_locations(m_discoveredLocations)
{
    QVariantList defaults;
    for (const auto &entry : m_locations)
        if (entry.toMap().value(QStringLiteral("section")).toString() == QStringLiteral("个人收藏")) defaults.append(entry);
    AppSettings settings;
    const QVariant saved = settings.value(QStringLiteral("finder/sidebarFavorites"));
    QVariantList favorites;
    bool valid = saved.isValid() && saved.metaType().id() == QMetaType::QVariantList;
    QSet<QString> seen;
    const auto stored = saved.toList();
    if (stored.size() > 256) valid = false;
    if (valid) for (const auto &entry : stored) {
        const auto map = entry.toMap();
        const QString value = map.value(QStringLiteral("path")).toString();
        const QString key = favoriteKey(value);
        if (key.isEmpty() || seen.contains(key)) { valid = false; break; }
        seen.insert(key);
        const auto info = QFileInfo(QUrl(value).toLocalFile());
        QVariantMap favorite = item(info.fileName().isEmpty() ? QDir::toNativeSeparators(info.absoluteFilePath()) : info.fileName(),
            info.absoluteFilePath(), QStringLiteral("folder"), QStringLiteral("个人收藏"));
        // Standard locations retain their localized names and icons.
        for (const auto &standard : defaults)
            if (favoriteKey(standard.toMap().value(QStringLiteral("path")).toString()) == key) { favorite = standard.toMap(); break; }
        favorites.append(favorite);
    }
    applyFavorites(valid ? favorites : defaults);
}

void FileLocations::applyFavorites(const QVariantList &favorites)
{
    QVariantList other, result;
    for (const auto &entry : m_locations) {
        const auto section = entry.toMap().value(QStringLiteral("section")).toString();
        if (section.isEmpty()) result.append(entry);
        else if (section != QStringLiteral("个人收藏")) other.append(entry);
    }
    beginResetModel();
    m_favorites = favorites;
    for (qsizetype i = 0; i < favorites.size(); ++i) {
        auto entry = favorites[i].toMap();
        entry.insert(QStringLiteral("favorite"), true);
        entry.insert(QStringLiteral("favoriteIndex"), int(i));
        result.append(entry);
    }
    result.append(other);
    m_locations = result;
    endResetModel();
    emit favoritesChanged();
}

bool FileLocations::saveFavorites(const QVariantList &favorites)
{
    QVariantList stored;
    for (const auto &entry : favorites) stored.append(QVariantMap{{QStringLiteral("path"), entry.toMap().value(QStringLiteral("path"))}});
    AppSettings settings;
    settings.setValue(QStringLiteral("finder/sidebarFavorites"), stored);
    const bool saved = settings.sync();
    // AppSettings keeps failed writes queued for retry; reflect that same state.
    applyFavorites(favorites);
    if (!saved) emit operationFailed(QStringLiteral("收藏顺序已更新，但配置尚未写入磁盘，应用将重试保存。"));
    return saved;
}

int FileLocations::favoriteIndex(const QString &value) const
{
    const auto key = favoriteKey(value);
    if (key.isEmpty()) return -1;
    for (qsizetype i = 0; i < m_favorites.size(); ++i)
        if (favoriteKey(m_favorites[i].toMap().value(QStringLiteral("path")).toString()) == key) return int(i);
    return -1;
}

bool FileLocations::addFavorite(const QString &value)
{
    return addFavorites({value});
}

bool FileLocations::addFavorites(const QStringList &values)
{
    if (values.isEmpty() || values.size() > 256) return false;
    auto next = m_favorites;
    QSet<QString> keys;
    for (const auto &favorite : next) keys.insert(favoriteKey(favorite.toMap().value(QStringLiteral("path")).toString()));
    for (const auto &value : values) {
        const QString folder = normalizeFolder(value);
        if (folder.isEmpty()) { emit operationFailed(QStringLiteral("此文件夹不可用，无法加入个人收藏。")); return false; }
        const auto key = favoriteKey(folder);
        if (keys.contains(key)) continue;
        if (next.size() >= 256) { emit operationFailed(QStringLiteral("个人收藏数量已达上限。")); return false; }
        keys.insert(key);
        next.append(item(labelForUrl(QUrl(folder)), QUrl(folder).toLocalFile(), QStringLiteral("folder"), QStringLiteral("个人收藏")));
    }
    return next == m_favorites || saveFavorites(next);
}

bool FileLocations::removeFavorite(const QString &value)
{
    const int index = favoriteIndex(value);
    if (index < 0) return false;
    auto next = m_favorites;
    next.removeAt(index);
    return saveFavorites(next);
}

bool FileLocations::moveFavorite(const QString &value, int destination)
{
    const int index = favoriteIndex(value);
    if (index < 0 || destination < 0 || destination >= m_favorites.size()) return false;
    if (index == destination) return true;
    auto next = m_favorites;
    next.move(index, destination);
    return saveFavorites(next);
}

QVariantList FileLocations::discoverLocations() const
{
    QVariantList result;

    const QString recent = recentUrl();
    if (!recent.isEmpty())
        result << item(QStringLiteral("\u6700\u8FD1\u4F7F\u7528"), QUrl(recent).toLocalFile(), QStringLiteral("recent"), QString());
    const QString shared = qEnvironmentVariable("PUBLIC");
    if (!shared.isEmpty() && QDir(shared).exists())
        result << item(QStringLiteral("\u5171\u4EAB"), shared, QStringLiteral("people"), QString());

    // Personal locations come from Windows' standard user folders. Missing
    // folders are skipped so the sidebar reflects the current machine.
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    if (!home.isEmpty() && QDir(home).exists())
        result << item(QStringLiteral("\u4E3B\u6587\u4EF6\u5939"), home, QStringLiteral("home"), QStringLiteral("\u4E2A\u4EBA\u6536\u85CF"));

    const auto addFolder = [&result](const QString &name, QStandardPaths::StandardLocation location,
                                     const QString &icon) {
        const QString path = QStandardPaths::writableLocation(location);
        if (!path.isEmpty() && QDir(path).exists())
            result << item(name, path, icon, QStringLiteral("\u4E2A\u4EBA\u6536\u85CF"));
    };
    addFolder(QStringLiteral("\u684C\u9762"), QStandardPaths::DesktopLocation, QStringLiteral("desktop"));
    addFolder(QStringLiteral("\u6587\u7A3F"), QStandardPaths::DocumentsLocation, QStringLiteral("document"));
    addFolder(QStringLiteral("Downloads"), QStandardPaths::DownloadLocation, QStringLiteral("download"));
    addFolder(QStringLiteral("\u5F71\u7247"), QStandardPaths::MoviesLocation, QStringLiteral("video"));
    addFolder(QStringLiteral("\u97F3\u4E50"), QStandardPaths::MusicLocation, QStringLiteral("music"));
    addFolder(QStringLiteral("\u56FE\u7247"), QStandardPaths::PicturesLocation, QStringLiteral("picture"));

    auto computer = item(tr("电脑"), {}, QStringLiteral("computer"), QStringLiteral("位置"));
    computer.insert(QStringLiteral("path"), computerUrl());
    result << computer;
    result += volumeLocations();
    return result;
}

QVariantList FileLocations::volumeLocations()
{
    QVariantList result;
    // Volumes are discovered at runtime instead of being hard-coded. This
    // keeps USB and secondary drives in sync with the Windows file manager.
    for (const QFileInfo &drive : QDir::drives()) {
        const QString root = QDir::cleanPath(drive.absoluteFilePath());
        QStorageInfo storage(root);
        QString volumeName = storage.isValid() ? storage.displayName() : QString();
        if (volumeName.isEmpty()) volumeName = root;
        const QString driveLetter = root.left(2).toUpper();
        if (!volumeName.contains(driveLetter, Qt::CaseInsensitive))
            volumeName += QStringLiteral(" (") + driveLetter + QStringLiteral(")");
        QVariantMap extra;
        if (storage.isValid()) {
            extra.insert(QStringLiteral("totalBytes"), static_cast<qlonglong>(storage.bytesTotal()));
            extra.insert(QStringLiteral("freeBytes"), static_cast<qlonglong>(storage.bytesAvailable()));
        }
        result << item(volumeName, root, QStringLiteral("drive"), QStringLiteral("\u4F4D\u7F6E"), extra);
    }
    return result;
}

QAbstractListModel *FileLocations::sidebarModel()
{
    return this;
}

int FileLocations::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_locations.size();
}

QVariant FileLocations::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_locations.size())
        return {};
    const QVariantMap values = m_locations.at(index.row()).toMap();
    // Role numbers are intentionally stable: QML consumes the names returned
    // by roleNames(), while Qt's display role remains useful to diagnostics.
    switch (role) {
    case Qt::DisplayRole:
    case Qt::UserRole + 1: return values.value(QStringLiteral("name"));
    case Qt::UserRole + 2: return values.value(QStringLiteral("path"));
    case Qt::UserRole + 3: return values.value(QStringLiteral("icon"));
    case Qt::UserRole + 4: return values.value(QStringLiteral("section"));
    case Qt::UserRole + 5: return values.value(QStringLiteral("totalBytes"));
    case Qt::UserRole + 6: return values.value(QStringLiteral("freeBytes"));
    case Qt::UserRole + 7: return values.value(QStringLiteral("favorite"), false);
    case Qt::UserRole + 8: return values.value(QStringLiteral("favoriteIndex"), -1);
    default: return {};
    }
}

QHash<int, QByteArray> FileLocations::roleNames() const
{
    return {{Qt::UserRole + 1, "name"}, {Qt::UserRole + 2, "path"}, {Qt::UserRole + 3, "icon"},
            {Qt::UserRole + 4, "section"}, {Qt::UserRole + 5, "totalBytes"}, {Qt::UserRole + 6, "freeBytes"},
            {Qt::UserRole + 7, "favorite"}, {Qt::UserRole + 8, "favoriteIndex"}};
}

QVariantList FileLocations::sidebarLocations() const
{
    return m_locations;
}

QString FileLocations::navigationLocation(const QString &icon) const
{
    for (const auto &entry : m_discoveredLocations) {
        const auto location = entry.toMap();
        if (location.value(QStringLiteral("icon")).toString() == icon)
            return location.value(QStringLiteral("path")).toString();
    }
    return {};
}

QString FileLocations::homeUrl() const
{
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return QUrl::fromLocalFile(home).toString();
}

namespace {
int recentFolderLimit(const AppSettings &settings)
{
    constexpr int defaultLimit = 10;
    bool valid = false;
    const int limit = settings.value(QStringLiteral("finder/recentFoldersLimit"), defaultLimit)
                          .toInt(&valid);
    return valid && limit >= 0 ? limit : defaultLimit;
}
}

QStringList FileLocations::recentFolders() const
{
    const AppSettings settings;
    return settings.value(QStringLiteral("finder/recentFolders")).toStringList()
        .mid(0, recentFolderLimit(settings));
}

QString FileLocations::recentFolderLabel(const QUrl &url) const
{
    const QString path = url.toString();
    for (const auto &location : m_locations) {
        const QVariantMap entry = location.toMap();
        if (entry.value(QStringLiteral("path")).toString() == path)
            return entry.value(QStringLiteral("name")).toString();
    }
    const QString name = url.fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(url.toLocalFile()) : name;
}

namespace {
constexpr qsizetype folderSuggestionLimit = 12;

QVariantMap folderSuggestion(const QString &name, const QString &path, const QString &completion = {})
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("path"), QDir::toNativeSeparators(path)},
            {QStringLiteral("completion"), completion}};
}

QVariantMap completeFolderPath(const QString &input, const QString &base, bool resolveOnly)
{
    QString path = QDir::fromNativeSeparators(input);
    const bool fileUrl = path.startsWith(QLatin1String("file:"), Qt::CaseInsensitive);
    if (fileUrl) {
        const QUrl url(input, QUrl::StrictMode);
        if (!url.isLocalFile() || !url.isValid() || url.hasQuery() || url.hasFragment())
            return {};
        path = url.toLocalFile();
    }
    if (path == QStringLiteral("~") || path.startsWith(QLatin1String("~/")))
        path.replace(0, 1, QDir::homePath());
    const bool bareDrive = path.size() == 2 && path.front().isLetter() && path.back() == QLatin1Char(':');
    if (bareDrive)
        path.append(QLatin1Char('/'));
    if (QDir::isRelativePath(path))
        path = QDir(base).filePath(path);

    const QString exact = FileLocations::normalizeFolder(QUrl::fromLocalFile(path).toString());
    QVariantList suggestions;
    if (!resolveOnly) {
        if (!exact.isEmpty() && !path.endsWith(QLatin1Char('/'))) {
            const QString name = QFileInfo(QUrl(exact).toLocalFile()).fileName();
            suggestions.append(folderSuggestion(name.isEmpty() ? path : name, path));
        }

        const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
        const QString parent = FileLocations::normalizeFolder(QUrl::fromLocalFile(path.left(slash + 1)).toString());
        const QString prefix = path.mid(slash + 1);
        if (!parent.isEmpty()) {
            const QDir folder(QUrl(parent).toLocalFile());
            const auto names = folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                                                QDir::Name | QDir::IgnoreCase);
            for (const QString &name : names) {
                if (name.startsWith(prefix, Qt::CaseInsensitive)
                    && (exact.isEmpty() || name.compare(prefix, Qt::CaseInsensitive) != 0)) {
                    QString completion = name.mid(prefix.size());
                    if (fileUrl)
                        completion = QString::fromLatin1(QUrl::toPercentEncoding(completion));
                    if (bareDrive)
                        completion.prepend(fileUrl ? QLatin1Char('/') : QLatin1Char('\\'));
                    suggestions.append(folderSuggestion(name, folder.filePath(name), completion));
                }
                if (suggestions.size() == folderSuggestionLimit)
                    break;
            }
        }
    }
    return {{QStringLiteral("exact"), exact}, {QStringLiteral("suggestions"), suggestions}};
}
}

void FileLocations::queryFolders(const QString &text, const QString &base, bool resolveOnly,
                                 QObject *recipient, int revision)
{
    if (!recipient)
        return;

    const QString input = text.trimmed();
    if (input.isEmpty() || input.size() > 4096 || input.contains(QChar::Null)) {
        QVariantList suggestions;
        if (input.isEmpty() && !resolveOnly) {
            for (const QString &path : recentFolders().mid(0, folderSuggestionLimit)) {
                const QUrl url(path);
                if (url.isLocalFile())
                    suggestions.append(folderSuggestion(recentFolderLabel(url), url.toLocalFile()));
            }
        }
        emit folderQueryFinished(recipient, revision, {{QStringLiteral("suggestions"), suggestions}});
        return;
    }

    const QString basePath = QUrl(base).toLocalFile();
    auto *watcher = new QFutureWatcher<QVariantMap>(recipient);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, receiver = QPointer<QObject>(recipient), revision] {
        const QVariantMap result = watcher->result();
        watcher->deleteLater();
        if (receiver)
            emit folderQueryFinished(receiver, revision, result);
    });
    watcher->setFuture(QtConcurrent::run([input, basePath, resolveOnly] {
        return completeFolderPath(input, basePath.isEmpty() ? QDir::homePath() : basePath, resolveOnly);
    }));
}

void FileLocations::rememberFolder(const QString &path)
{
    if (!QUrl(path).isLocalFile())
        return;

    AppSettings settings;
    const auto key = QStringLiteral("finder/recentFolders");
    const QStringList stored = settings.value(key).toStringList();
    QStringList folders = stored;
    folders.removeIf([&path](const QString &folder) {
        return folder.compare(path, Qt::CaseInsensitive) == 0;
    });
    folders.prepend(path);
    folders = folders.mid(0, recentFolderLimit(settings));
    if (folders != stored)
        settings.setValue(key, folders);
}

void FileLocations::clearRecentFolders()
{
    AppSettings settings;
    if (!settings.value(QStringLiteral("finder/recentFolders")).toStringList().isEmpty())
        settings.setValue(QStringLiteral("finder/recentFolders"), QStringList{});
}

QString FileLocations::normalizeFolder(const QString &value)
{
    const QString text = value.trimmed();
    if (text.isEmpty()) return {};
    if (text == computerUrl() || text == trashUrl()) return text;
    const QUrl candidate(text);
    const QString localPath = candidate.isLocalFile() ? candidate.toLocalFile() : QDir::fromNativeSeparators(text);
    QFileInfo info(QDir::cleanPath(localPath));
    if (info.isShortcut()) {
        const QString target = info.symLinkTarget();
        if (target.isEmpty()) return {};
        info.setFile(target);
    }
    if (!info.exists() || !info.isDir()) return {};
    return QUrl::fromLocalFile(info.absoluteFilePath()).toString();
}

QString FileLocations::iCloudDriveFolder()
{
    const QDir home = QDir::home();
    for (const auto *name : {"iCloud Drive", "iCloudDrive"}) {
        const QString path = home.filePath(QString::fromLatin1(name));
        if (QFileInfo(path).isDir())
            return path;
    }
    return {};
}

QString FileLocations::computerUrl()
{
    return QStringLiteral("computer:/");
}

QString FileLocations::trashUrl()
{
    return QStringLiteral("trash:/");
}

QString FileLocations::defaultWindowUrl() const
{
    const auto selection = ShellPreferences::instance()->value(QStringLiteral("finder/newWindowTarget"), 0);
    const QUrl customFolder(selection.toString());
    if (customFolder.isLocalFile()) {
        const QString target = normalizeFolder(customFolder.toString());
        return target.isEmpty() ? homeUrl() : target;
    }

    QString target;
    switch (selection.toInt()) {
    case 1:
        return homeUrl();
    case 2:
        target = normalizeFolder(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
        break;
    case 3:
        target = normalizeFolder(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        break;
    case 4:
        return computerUrl();
    default:
        target = recentUrl();
        break;
    }
    return target.isEmpty() ? homeUrl() : target;
}

QString FileLocations::recentUrl() const
{
    const QString roaming = qEnvironmentVariable("APPDATA");
    return roaming.isEmpty() ? QString() : normalizeFolder(roaming + QStringLiteral("/Microsoft/Windows/Recent"));
}

QString FileLocations::nativePath(const QString &value) const
{
    const QUrl url(value);
    return QDir::toNativeSeparators(url.isLocalFile() ? url.toLocalFile() : value);
}

QString FileLocations::enclosingFolder(const QUrl &url) const
{
    if (!url.isLocalFile())
        return {};
    return normalizeFolder(QFileInfo(url.toLocalFile()).absolutePath());
}

QString FileLocations::parentFolder(const QString &value) const
{
    const QString normalized = normalizeFolder(value);
    if (normalized.isEmpty() || normalized == computerUrl() || normalized == trashUrl()) return normalized;
    QDir directory(QUrl(normalized).toLocalFile());
    if (!directory.cdUp()) return computerUrl();
    return QUrl::fromLocalFile(directory.absolutePath()).toString();
}

QString FileLocations::labelForUrl(const QUrl &url) const
{
    const QString normalized = normalizeFolder(url.toString());
    if (normalized == computerUrl())
        return QStringLiteral("电脑");
    if (normalized == trashUrl())
        return QStringLiteral("废纸篓");
    for (const QVariant &location : m_locations) {
        const QVariantMap values = location.toMap();
        if (values.value(QStringLiteral("path")).toString() == normalized)
            return values.value(QStringLiteral("name")).toString();
    }
    const QFileInfo info(url.toLocalFile());
    if (info.fileName().isEmpty()) return QDir::toNativeSeparators(info.absoluteFilePath());
    return info.fileName();
}

void FileLocations::copyPathsToClipboard(const QStringList &values) const
{
    QStringList paths;
    for (const auto &value : values)
        if (QUrl(value).isLocalFile())
            paths.append(nativePath(value));
    if (!paths.isEmpty())
        QGuiApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
}

void FileLocations::copyToClipboard(const QString &text) const
{
    if (!QGuiApplication::clipboard())
        return;

    // QML uses file:/// URLs for navigation; users expect a native Windows
    // path when copying from the context menu.
    const QUrl candidate(text);
    const QString clipboardText = candidate.isLocalFile()
        ? QDir::toNativeSeparators(candidate.toLocalFile())
        : text;
    QGuiApplication::clipboard()->setText(clipboardText);
}

bool FileLocations::revealInFileManager(const QString &value) const
{
    const QUrl candidate(value);
    const QString localPath = candidate.isLocalFile() ? candidate.toLocalFile() : QDir::fromNativeSeparators(value);
    const QFileInfo info(localPath);
    if (!info.exists())
        return false;

    // Explorer opens the directory itself for folders and the containing
    // directory for regular files.
    const QString folder = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    // Launch Explorer explicitly: the default folder verb may point back to us.
    const QString explorer = qEnvironmentVariable("WINDIR") + QStringLiteral("/explorer.exe");
    return QProcess::startDetached(explorer, {QDir::toNativeSeparators(folder)});
}

// Register once during static initialization so every QML component can use
// `import macdowsOS.Locations 1.0` without manually passing an object around.
static const int fileLocationsRegistration = [] {
    qmlRegisterSingletonType<FileLocations>("macdowsOS.Locations", 1, 0, "FileLocations",
        [](QQmlEngine *, QJSEngine *) -> QObject * { return new FileLocations; });
    return 0;
}();
