#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QImage>
#include <QPoint>
#include <QTimer>
#include <QVariant>
#include <QRegion>
#include <QSet>
#include <QWidget>
#include <functional>
#include <memory>

class LiquidGlassMenu;

class DesktopItems final : public QWidget {
public:
    explicit DesktopItems(std::function<void()> contentsReady,
                          std::function<void()> wallpaperClicked,
                          std::function<void(const QString&)> settingsRequested,
                          std::function<void(const QString&)> showInFiles,
                          std::function<void(const QString&)> reportError);
    ~DesktopItems() override;
    void apply(QScreen* screen, bool visible, int columnWidth, int rowHeight, int iconSize, bool showItems = true);
    void refreshLayout();
    bool ready() const { return m_ready; }
    static QRect cell(QRect bounds, QSize spacing, int index);

protected:
    void paintEvent(QPaintEvent*) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    friend class WidgetRegression;
    struct Item {
        QString name, target, filePath;
        bool folder = false;
        QImage image;
        QDateTime modified;
        qint64 bytes = 0;
        QDateTime created;
        QString category;
        int stackSize = 0;
    };
    struct Contents {
        QList<Item> items;
        QString desktop, commonDesktop;
        bool valid = false;
    };
    struct ItemGeometry {
        QRect icon, label, detail;
        QString title;
        QRect selectionBounds() const { return icon.adjusted(-4, -4, 4, 4).united(label); }
    };
    struct Icons {
        QList<QPair<QString, QImage>> images;
        quint64 revision = 0;
    };
    static Contents readDesktop(int sort = 0);
    static void sortItems(QList<Item>& items, int order);
    void rebuildStacks();
    void toggleStack(const QString& id);
    void layoutPage();
    bool moveItem(int index, QPoint topLeft);
    bool manualPlacement() const;
    void cleanUp(int sort);
    void savePositions();
    int pageCapacity() const;
    int pageCount() const;
    QList<QRect> m_slots, m_pageRects;
    QRect m_layoutArea;
    QRegion m_widgetFootprints;
    QVariantMap m_positions, m_tags;
    QSet<QString> m_expandedStacks, m_selection;
    bool m_showItems = true;
    QFont labelFont() const;
    ItemGeometry itemGeometry(int index, const QFontMetrics& metrics, bool sideLabel, bool info) const;
    void repaintSelection(const QSet<QString>& previous);
    void updateMarquee(QPoint cursor);
    int itemAt(QPoint point) const;
    QRect itemRect(int index) const;
    QString dropFolder(QPoint point) const;
    void reload();
    void requestIcons();
    void openItem(int index);
    void addTagsMenu(class LiquidGlassMenu* menu, const QStringList& targets);
    void saveTags();
    QList<Item> m_items, m_desktopItems;
    QString m_dragTarget;
    QPoint m_dragOffset;
    QString m_desktop;
    QFileSystemWatcher m_files;
    QTimer m_reload;
    QFutureWatcher<Contents> m_scan;
    QFutureWatcher<Icons> m_icons;
    QSize m_spacing{104, 100};
    int m_iconSize = 54, m_page = 0, m_selected = -1, m_pressedItem = -1;
    QPoint m_press;
    QRect m_marquee;
    QSet<QString> m_selectionBeforePress;
    bool m_extendSelection = false;
    bool m_pressed = false, m_ready = false, m_scanAgain = false;
    bool m_scanning = false, m_loadingIcons = false;
    quint64 m_revision = 0;
    std::unique_ptr<LiquidGlassMenu> m_contextMenu;
    std::function<void()> m_contentsReady, m_wallpaperClicked;
    std::function<void(const QString&)> m_settingsRequested, m_showInFiles, m_reportError;
};
