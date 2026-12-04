#include <utility>
#include "FileFilterModel.h"
#include "FileLocations.h"
#include "shell/shellappearance.h"
#include "shell/searchquery.h"

#include <QQmlEngine>
#include <QUrl>
#include <QDirIterator>
#include <QFileInfo>
#include <QStandardItemModel>
#include <QThreadPool>
#include <QFutureWatcher>
#include <QPromise>
#include <QElapsedTimer>
#include <QDateTime>
#include <QDir>
#include <Windows.h>
#include <atomic>

struct FinderSearchState { std::atomic_bool cancelled = false; };
namespace {
struct SearchEntry {
    QString path;
    QString name;
    QString suffix;
    qint64 size;
    QDateTime modified;
    QDateTime accessed;
    bool directory;
    bool readable;
    QDateTime opened;
};
struct SearchResult { QList<SearchEntry> entries; bool incomplete = false; bool unavailable = false; };

void appendEntries(QStandardItemModel *model, const QList<SearchEntry> &entries)
{
    const auto roles = model->roleNames();
    QList<QStandardItem*> rows;
    rows.reserve(entries.size());
    for (const auto &entry : entries) {
        auto *item = new QStandardItem;
        for (auto it = roles.cbegin(); it != roles.cend(); ++it) {
            QVariant value;
            if (it.value() == "fileName") value = entry.name;
            else if (it.value() == "filePath") value = entry.path;
            else if (it.value() == "fileBaseName") value = QFileInfo(entry.name).completeBaseName();
            else if (it.value() == "fileSuffix") value = entry.suffix;
            else if (it.value() == "fileUrl" || it.value() == "fileURL") value = QUrl::fromLocalFile(entry.path);
            else if (it.value() == "fileSize") value = entry.size;
            else if (it.value() == "fileModified") value = entry.modified;
            else if (it.value() == "fileAccessed") value = entry.accessed;
            else if (it.value() == "fileOpened") value = entry.opened;
            else if (it.value() == "fileIsDir") value = entry.directory;
            else if (it.value() == "fileIsReadable") value = entry.readable;
            item->setData(value, it.key());
        }
        rows.append(item);
    }
    model->invisibleRootItem()->appendRows(rows);
}

QDateTime shortcutTimestamp(const QString &path)
{
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(QDir::toNativeSeparators(path).toStdWString().c_str(), GetFileExInfoStandard, &attributes))
        return {};
    const auto updated = attributes.ftLastWriteTime;
    const quint64 ticks = (quint64(updated.dwHighDateTime) << 32) | updated.dwLowDateTime;
    constexpr qint64 windowsEpochOffsetMs = 11644473600000;
    return QDateTime::fromMSecsSinceEpoch(qint64(ticks / 10000) - windowsEpochOffsetMs).toLocalTime();
}

SearchEntry entryForFile(const QFileInfo &info, const QDateTime &opened = {})
{
    return {info.absoluteFilePath(), info.fileName(), info.suffix(), info.size(), info.lastModified(),
            info.lastRead(), info.isDir(), info.isReadable(), opened};
}

QPair<int, QString> fileKind(bool directory, const QString &suffix)
{
    if (directory) return {0, QStringLiteral("文件夹")};
    static const auto kinds = [] {
        QHash<QString, QPair<int, QString>> result;
        const auto add = [&result](int rank, const QString &name, const char *extensions) {
            for (const auto &extension : QString::fromLatin1(extensions).split(' ')) result.insert(extension, {rank, name});
        };
        add(1, QStringLiteral("应用程序"), "exe msi msix appx bat cmd");
        add(2, QStringLiteral("文稿"), "txt md rtf pdf doc docx xls xlsx ppt pptx odt ods csv json xml html htm");
        add(3, QStringLiteral("图像"), "png jpg jpeg gif webp bmp tif tiff heic heif svg ico");
        add(4, QStringLiteral("音频"), "mp3 wav flac aac m4a ogg wma");
        add(5, QStringLiteral("影片"), "mp4 mov mkv avi webm wmv m4v");
        add(6, QStringLiteral("归档"), "zip 7z rar tar gz bz2 xz");
        return result;
    }();
    const auto found = kinds.constFind(suffix);
    if (found != kinds.cend()) return found.value();
    return {7, QStringLiteral("其他")};
}

SearchResult loadRecent(const QString &path, const DesktopSearch::Query &query, bool hidden,
                        const FinderSearchState &state)
{
    SearchResult result;
    const QFileInfo root(path);
    result.unavailable = !root.isDir() || !root.isReadable();
    if (result.unavailable)
        return result;
    QElapsedTimer elapsed;
    elapsed.start();
    QHash<QString, SearchEntry> targets;
    QDirIterator iterator(path, {QStringLiteral("*.lnk")}, QDir::Files | QDir::System);
    while (!state.cancelled && iterator.hasNext()) {
        const QFileInfo shortcut(iterator.next());
        const QFileInfo target(shortcut.symLinkTarget());
        if (target.isFile() && (hidden || !target.isHidden())
            && (query.matchFileName(target) != DesktopSearch::NoMatch || query.matchesLocalFile(target))) {
            const auto opened = shortcutTimestamp(shortcut.absoluteFilePath());
            const auto key = target.absoluteFilePath();
            const auto cached = targets.constFind(key);
            if (cached == targets.cend() || opened > cached->opened)
                targets.insert(key, entryForFile(target, opened));
        }
        if (elapsed.elapsed() >= 5000 || targets.size() >= 5000) {
            result.incomplete = true;
            break;
        }
    }
    result.entries = targets.values();
    return result;
}
}

FileFilterModel::FileFilterModel(QObject *parent) : QSortFilterProxyModel(parent), m_results(new QStandardItemModel(this))
{
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_debounce.setSingleShot(true);
    m_calendar.setSingleShot(true);
    connect(&m_calendar, &QTimer::timeout, this, [this] { if (m_grouping == 2) applySearchSort(); scheduleCalendarRefresh(); });
    scheduleCalendarRefresh();
    connect(this, &QAbstractItemModel::modelAboutToBeReset, this, [this] { m_proxyResetting = true; });
    connect(this, &QAbstractItemModel::modelReset, this, [this] {
        m_proxyResetting = false;
        resumeAfterReset();
    });
    const auto changed = [this] { ++m_groupingRevision; emit groupsChanged(); };
    connect(this, &QAbstractItemModel::rowsInserted, this, changed);
    connect(this, &QAbstractItemModel::rowsRemoved, this, changed);
    connect(this, &QAbstractItemModel::modelReset, this, changed);
    connect(this, &QAbstractItemModel::layoutChanged, this, changed);
    connect(this, &QAbstractItemModel::dataChanged, this, changed);
    connect(&m_debounce, &QTimer::timeout, this, &FileFilterModel::startSearch);
    connect(this, &QAbstractItemModel::rowsInserted, this, &FileFilterModel::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &FileFilterModel::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &FileFilterModel::countChanged);
}

FileFilterModel::~FileFilterModel() { cancelSearch(); }

void FileFilterModel::cancelSearch()
{
    m_debounce.stop();
    if (m_search) m_search->cancelled = true;
    m_search.reset();
}

void FileFilterModel::resumeAfterReset()
{
    if (m_proxyResetting || m_directoryResetting)
        return;
    if (std::exchange(m_searchDeferred, false))
        QMetaObject::invokeMethod(this, &FileFilterModel::scheduleSearch, Qt::QueuedConnection);
    if (std::exchange(m_sortDeferred, false))
        QMetaObject::invokeMethod(this, &FileFilterModel::applySearchSort, Qt::QueuedConnection);
}

void FileFilterModel::setSourceModel(QAbstractItemModel *model)
{
    if (model == m_directoryModel) return;
    cancelSearch();
    if (m_directoryModel) disconnect(m_directoryModel, nullptr, this, nullptr);
    m_directoryModel = model;
    m_directoryResetting = false;
    m_searchDeferred = false;
    if (model) {
        connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
            m_directoryResetting = true;
        });
        connect(model, &QAbstractItemModel::modelReset, this, [this] {
            m_directoryResetting = false;
            resumeAfterReset();
        });
        connect(model, SIGNAL(folderChanged()), this, SLOT(scheduleSearch()), Qt::QueuedConnection);
        connect(model, SIGNAL(showHiddenChanged()), this, SLOT(scheduleSearch()));
        connect(model, SIGNAL(countChanged()), this, SLOT(scheduleSearch()), Qt::QueuedConnection);
        connect(model, SIGNAL(sortFieldChanged()), this, SLOT(applySearchSort()));
        connect(model, SIGNAL(sortReversedChanged()), this, SLOT(applySearchSort()));
    }
    QSortFilterProxyModel::setSourceModel(model);
    if (model) setFilterRole(model->roleNames().key(QByteArrayLiteral("fileName"), Qt::DisplayRole));
    scheduleSearch();
}

void FileFilterModel::setSearchKind(int kind)
{
    if (!validSearchKind(kind) || kind == m_searchKind) return;
    m_searchKind = kind;
    emit searchKindChanged();
    scheduleSearch();
}

void FileFilterModel::setSearchText(const QString &text)
{
    if (m_searchText == text) return;
    m_searchText = text;
    emit searchTextChanged();
    scheduleSearch();
}

void FileFilterModel::setComputer(bool computer)
{
    if (m_computer == computer) return;
    m_computer = computer;
    emit computerChanged();
    scheduleSearch();
}

void FileFilterModel::setRecent(bool recent)
{
    if (m_recent == recent) return;
    m_recent = recent;
    emit recentChanged();
    scheduleSearch();
}

void FileFilterModel::setSearchComputer(bool computer)
{
    if (m_searchComputer == computer) return;
    m_searchComputer = computer;
    emit searchComputerChanged();
    scheduleSearch();
}

bool FileFilterModel::requiresBackgroundSearch() const
{
    return m_searchKind >= 0 || !m_searchText.trimmed().isEmpty();
}

void FileFilterModel::setRecursiveSearch(bool recursive)
{
    if (m_recursiveSearch == recursive) return;
    m_recursiveSearch = recursive;
    emit recursiveSearchChanged();
    scheduleSearch();
}

void FileFilterModel::scheduleSearch()
{
    cancelSearch();
    m_incomplete = false;
    m_message.clear();
    m_searching = m_directoryModel && !m_computer && (m_recent || requiresBackgroundSearch());
    // FolderListModel can complete an asynchronous reset after a view switch.
    // Wait for its reset to finish before replacing the proxy's source model.
    if (m_proxyResetting || (m_directoryResetting && sourceModel() == m_directoryModel)) {
        m_searchDeferred = true;
        emit searchStateChanged();
        return;
    }
    // Search results already match by name or content. Bypass the directory's filename filter.
    setFilterFixedString(m_searching ? QString{} : m_searchText.trimmed());
    if (m_searching || (m_computer && m_directoryModel)) {
        if (m_results->rowCount())
            m_results->removeRows(0, m_results->rowCount());
        if (sourceModel() != m_results) {
            auto roles = m_directoryModel->roleNames();
            roles.insert(OpenedRole, QByteArrayLiteral("fileOpened"));
            m_results->setItemRoleNames(roles);
            m_results->setColumnCount(1);
            QSortFilterProxyModel::setSourceModel(m_results);
        }
        applySearchSort();
        if (m_computer) {
            QList<SearchEntry> entries;
            const auto volumes = FileLocations::volumeLocations();
            for (const auto &volume : volumes) {
                const auto data = volume.toMap();
                const QString path = QUrl(data.value(QStringLiteral("path")).toString()).toLocalFile();
                auto entry = entryForFile(QFileInfo(path));
                entry.name = data.value(QStringLiteral("name")).toString();
                entry.size = data.value(QStringLiteral("totalBytes"), -1).toLongLong();
                entry.directory = true;
                entries.append(std::move(entry));
            }
            appendEntries(m_results, entries);
        } else {
            m_debounce.start(qRound(ShellAppearance::number("finder.search.debounceMs")));
        }
    } else if (sourceModel() != m_directoryModel) {
        QSortFilterProxyModel::setSourceModel(m_directoryModel);
        sort(-1);
        applySearchSort();
        m_results->clear();
    }
    emit searchStateChanged();
}

void FileFilterModel::startSearch()
{
    if (!m_directoryModel || !m_searching) return;
    const QUrl folder = m_directoryModel->property("folder").toUrl();
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : QString();
    const QString query = m_searchText;
    const int kind = m_searchKind;
    const bool computerScope = m_searchComputer && !m_recent;
    const bool recursive = computerScope || m_recursiveSearch;
    const bool hidden = m_directoryModel->property("showHidden").toBool();
    const bool recent = m_recent;
    auto state = std::make_shared<FinderSearchState>();
    m_search = state;
    auto promise = std::make_shared<QPromise<SearchResult>>();
    auto *watcher = new QFutureWatcher<SearchResult>(this);
    connect(watcher, &QFutureWatcher<SearchResult>::finished, this, [this, watcher, state, recent] {
        auto result = watcher->result();
        watcher->deleteLater();
        if (m_search != state || state->cancelled) return;
        appendEntries(m_results, result.entries);
        m_searching = false;
        m_incomplete = result.incomplete;
        if (recent)
            m_message = result.unavailable ? QStringLiteral("无法读取最近使用记录") : result.incomplete
                ? QStringLiteral("仅显示部分最近使用记录") : QString();
        else
            m_message = result.unavailable ? QStringLiteral("无法读取搜索位置") : result.incomplete
                ? QStringLiteral("搜索未完整完成，请缩小范围后重试") : QString();
        applySearchSort();
        emit searchStateChanged();
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, state, path, query, kind, recursive, hidden, recent, computerScope] {
        promise->start();
        const DesktopSearch::Query terms(query, DesktopSearch::Query::Syntax::Metadata);
        if (recent) {
            promise->addResult(loadRecent(path, terms, hidden, *state));
            promise->finish();
            return;
        }
        SearchResult result;
        QStringList roots;
        if (computerScope) {
            for (const QFileInfo &drive : QDir::drives()) {
                if (state->cancelled)
                    break;
                const QString root = drive.absoluteFilePath();
                const auto nativeRoot = QDir::toNativeSeparators(root).toStdWString();
                if (GetDriveTypeW(nativeRoot.c_str()) == DRIVE_FIXED)
                    roots.append(root);
            }
        } else if (!path.isEmpty()) {
            roots.append(path);
        }
        QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System;
        if (hidden)
            filters |= QDir::Hidden;
        QElapsedTimer elapsed;
        elapsed.start();
        qsizetype scanned = 0;
        const auto kindMatches = [kind](const QFileInfo &info) {
            return kind < 0 || fileKind(info.isDir(), info.suffix().toLower()).first == kind;
        };
        QSet<QString> included;
        const QStringList indexed = DesktopSearch::indexedContentPaths(roots, terms, recursive,
                                                                         50000, state->cancelled);
        for (const QString &path : indexed) {
            if (state->cancelled)
                break;
            const QFileInfo info(path);
            if (info.isFile() && (hidden || !info.isHidden()) && kindMatches(info)) {
                included.insert(DesktopSearch::pathKey(path));
                result.entries.append(entryForFile(info));
            }
        }
        bool openedRoot = false;
        for (const QString &root : roots) {
            if (state->cancelled || result.incomplete)
                break;
            const QFileInfo info(root);
            if (!info.isDir() || !info.isReadable())
                continue;
            openedRoot = true;
            // Keep junctions and other directory symlinks out of recursive traversal.
            QDirIterator iterator(root, filters,
                                  recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
            while (!state->cancelled && iterator.hasNext()) {
                iterator.next();
                const auto info = iterator.fileInfo();
                if (kindMatches(info) && !included.contains(DesktopSearch::pathKey(info.absoluteFilePath()))
                    && (terms.matchFileName(info) != DesktopSearch::NoMatch
                        || (!computerScope && terms.matchesLocalFile(info))))
                    result.entries.append(entryForFile(info));
                // Resource limits, never silent truncation of a successful search.
                if (++scanned >= 2000000 || result.entries.size() >= 50000 || elapsed.elapsed() >= 30000) {
                    result.incomplete = true;
                    break;
                }
            }
        }
        result.unavailable = result.entries.isEmpty() && !openedRoot;
        promise->addResult(std::move(result));
        promise->finish();
    });
}

void FileFilterModel::applySearchSort()
{
    if (!m_directoryModel) return;
    if (m_proxyResetting || (m_directoryResetting && sourceModel() == m_directoryModel)) {
        m_sortDeferred = true;
        return;
    }
    if (sourceModel() != m_results && !m_grouping) { sort(-1); return; }
    invalidate();
    sort(0, m_directoryModel->property("sortReversed").toBool() ? Qt::DescendingOrder : Qt::AscendingOrder);
}

bool FileFilterModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (!m_directoryModel || (sourceModel() != m_results && !m_grouping)) return QSortFilterProxyModel::lessThan(left, right);
    const auto roles = sourceModel()->roleNames();
    const auto value = [&](const QModelIndex &index, const QByteArray &role) { return sourceModel()->data(index, roles.key(role, -1)); };
    if (m_grouping) {
        const auto leftGroup = groupFor(left).first, rightGroup = groupFor(right).first;
        if (leftGroup != rightGroup) return sortOrder() == Qt::AscendingOrder ? leftGroup < rightGroup : leftGroup > rightGroup;
    }
    const bool leftDir = value(left, "fileIsDir").toBool(), rightDir = value(right, "fileIsDir").toBool();
    if (leftDir != rightDir) return sortOrder() == Qt::AscendingOrder ? leftDir : !leftDir;
    const int field = m_directoryModel->property("sortField").toInt();
    if (m_recent && field == 0 && value(left, "fileOpened") != value(right, "fileOpened"))
        return value(left, "fileOpened").toDateTime() < value(right, "fileOpened").toDateTime();
    if (field == 2 && value(left, "fileModified") != value(right, "fileModified")) return value(left, "fileModified").toDateTime() < value(right, "fileModified").toDateTime();
    if (field == 3 && value(left, "fileSize") != value(right, "fileSize")) return value(left, "fileSize").toLongLong() < value(right, "fileSize").toLongLong();
    if (field == 4) {
        const int comparison = QString::compare(value(left, "fileSuffix").toString(), value(right, "fileSuffix").toString(), Qt::CaseInsensitive);
        if (comparison) return comparison < 0;
    }
    return QString::compare(value(left, "fileName").toString(), value(right, "fileName").toString(), Qt::CaseInsensitive) < 0;
}

void FileFilterModel::scheduleCalendarRefresh()
{
    const QDateTime next(QDate::currentDate().addDays(1), QTime(0, 0));
    m_calendar.start(int(qMax<qint64>(1, QDateTime::currentDateTime().msecsTo(next))));
}

void FileFilterModel::setGrouping(int grouping)
{
    if (grouping < 0 || grouping > 2 || grouping == m_grouping) return;
    m_grouping = grouping;
    emit groupingChanged();
    applySearchSort();
    ++m_groupingRevision;
    emit groupsChanged();
}

QHash<int, QByteArray> FileFilterModel::roleNames() const
{
    auto roles = QSortFilterProxyModel::roleNames();
    roles.insert(GroupRole, QByteArrayLiteral("fileGroup"));
    roles.insert(OpenedRole, QByteArrayLiteral("fileOpened"));
    return roles;
}

QVariant FileFilterModel::data(const QModelIndex &index, int role) const
{
    if (role == GroupRole)
        return groupFor(mapToSource(index)).second;
    if (role == OpenedRole && !m_recent)
        return QDateTime{};
    if (index.isValid() && m_directoryModel && sourceModel() == m_directoryModel) {
        const auto roles = m_directoryModel->roleNames();
        const QByteArray name = roles.value(role);
        if (name == "fileUrl" || name == "fileURL" || name == "filePath") {
            // Keep the path used to open the share when Qt reports the backing path of a row.
            const QString directory = m_directoryModel->property("folder").toUrl().toLocalFile();
            if (directory.startsWith(QStringLiteral("//"))) {
                const QString fileName = QSortFilterProxyModel::data(index, roles.key("fileName", -1)).toString();
                const QString path = QDir(directory).filePath(fileName);
                if (name == "filePath")
                    return path;
                return QUrl::fromLocalFile(path);
            }
        }
    }
    return QSortFilterProxyModel::data(index, role);
}

QPair<int, QString> FileFilterModel::groupFor(const QModelIndex &source) const
{
    if (!m_grouping || !source.isValid() || !sourceModel()) return {};
    const auto roles = sourceModel()->roleNames();
    const auto value = [&](const QByteArray &role) { return sourceModel()->data(source, roles.key(role, -1)); };
    if (m_grouping == 2) {
        const auto modified = value("fileModified").toDateTime();
        if (!modified.isValid()) return {5, QStringLiteral("未知日期")};
        const auto days = modified.date().daysTo(QDate::currentDate());
        if (days <= 0) return {0, QStringLiteral("今天")};
        if (days == 1) return {1, QStringLiteral("昨天")};
        if (days < 7) return {2, QStringLiteral("过去7天")};
        if (days < 30) return {3, QStringLiteral("过去30天")};
        return {4, QStringLiteral("更早")};
    }
    return fileKind(value("fileIsDir").toBool(), value("fileSuffix").toString().toLower());
}

QVariantList FileFilterModel::groupGridRows(int columns) const
{
    QVariantList rows, indices;
    if (!m_grouping || columns <= 0 || columns > 512) return rows;
    QString previous;
    for (int row = 0; row < rowCount(); ++row) {
        const auto label = groupFor(mapToSource(index(row, 0))).second;
        if (row == 0 || label != previous) {
            if (!indices.isEmpty()) { rows.append(QVariantMap{{QStringLiteral("indices"), indices}}); indices.clear(); }
            rows.append(QVariantMap{{QStringLiteral("header"), label}});
            previous = label;
        }
        indices.append(row);
        if (indices.size() == columns) { rows.append(QVariantMap{{QStringLiteral("indices"), indices}}); indices.clear(); }
    }
    if (!indices.isEmpty()) rows.append(QVariantMap{{QStringLiteral("indices"), indices}});
    return rows;
}

QVariant FileFilterModel::get(int row, const QString &role) const
{
    if (row < 0 || row >= rowCount()) return {};
    const int key = roleNames().key(role.toUtf8(), -1);
    return key < 0 ? QVariant() : data(index(row, 0), key);
}

bool FileFilterModel::isFolder(int row) const { return get(row, QStringLiteral("fileIsDir")).toBool(); }

void FileFilterModel::refresh()
{
    if (!m_directoryModel) return;
    if (m_recent || requiresBackgroundSearch()) { scheduleSearch(); return; }
    const QVariant folder = m_directoryModel->property("folder");
    m_directoryModel->setProperty("folder", QUrl());
    m_directoryModel->setProperty("folder", folder);
}

static const int fileFilterRegistration = qmlRegisterType<FileFilterModel>(
    "macdowsOS.Locations", 1, 0, "FileFilterModel");
