#pragma once
#include "applicationcatalog.h"
#include "shell/shellsurface.h"
#include <QFutureWatcher>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantAnimation>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
class MenuBarWindow;
class QGraphicsEffect;
class QLineEdit;
class QScrollBar;
class QWheelEvent;
class SearchPanel final : public ShellSurface {
  public:
    SearchPanel(ApplicationCatalog *, std::function<void(const QString &)>,
                MenuBarWindow *menuBar = nullptr);
    ~SearchPanel() override;
    void open(bool launchpad, QScreen *screen);
    void toggleFromShortcut(QScreen *screen);
    void dismiss() override;
    void setQuery(const QString &query);
    bool launchpadMode() const { return m_launchpad; }
    bool isDismissing() const { return m_dismissing; }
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
    enum class WindowDrag { None, Move, ResizeResults };
    struct SearchResume {
        QString query;
        int resultHeight = 0;
    };
    struct FileEntry {
        QString path, name;
        bool folder = false;
        QString provider;
    };
    struct Result {
        QString name, detail, id;
        QImage icon;
        int kind = 0;
        bool folder = false;
        bool suggested = false;
        bool available = true;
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
    static QStringList fileSearchRoots();
    void ensureFileIndex();
    bool canSearchFileContents() const;
    void scheduleFileContents();
    void searchFileContents();
    void selectCategory(const QString &category);
    void selectFilter(const QString &filter);
    void openViewOptions(const QRectF &anchor);
    QString viewStyleKey() const;
    bool scoped() const;
    int searchIconInset() const;
    int searchTextInset() const;
    bool gridMode() const;
    bool showsFilters() const;
    bool showsViewOptions() const;
    bool showsActionSections() const;
    int columnsFor(int index) const;
    int resultRow(int index) const;
    int resultColumn(int index) const;
    QRectF resultCell(int index) const;
    void updateClipboardAccess();
    void loadClipboardHistory();
    void clearClipboardHistory();
    void clearClipboardResults();
    bool clipboardMode() const;
    int resultHeight() const;
    bool isRelatedResult(int index) const;
    void invalidateFileIndex();
    void rebuild(bool keepSelection = true);
    void activateResult(int index);
    void activateResult(Result result);
    void revealResult(const Result &result);
    QRect resultViewport() const;
    int maximumResultScroll() const;
    void ensureSelectedVisible();
    bool compact() const;
    bool hasInlineAnswer() const;
    QRectF inlineAnswerRect() const;
    const QRect &expandedGeometry() const;
    void updatePresentation();
    void updateWindowGeometries(QScreen *display);
    int preferredResultWindowHeight() const;
    WindowDrag windowDragAt(QPointF point) const;
    void finishWindowDrag();
    void open(bool launchpad, QScreen *screen, const SearchResume &resume);
    void applyResultGeometry(const QRect &area);
    qreal resultExpansion() const;
    void layoutSurface();
    void syncResultScrollBar();
    int quickButtonSize() const;
    QRect quickButtonRect(int index) const;
    void holdTransitionForReplacement();
    void cancelTransition();
    ApplicationCatalog *m_apps;
    QPointer<MenuBarWindow> m_menuBar;
    std::function<void(const QString &)> m_action;
    QLineEdit *m_search;
    QScrollBar *m_resultScrollBar = nullptr;
    QGraphicsEffect *m_searchForeground;
    QImage m_searchInk;
    QPoint m_searchInkOffset;
    bool m_searchInkWasPainted = false;
    QFutureWatcher<QVector<FileEntry>> m_fileWorker;
    std::shared_ptr<std::atomic_bool> m_fileCancel = std::make_shared<std::atomic_bool>(false);
    bool m_fileIndexBusy = false;
    bool m_fileIndexRestart = false;
    QVector<FileEntry> m_files, m_contentFiles;
    QTimer m_contentDelay;
    QFutureWatcher<QVector<FileEntry>> m_contentWorker;
    std::shared_ptr<std::atomic_bool> m_contentRequest;
    QVector<ClipboardEntry> m_clipboardItems;
    std::shared_ptr<std::atomic_bool> m_clipboardRequest;
    QString m_clipboardMessage;
    QTimer m_clipboardExpiry;
    QVector<Result> m_results;
    QString m_category, m_filter, m_unscopedQuery;
    QStringList m_filterChoices;
    int m_filterScroll = 0, m_filterScrollLimit = 0;
    int m_suggestionCount = 0, m_suggestionColumns = 1;
    int m_firstRelatedResult = -1;
    bool m_selectionVisible = false, m_selectionExplicit = false;
    bool m_launchpad = false;
    int m_selected = 0, m_columns = 1, m_scroll = 0;
    bool m_revealSelection = false;
    bool m_resultPressActive = false;
    Result m_pressedResult;
    QPoint m_press;
    QRect m_compactGeometry, m_spotlightGeometry, m_browseGeometry, m_launchpadGeometry;
    int m_spotlightMaximumHeight = 0;
    QPointer<QScreen> m_layoutDisplay;
    QRect m_searchWorkArea;
    QPoint m_panelAnchor, m_windowDragStart, m_windowDragAnchor;
    SearchResume m_shortcutResume;
    int m_manualResultHeight = 0;
    int m_windowDragHeight = 0;
    WindowDrag m_windowDrag = WindowDrag::None;
    bool m_windowPlacementChanged = false;
    QVector<int> m_quickObjects;
    QPointer<QWidget> m_transition, m_transitionCover;
    bool m_invoking = false, m_dismissing = false;
    quint64 m_invocationGeneration = 0;
    QMetaObject::Connection m_invocationFrame;
    QRect m_resultResizeTarget;
    std::array<qreal, 4> m_resultResizeStart{};
    std::array<qreal, 4> m_resultResizeVelocity{};
    QVariantAnimation m_resultResize;
    QVariantAnimation m_resultFade;
    qreal m_resultOpacity = 1;
};
