#pragma once

#include <QAbstractListModel>
#include <QUrl>
#include <QVariantList>
#include <QStringList>

// Native filesystem adapter exposed to QML as the FileLocations singleton.
// It owns the left sidebar model and provides the small set of filesystem
// operations that cannot be implemented safely in QML alone.
class FileLocations final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QAbstractListModel *sidebarModel READ sidebarModel CONSTANT)
    Q_PROPERTY(int favoriteCount READ favoriteCount NOTIFY favoritesChanged)

public:
    explicit FileLocations(QObject *parent = nullptr);

    // QAbstractListModel implementation used by SidebarList.qml.
    QAbstractListModel *sidebarModel();
    int favoriteCount() const { return int(m_favorites.size()); }
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    // QML-facing helpers used by navigation and the context menu.
    Q_INVOKABLE QVariantList sidebarLocations() const;
    Q_INVOKABLE QString navigationLocation(const QString &icon) const;
    Q_INVOKABLE int favoriteIndex(const QString &value) const;
    Q_INVOKABLE bool addFavorite(const QString &value);
    Q_INVOKABLE bool addFavorites(const QStringList &values);
    Q_INVOKABLE bool removeFavorite(const QString &value);
    Q_INVOKABLE bool moveFavorite(const QString &value, int destination);
    Q_INVOKABLE void notifyFilesChanged() { emit filesChanged(); }
    Q_INVOKABLE QString homeUrl() const;
    Q_INVOKABLE QString defaultWindowUrl() const;
    Q_INVOKABLE static QString computerUrl();
    Q_INVOKABLE static QString trashUrl();
    static QVariantList volumeLocations();
    static QString iCloudDriveFolder();
    Q_INVOKABLE QString recentUrl() const;
    Q_INVOKABLE QStringList recentFolders() const;
    Q_INVOKABLE QString recentFolderLabel(const QUrl &url) const;
    Q_INVOKABLE void queryFolders(const QString &text, const QString &base, bool resolveOnly,
                                  QObject *recipient, int revision);
    Q_INVOKABLE void rememberFolder(const QString &path);
    Q_INVOKABLE void clearRecentFolders();
    Q_INVOKABLE QString enclosingFolder(const QUrl &url) const;
    Q_INVOKABLE QString parentFolder(const QString &value) const;
    Q_INVOKABLE static QString normalizeFolder(const QString &value);
    Q_INVOKABLE QString nativePath(const QString &value) const;
    Q_INVOKABLE QString labelForUrl(const QUrl &url) const;
    Q_INVOKABLE void copyToClipboard(const QString &text) const;
    Q_INVOKABLE void copyPathsToClipboard(const QStringList &values) const;
    Q_INVOKABLE bool revealInFileManager(const QString &value) const;
    Q_INVOKABLE QVariantMap fileInfo(const QString &value) const;

signals:
    void filesChanged();
    void favoritesChanged();
    void operationFailed(const QString &message);
    void folderQueryFinished(QObject *recipient, int revision, const QVariantMap &result);

private:
    bool saveFavorites(const QVariantList &favorites);
    void applyFavorites(const QVariantList &favorites);
    QVariantList m_favorites;
    QVariantList discoverLocations() const;
    const QVariantList m_discoveredLocations;
    QVariantList m_locations;
};
