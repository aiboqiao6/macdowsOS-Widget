#pragma once
#include "shellsurface.h"
#include <QImage>
#include <QPointer>
#include <QHash>
#include <QVariantAnimation>
class MenuBarWindow;
class SystemControls;
class QSlider;
class ControlCenter final : public ShellSurface {
  public:
    ControlCenter(SystemControls *, std::function<void(const QString &)>, MenuBarWindow * = nullptr);
    void open(const QString &control, const QRect &anchor, QScreen *screen);
    void openDetail(const QString &id);
    void back();
    void dismiss() override;
    bool isDismissing() const { return m_dismissing; }
    QString detail() const { return m_detail; }
    qreal transitionProgress() const { return m_progress; }

  protected:
    void paintOverlay(QPainter &) override;
    bool isOutsidePressExempt(const QPoint &) const override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;
    void showEvent(QShowEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

  private:
    friend class WidgetRegression;
    struct Tile {
        QString id, title;
        QRectF rect;
        int object = -1;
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
    void updateSliders();
    void paintTile(QPainter &, const Tile &);
    void paintDetail(QPainter &);
    void paintEdit(QPainter &);
    void requestToggle(const QString &);
    qreal detailHeight(const QString &) const;
    QRectF editorButtonRect() const;
    void reorder(const QString &, int direction);
    SystemControls *m_system;
    MenuBarWindow *m_bar;
    QPointer<QScreen> m_targetScreen;
    QRect m_anchor;
    std::function<void(const QString &)> m_action;
    QVector<Tile> m_tiles;
    QHash<QString, int> m_tileObjects;
    QString m_detail, m_brightnessDragTarget;
    QRectF m_source, m_destination, m_current, m_editorRect;
    QImage m_rootFrame;
    QVariantAnimation m_animation, m_heightAnimation, m_visibilityAnimation;
    QSlider *m_volume;
    QSlider *m_brightness;
    bool m_building = false, m_dismissing = false;
    qreal m_progress = 0, m_scale = 1, m_rootHeight = 0, m_sourceRadius = 0;
    int m_detailScroll = 0, m_detailScrollMaximum = 0;
};
