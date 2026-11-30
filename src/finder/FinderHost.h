#pragma once
#include "WindowsIntegration.h"
#include <QObject>
#include <QColor>
#include <QVariantMap>
#include <QQuickItem>
#include <QQuickWindow>
#include <QPointer>
#include <QUrl>
class QQmlApplicationEngine;
class WindowManager;
class LiquidGlassMenu;
class MacDialog;

// Hosts the imported Files UI inside Desktop's process and application lifetime.
class FinderHost final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool dark READ dark NOTIFY appearanceChanged)
    Q_PROPERTY(bool motion READ motion NOTIFY appearanceChanged)
    Q_PROPERTY(QVariantMap palette READ palette NOTIFY appearanceChanged)
public:
    explicit FinderHost(QObject *parent = nullptr);
    ~FinderHost() override;
    bool open(const QString &path = {}, bool reuse = true);
    void revealFile(const QString &path);
    ExplorerWindowActivation prepareExplorerWindow(const ExplorerWindowState &state);
    bool dark() const;
    bool motion() const;
    QVariantMap palette() const;
    Q_INVOKABLE double metric(const QString &key) const;
    Q_INVOKABLE QColor color(const QString &key) const;
    Q_INVOKABLE QRect availableScreenArea(QQuickWindow *owner) const;
    Q_INVOKABLE void showOperationError(QWindow *owner, const QString &message);
    Q_INVOKABLE bool canEmptyTrash() const;
    Q_INVOKABLE bool preferFolderTabs() const;
    Q_INVOKABLE void openSettings() { emit settingsRequested(); }
    Q_INVOKABLE void emptyTrash(QWindow *owner = nullptr, bool skipConfirmation = false);
    Q_INVOKABLE void requestDocument(const QUrl &url, QObject *receiver, int revision);
    Q_INVOKABLE void resolveRecentFolder(const QString &path, QObject *receiver, int revision);
    Q_INVOKABLE void openMenu(QQuickItem *anchor, const QVariantList &entries, QObject *receiver);
signals:
    void appearanceChanged();
    void trashChanged();
    void settingsRequested();
private:
    void prepareOperationWindow(MacDialog *dialog, QWindow *owner);
    bool m_emptyTrashPending = false;
    QQmlApplicationEngine *m_engine;
    WindowManager *m_windows;
    QPointer<LiquidGlassMenu> m_menu;
};



