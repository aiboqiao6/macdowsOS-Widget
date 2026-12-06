#pragma once
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <QQueue>
#include <QVector>
#include <functional>

namespace DesktopSearch { class Query; }

struct DesktopApplication {
    QString id, name, target, category;
    QImage icon;
    bool folder = false;
    QImage nativeIcon;
    QString userModelId;
};
class ApplicationCatalog final : public QObject {
    Q_OBJECT
  public:
    // Invoked on a worker thread; implementations must not access GUI objects.
    using Launcher = std::function<bool(const QString &, const QStringList &)>;
    explicit ApplicationCatalog(QObject *parent = nullptr, bool autoScan = true,
                                Launcher launcher = {});
    ~ApplicationCatalog() override;
    const QVector<DesktopApplication> &applications() const { return m_apps; }
    DesktopApplication application(const QString &id) const;
    QVector<DesktopApplication> search(const QString &query, const QString &category = {},
                                       int limit = 80) const;
    QVector<DesktopApplication> search(const DesktopSearch::Query &terms, const QString &category,
                                       int limit) const;
    static QImage applicationPlaceholder();
    static bool isApplicationPlaceholder(const QImage &icon);
    static QImage systemApplicationIcon(const QString &userModelId);
    static QString categoryFor(const QString &name);
    static DesktopApplication fromPath(const QString &path);
    static QVector<DesktopApplication> scan(const QStringList &directories,
                                            bool includePackaged = false);
    void refresh();
    // True means queued; launched/failed report the actual result asynchronously.
    bool launch(const QString &id, const QStringList &documents = {});
    static bool createDockShortcut(const QString &source, const QString &directory);
    bool setLoginStartup(const QString &id, bool enabled);
    bool loginStartup(const QString &id) const;
    static QString iCloudDriveFolder();
    static QString filesExecutable();
    static bool launchFiles(const QStringList &arguments = {});
    void reveal(const QString &id);
  signals:
    void changed();
    void finderRequested(const QString &path);
    void launchStarted(const QString &id);
    void launchFailed(const QString &id);
    void launched(const QString &id);
    void failed(const QString &reason);

  private:
    friend class WidgetRegression;
    struct LaunchRequest {
        QString id, name, target;
        QStringList documents;
        bool virtualTarget = false;
    };
    struct LaunchResult {
        bool launched = false;
        QString error;
    };
    static LaunchResult executeLaunch(const LaunchRequest &, const Launcher &);
    void startNextLaunch();
    QVector<DesktopApplication> m_apps;
    mutable QHash<QString, QPair<qint64, DesktopApplication>> m_pathCache;
    QFutureWatcher<QVector<DesktopApplication>> m_scan;
    QFileSystemWatcher m_directories;
    QTimer m_delay;
    bool m_rescan = false;
    Launcher m_launcher;
    QQueue<LaunchRequest> m_launchQueue;
    QFutureWatcher<LaunchResult> m_launchWorker;
    LaunchRequest m_activeLaunch;
    bool m_launchBusy = false;
};

