#pragma once

#include "WindowsIntegration.h"

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <optional>

class QQmlEngine;
class QQuickWindow;
class WindowManager final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int tabDragDistance READ tabDragDistance CONSTANT)
public:
    explicit WindowManager(QQmlEngine *engine, QObject *parent = nullptr);
    ~WindowManager() override;
    bool activateExisting();
    Q_INVOKABLE bool openWindow(const QString &path = QString());
    bool revealFile(const QString &path);
    bool search(const QString &query, const QString &folder = {});
    ExplorerWindowActivation prepareExplorerWindow(const ExplorerWindowState &state);
    Q_INVOKABLE void releaseWindow(QQuickWindow *window);
    Q_INVOKABLE void registerWindow(QQuickWindow *window);
    Q_INVOKABLE QVariantList windowMenuEntries(QQuickWindow *active) const;
    Q_INVOKABLE bool activateWindow(const QString &token);
    Q_INVOKABLE void bringAllToFront();
    Q_INVOKABLE void applyToFinderWindows(const QString &operation);
    Q_INVOKABLE bool openTransferredTab(QQuickWindow *source, const QVariantMap &state);
    Q_INVOKABLE bool detachDraggedTab(QQuickWindow *source, const QVariantMap &state,
                                     const QPoint &cursor, const QPoint &offset);
    Q_INVOKABLE QVariantMap updateTabDrag(QQuickWindow *source, bool scrollAtEdge);
    Q_INVOKABLE void clearTabDropIndicator(QQuickWindow *source);
    int tabDragDistance() const;
    Q_INVOKABLE bool canMergeFinderWindows(QQuickWindow *destination) const;
    Q_INVOKABLE bool mergeFinderWindows(QQuickWindow *destination);
private:
    struct TabPlacement {
        QQuickWindow *source;
        std::optional<QPoint> cursor;
        QPoint offset;
    };
    bool openTransferredTab(const TabPlacement &placement, const QVariantMap &state);
    QList<QQuickWindow *> mergeCandidates(QQuickWindow *destination) const;
    QQuickWindow *createWindow(const QString &path, const QVariantList &tabs = {}, qsizetype activeTab = 0,
                               const ExplorerWindowState *explorer = nullptr,
                               const TabPlacement *tabPlacement = nullptr);
    bool showWindow(QQuickWindow *window,
                    ExplorerWindowState::Presentation presentation = ExplorerWindowState::Presentation::Normal);
    void resetTabDropIndicator();
    QQmlEngine *m_engine;
    QSet<QQuickWindow *> m_windows;
    QPointer<QQuickWindow> m_tabDragSource;
    QPointer<QQuickWindow> m_tabDropWindow;
};

