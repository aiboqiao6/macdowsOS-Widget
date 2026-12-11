#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QImage>
#include <QHash>
#include <QVariantAnimation>
#include <QPoint>
#include <QTimer>
#include <QChronoTimer>
#include <QVariant>
#include <QRegion>
#include <QSet>
#include "rendering/qtglassflowscene.h"
#include <functional>
#include <memory>

class LiquidGlassMenu;

class DesktopItems final : public QtGlassFlowScene {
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
    void paintOverlay(QPainter&) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dragLeaveEvent(QDragLeaveEvent*) override;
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
    struct IconGroup {
        enum Alignment { Left, Center, Right };
        enum TitleSize { Small, Medium, Large };
        QRect bounds;
        QStringList members;
        QSize cells;
        QString title;
        Alignment alignment = Left;
        TitleSize titleSize = Medium;
        bool titleBelow = false;

        QString displayTitle() const;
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
    void rebuildStacks(bool animate = false);
    void toggleStack(const QString& id);
    void layoutPage();
    QHash<QString, QRect> displayedLooseItems() const;
    void animateAvoidance(const QHash<QString, QRect>& previous);
    void setDragPlacements(QHash<QString, QRect> placements);
    QRect previewItemPlacement(int index, QPoint topLeft);
    QRect itemPlacement(int index, QPoint topLeft, QList<QRect>* layout = nullptr) const;
    bool movesWithDrag(int index, int candidate) const;
    bool moveItem(int index, QPoint topLeft);
    int draggedItem() const;
    void clearDragPreview();
    bool manualPlacement() const;
    void cleanUp(int sort);
    void savePositions();
    int looseItemCount() const { return int(m_items.size()) - m_groupItemCount; }
    QList<int> visibleItems(bool includeFadingMembers = false) const;
    void loadIconGroups();
    void saveIconGroups();
    int groupOf(const QString& target) const;
    int groupAt(QPoint point, bool settled = false) const;
    QRect fitGroup(QPoint origin, QSize cells) const;
    bool groupFits(int index, const QRect& bounds) const;
    bool adjustGroup(int index, QPoint origin, QSize cells);
    QRect groupHandle(const QRect& bounds) const;
    QRect displayedGroupBounds(int index) const;
    QRect groupTitleBand(int index) const;
    QRect groupPreviewBounds(int index, const QRect& bounds, bool compact) const;
    QRect groupPreviewHit(int index) const;
    qreal groupCompactMix(int index) const;
    void resetGroupResize();
    void syncGroupGlass(int index);
    LiquidGlassMenu* prepareDesktopMenu();
    void addGroupMenu(LiquidGlassMenu* menu, int index);
    void openGroupPreview(int index);
    QRect groupDrop(QPoint point, bool explicitGroup, bool commit);
    void removeFromGroups(const QStringList& targets);
    QRegion layoutGroups();
    bool groupUsesLightInk() const;
    void paintGroups(QPainter& painter);
    void resizeGroupFromPointer(QPoint point);
    int pageCapacity() const;
    int pageCount() const;
    QList<QRect> m_slots, m_pageRects;
    QHash<QString, QRect> m_avoidanceStart, m_dragPlacements;
    QRegion m_avoidanceDamage;
    QVariantAnimation m_avoidance;
    QRect m_layoutArea;
    QRegion m_reservedFootprints;
    QRegion m_widgetFootprints;
    QList<IconGroup> m_groups;
    QList<QRect> m_groupRects;
    QList<QList<int>> m_groupMembers;
    QList<int> m_groupShapes;
    QHash<QString, QRect> m_groupItemRects;
    void refreshGroupBackdrop();
    QChronoTimer m_groupBackdropTimer;
    bool m_groupBackdropPending = false;
    QImage m_groupBackdrop;
    QRect m_groupBackdropRect;
    struct GroupMemberVisual {
        QRect bounds;
        qreal opacity = 0.;
    };
    GroupMemberVisual groupMemberVisual(int index) const;
    struct GroupResize {
        int index = -1;
        QRect bounds;
        qreal compactMix = 0.;
        QHash<QString, GroupMemberVisual> members;
    };
    GroupResize m_groupResize;
    QVariantAnimation m_groupResizeAnimation;
    QRect m_groupPressBounds;
    int m_groupItemCount = 0, m_editingGroup = -1;
    bool m_resizingGroup = false;
    QVariantMap m_positions, m_tags;
    QSet<QString> m_expandedStacks, m_selection;
    bool m_showItems = true;
    QFont labelFont() const;
    static const QImage& itemImage(const Item& item);
    static void paintItemImage(QPainter& painter, const QRect& bounds, const Item& item);
    ItemGeometry itemGeometry(int index, const QFontMetrics& metrics, bool sideLabel, bool info,
                              bool settled = false) const;
    void repaintSelection(const QSet<QString>& previous);
    void updateMarquee(QPoint cursor);
    int itemAt(QPoint point, bool settled = false) const;
    QRect itemRect(int index, bool settled = false) const;
    QString dropFolder(QPoint point, bool settled = false) const;
    void reload();
    void requestIcons();
    void openItem(int index);
    void openItem(const Item& item);
    void addTagsMenu(class LiquidGlassMenu* menu, const QStringList& targets);
    void saveTags();
    QList<Item> m_items, m_desktopItems;
    QString m_dragTarget;
    QPoint m_dragOffset;
    bool m_dragPreviewVisible = false;
    bool m_draggingVisual = false;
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
