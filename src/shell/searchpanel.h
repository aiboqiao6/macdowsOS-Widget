#pragma once
#include "applicationcatalog.h"
#include "shellsurface.h"
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
class MenuBarWindow;
class QLineEdit;
class QWheelEvent;
class SearchPanel final : public ShellSurface {
  public:
    SearchPanel(ApplicationCatalog *, std::function<void(const QString &)>,
                MenuBarWindow *menuBar = nullptr);
    ~SearchPanel() override;
    void open(bool launchpad, QScreen *screen);
    void dismiss() override;
    void setQuery(const QString &query);
    bool launchpadMode() const { return m_launchpad; }
    int resultCount() const { return m_results.size(); }

  protected:
    bool isOutsidePressExempt(const QPoint &) const override;
    void paintOverlay(QPainter &) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    friend class WidgetRegression;
    struct FileEntry {
        QString path, name;
        bool folder = false;
    };
    struct Result {
        QString name, detail, id;
        QImage icon;
        int kind = 0;
        bool folder = false;
    };
    struct ClipboardEntry {
        QString id, text, format;
        QImage thumbnail;
        std::function<QString()> restore;
        qint64 timestampMs = 0;
    };
    struct ClipboardHistory {
        QVector<ClipboardEntry> items;
        QString error;
    };
    static ClipboardHistory readClipboardHistory(const std::atomic_bool &canceled);
    static QVector<FileEntry> indexFiles(
        QStringList roots, std::shared_ptr<std::atomic_bool> canceled = {});
    void ensureFileIndex();
    void selectCategory(const QString &category);
    void updateClipboardAccess();
    void loadClipboardHistory();
    void clearClipboardHistory();
    void clearClipboardResults();
    bool clipboardMode() const;
    int resultHeight() const;
    int resultStride() const;
    void invalidateFileIndex();
    void rebuild(bool keepSelection = true);
    void activateResult(int index);
    void activateResult(Result result);
    QRect resultViewport() const;
    int maximumResultScroll() const;
    void ensureSelectedVisible();
    bool compact() const;
    const QRect &expandedGeometry() const;
    void updatePresentation();
    void applyResultGeometry(const QRect &area);
    qreal resultExpansion() const;
    void layoutSurface();
    int quickButtonSize() const;
    QRect quickButtonRect(int index) const;
    QImage transitionFrame();
    void cancelTransition();
    ApplicationCatalog *m_apps;
    QPointer<MenuBarWindow> m_menuBar;
    std::function<void(const QString &)> m_action;
    QLineEdit *m_search;
    QFutureWatcher<QVector<FileEntry>> m_fileWorker;
    std::shared_ptr<std::atomic_bool> m_fileCancel = std::make_shared<std::atomic_bool>(false);
    bool m_fileIndexBusy = false;
    bool m_fileIndexRestart = false;
    QVector<FileEntry> m_files;
    QVector<ClipboardEntry> m_clipboardItems;
    std::shared_ptr<std::atomic_bool> m_clipboardRequest;
    QString m_clipboardMessage;
    QTimer m_clipboardExpiry;
    QVector<Result> m_results;
    QString m_category;
    bool m_launchpad = false;
    int m_selected = 0, m_columns = 7, m_scroll = 0;
    bool m_revealSelection = false;
    bool m_resultPressActive = false;
    Result m_pressedResult;
    QPoint m_press;
    QRect m_compactGeometry, m_spotlightGeometry, m_launchpadGeometry;
    QVector<int> m_quickObjects;
    QPointer<QWidget> m_transition;
    bool m_invoking = false;
    QRect m_resultResizeTarget;
    std::array<qreal, 4> m_resultResizeStart{};
    std::array<qreal, 4> m_resultResizeVelocity{};
    QVariantAnimation m_resultResize;
    QVariantAnimation m_resultFade;
    qreal m_resultOpacity = 1;
};
