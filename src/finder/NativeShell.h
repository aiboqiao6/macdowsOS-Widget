#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <memory>

struct IContextMenu2;
struct IContextMenu3;
struct IShellItem;
class WidgetGlass;
class LiquidGlassMenu;
struct FinderShellMenuSession;

// Windows composition and Shell menus stay on the GUI/COM apartment thread.
class NativeShell : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap transferProgress READ transferProgress NOTIFY transferProgressChanged)
    Q_PROPERTY(QVariantList transferPlaceholders READ transferPlaceholders NOTIFY transferPlaceholdersChanged)
public:
    explicit NativeShell(QObject *parent = nullptr);
    ~NativeShell() override;
    QVariantMap transferProgress() const;
    QVariantList transferPlaceholders() const;
    Q_INVOKABLE QString transferKey(const QString &url) const;
    Q_INVOKABLE void stopTransfer(const QString &url);
    Q_INVOKABLE bool hasTransferWindow() const;
    Q_INVOKABLE bool showTransferWindow();
    Q_INVOKABLE void attachWindow(QQuickWindow *window);
    Q_INVOKABLE void readTrash(QObject *receiver);
    Q_INVOKABLE bool restoreTrash(const QStringList &keys);
    static QString trashItemKey(IShellItem *item);
    Q_INVOKABLE bool showContextMenu(const QString &path, QQuickItem *anchor,
                                     qreal x, qreal y, bool background = false);
    Q_INVOKABLE bool showSelectionMenu(const QStringList& paths, QQuickItem* anchor,
                                        qreal x, qreal y, bool background = false,
                                        QQuickItem* opener = nullptr);
    Q_INVOKABLE bool queueFileCommand(const QString& command, const QStringList& paths,
                                     bool background = false);
    Q_INVOKABLE QVariantMap backgroundCommands(const QString &folder);
    Q_INVOKABLE bool canPasteFiles() const;
    Q_INVOKABLE bool canReadBackgroundMenu() const;
    static QVariantMap readBackgroundMenu(const QString &folder);
    static QVariantList readOpenWithMenu(const QString &url);
    Q_INVOKABLE int preferredTransferAction(const QStringList &paths, const QString &destination) const;
    Q_INVOKABLE bool beginFileDrag(const QStringList &paths);
    Q_INVOKABLE int dropModifiers() const { return int(m_dropModifiers); }
    Q_INVOKABLE bool queueDropTransfer(const QStringList &paths, const QString &destination, int action);
    bool transferItems(const QStringList &paths, const QString &destination, int action);
    Q_INVOKABLE bool createFolder(const QString &folder, const QStringList &selection = {});
    Q_INVOKABLE QStringList duplicateItems(const QStringList &paths);
    Q_INVOKABLE QStringList createAliases(const QStringList &paths);
    Q_INVOKABLE QVariantList openWithApplications(const QString &url) const;
    Q_INVOKABLE void openWithApplication(const QString &url, const QString &handler);
    Q_INVOKABLE bool connectToServer(const QString &address);
    Q_INVOKABLE bool saveSmartFolder(const QString &scope, const QString &query, int kind, bool recursive);
    Q_INVOKABLE QVariantMap readSmartFolder(const QString &url) const;
    Q_INVOKABLE QString renameItem(const QString &path, const QString &newName);
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;
signals:
    void filesChanged();
    void transferProgressChanged();
    void transferPlaceholdersChanged();
    void renameRequested(const QString &path, const QString &name);
    void newFolderRequested(const QString &parentPath);
    void folderCreated(const QString &parentPath, const QString &createdPath);
    void operationFailed(const QString &message);
    void serverConnectionFinished(const QString &folder);
    void infoRequested(const QString &path);
    void enclosingFolderRequested(const QString &path);
    void quickLookRequested(const QString &path, const QString &name);
    void itemOpenRequested(const QString &path);
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    bool transferItems(const QStringList &paths, const QString &destination, int action, QStringList &skippedPaths);
    QStringList validatedTransferPaths(const QStringList &paths, const QString &destination, int action) const;
    bool queueMixedSelectionCommand(const QString &command, const QStringList &paths);
    bool showMixedSelectionMenu(const QStringList &paths, const QPoint &position, const QRect &toggleAnchor);
    void notifyFilesChanged();
    void applyBackdrop();
    void updateShadow();
    void updateSidebarGlass();
    QPointer<QQuickWindow> m_window;
    std::unique_ptr<QWindow> m_shadowWindow;
    WidgetGlass *m_glassWindow = nullptr;
    quintptr m_owner = 0;
    QSize m_cornerSize;
    int m_cornerRadius = -1;
    Qt::KeyboardModifiers m_dropModifiers = Qt::NoModifier;
    bool m_comInitialized = false;
    bool m_menuOpen = false;
    bool m_commandPending = false;
    bool m_dragActive = false;
    QPointer<LiquidGlassMenu> m_popup;
    std::shared_ptr<FinderShellMenuSession> m_menuSession;
    IContextMenu2 *m_menu2 = nullptr;
    IContextMenu3 *m_menu3 = nullptr;
};
