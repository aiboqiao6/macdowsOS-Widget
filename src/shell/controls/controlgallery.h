#pragma once
#include "ui/dialogs/windowtransitions.h"
#include "shell/shellsurface.h"
#include <QVector>
#include <QSize>
#include <QVariantAnimation>
#include <functional>
class QLineEdit;
class QMovie;
struct ControlGalleryItem {
    QString id, title, category, icon;
    QSize span;
};
class ControlGallery final : public ShellSurface {
public:
    ControlGallery(QWidget *owner, std::function<void(const QString &)> add,
                   std::function<void()> done,
                   std::function<void(QPainter &, const QRectF &, const QString &)> preview);
    void setCatalog(QVector<ControlGalleryItem>);
    bool isDragging() const { return m_dragActive; }
    void open(const QRect &workArea, const QRect &controlArea);
    void closeEditor();
protected:
    bool event(QEvent *) override;
    void paintOverlay(QPainter &) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;
private:
    static QRect galleryGeometry(const QRect &area, const QRect &controls);
    QRect m_workArea, m_controlArea;
    void layoutSearch();
    void animateVisibility(bool opening);
    WindowTransitions::OpacityFade m_visibility;
    bool m_closing = false;
    bool m_dragActive = false;
    QLineEdit *m_search;
    QMovie *m_intro;
    QVector<ControlGalleryItem> m_catalog;
    QString m_category, m_pressedItem;
    QPointF m_press;
    QRectF m_sidebar, m_content;
    int m_scroll = 0, m_scrollMax = 0, m_categoryScroll = 0, m_categoryScrollMax = 0;
    std::function<void(const QString &)> m_add;
    std::function<void()> m_done;
    std::function<void(QPainter &, const QRectF &, const QString &)> m_preview;
};
