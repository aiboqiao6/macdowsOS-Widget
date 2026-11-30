#pragma once

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <functional>

struct ExplorerWindowState {
    enum class Presentation { Normal, Minimized, Maximized };

    struct Tab {
        QString path;
        QStringList selection;
        bool operator==(const Tab &other) const {
            return path == other.path && selection == other.selection;
        }
    };
    quintptr sourceWindow = 0;
    Presentation presentation = Presentation::Normal;
    QList<Tab> tabs;
    QSet<quintptr> nativeTabs;
    qsizetype activeTab = 0;
    bool operator==(const ExplorerWindowState &other) const {
        return sourceWindow == other.sourceWindow && tabs == other.tabs
            && nativeTabs == other.nativeTabs && activeTab == other.activeTab
            && presentation == other.presentation;
    }
};

using ExplorerWindowActivation = std::function<void()>;

// Routes Explorer windows while Desktop runs. The alternate registry root
// allows migration of old associations to be tested in isolation.
class WindowsIntegration final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY stateChanged)
    Q_PROPERTY(bool folderMenuEnabled READ folderMenuEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool canRestore READ canRestore NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
public:
    explicit WindowsIntegration(QObject *parent = nullptr);
    WindowsIntegration(const QString &classesRoot, const QString &backupFile, QObject *parent = nullptr);
    static WindowsIntegration *instance();
    static bool matchesExplorerFrame(const ExplorerWindowState &state);
    bool applyStartupDefault();
    void startExplorerRouting(std::function<ExplorerWindowActivation(const ExplorerWindowState &)> prepareWindow);
    bool enabled() const { return m_enabled; }
    bool folderMenuEnabled() const;
    bool canRestore() const;
    QString lastError() const { return m_lastError; }
    Q_INVOKABLE bool setEnabled(bool enabled);
    Q_INVOKABLE bool setFolderMenuEnabled(bool enabled);
    Q_INVOKABLE void refresh() { emit stateChanged(); }
private:
    void routeExplorerWindows();
    void finishExplorerHandoffs();
    bool restoreLegacyAssociations();
    QString m_classesRoot;
    QString m_backupFile;
    QString m_lastError;
    QTimer m_explorerTimer;
    std::function<ExplorerWindowActivation(const ExplorerWindowState &)> m_prepareWindow;
    struct RoutedWindow {
        ExplorerWindowState state;
        ExplorerWindowActivation activate;
        bool closeQueued = false;
        QDeadlineTimer closeDeadline;
    };
    QHash<quintptr, RoutedWindow> m_routedWindows;
    QHash<quintptr, ExplorerWindowState> m_observedWindows;
    bool m_enabled = false;
    bool m_routing = false;
    bool m_scanPending = false;
    quint64 m_routingGeneration = 0;
signals:
    void stateChanged();
};
