#pragma once
#include "ui/dialogs/windowtransitions.h"
#include "shell/shellsurface.h"
#include <QImage>
#include <QPointer>
#include <QHash>
#include <QStringList>
#include <QVariantAnimation>
class MenuBarWindow;
class SystemControls;
class QSlider;
class ControlGallery;
class QDragEnterEvent;
class QDropEvent;
class QDragMoveEvent;
class QDragLeaveEvent;
class ControlCenter final : public ShellSurface {
  public:
    ControlCenter(SystemControls *, std::function<void(const QString &)>, MenuBarWindow * = nullptr);
    void open(const QString &control, const QRect &anchor, QScreen *screen);
    void openDetail(const QString &id);
    void back();
    bool isEditing() const { return m_editing; }
    void startEditing();
    void finishEditing();
    void dismiss() override;
    bool isDismissing() const { return m_dismissing; }
    QString detail() const { return m_detail; }
    qreal transitionProgress() const { return m_progress; }

  protected:
    void paintOverlay(QPainter &) override;
    bool isOutsidePressExempt(const QPoint &) const override;
    QRegion popupInkFootprint() const override;
    bool hasPopupFocus() const override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;
    void showEvent(QShowEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;

  private:
    friend class WidgetRegression;
    struct Tile {
        QString id, title;
        QRectF rect;
        int object = -1;
        QPoint cell;
        QSize span;
    };
    void buildTiles();
    void updateShapes();
    QRect anchoredGeometry();
    void updateAnchorFromBar();
    void updateDetailSource();
    void animateDetail(qreal end);
    void animateVisibility(bool show);
    void synchronizeDetailHeight();
    void finishSharedTransition();
    void scheduleMotionFrame();
    void sampleSharedShape();
    bool detailTransitionRunning() const;
    void updateSliders();
    void paintTransitionTile(QPainter &, const Tile &);
    void paintTransitionSlider(QPainter &, QSlider *, const QRectF &, bool compact);
    void paintTile(QPainter &, const Tile &, bool preview = false);
    void paintDetail(QPainter &);
    void paintEditorHandles(QPainter &);
    void animateEditing(bool editing);
    void activateControl(const QString &);
    void activateBluetoothDevice(const QString &);
    QStringList availableControls() const;
    void updateGallery();
    void addControl(const QString &, const QPoint &cell = QPoint(-1, -1));
    void moveControl(const QString &, const QPoint &);
    void resizeControl(const QString &, const QSize &);
    QPoint gridCell(const QPointF &, bool nearest = false) const;
    QRectF gridRect(const QPoint &, const QSize &) const;
    void requestToggle(const QString &);
    qreal detailHeight(const QString &);
    qreal layoutDetail(QPainter *, const QString &);
    QRectF editorButtonRect() const;

    SystemControls *m_system;
    MenuBarWindow *m_bar;
    QPointer<QScreen> m_targetScreen;
    QRect m_anchor;
    std::function<void(const QString &)> m_action;
    QVector<Tile> m_tiles;
    QHash<QString, int> m_tileObjects;
    QString m_detail, m_brightnessDragTarget, m_anchorItem;
    QRectF m_source, m_destination, m_current, m_editorRect;
    WindowTransitions::OpacityFade m_visibilityAnimation;
    QVariantAnimation m_animation, m_heightAnimation, m_gridAnimation, m_editAnimation;
    qreal m_editProgress = 0;
    QHash<QString, QRectF> m_gridSources, m_gridTargets, m_gridInitialVelocities, m_gridVelocities;
    QSlider *m_volume;
    QSlider *m_brightness;
    bool m_building = false, m_dismissing = false, m_otherWifiExpanded = false, m_editing = false;
    bool m_editDragging = false, m_editResizing = false;
    QString m_editItem;
    QVector<Hit> m_rootTransitionHits;
    Hit m_transitionPressHit;
    bool m_transitionPress = false;
    bool m_motionFramePending = false;
    QRectF m_sharedShapeOffset;
    qreal m_sharedShapeRetargetProgress = 0.;
    QPointF m_editPress;
    QPoint m_dropCell{-1, -1};
    QSize m_resizeSpan;
    QPointer<ControlGallery> m_gallery;
    QStringList m_available;
    qreal m_springStart = 0, m_springTarget = 0, m_springInitialVelocity = 0, m_springVelocity = 0;
    qreal m_springResponse = .5;
    qreal m_heightStart = 0, m_heightTarget = 0, m_heightInitialVelocity = 0, m_heightVelocity = 0;
    qreal m_heightResponse = .5;
    qreal m_progress = 0, m_scale = 1, m_rootHeight = 0, m_sourceRadius = 0;
    qreal m_detailHeightLimit = 610;
    int m_detailScroll = 0, m_detailScrollMaximum = 0;
    QString m_paintHoverId, m_paintFocusId;
};
