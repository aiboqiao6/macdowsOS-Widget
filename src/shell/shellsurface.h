#pragma once
#include "rendering/liquidglasswidget.h"
#include <QRectF>
#include <QTimer>
#include <QVector>
#include <functional>

class ShellSurface : public LiquidGlassWidget {
  public:
    explicit ShellSurface(const QString &name, bool interactive = false);
    virtual void synchronizeMaterial();
    void present(const QRect &area, bool requestFocus = true);
    void setSurfaceRect(const QRectF &rect, qreal radius = 24);
    QColor ink() const;
    QColor mutedInk() const;
    void setDismissOnOutside(bool dismiss) { m_dismissOutside = dismiss; }

  protected:
    bool event(QEvent *) override;
    virtual void dismiss() { hide(); }
    virtual bool containsPopupPress(const QPoint &point) const;
    virtual QRegion popupInkFootprint() const { return {}; }
    void enableShapeInput();
    void synchronizeInputRegion();
    bool presentedFootprintContains(QPoint point) const { return m_frameFootprint.contains(point); }
    virtual bool isOutsidePressExempt(const QPoint &) const { return false; }
    virtual bool hasPopupFocus() const { return isActiveWindow(); }
    friend class WidgetRegression;
    struct Hit {
        QRectF rect;
        QString id, label;
        std::function<void()> activate;
        bool enabled = true;
    };
    QVector<Hit> m_hits;
    int m_hover = -1, m_keyboard = -1;
    QRectF m_surfaceRect;
    void addHit(QRectF rect, QString id, QString label, std::function<void()> activate,
                bool enabled = true);
    int hitAt(const QPointF &point) const;
    void setHoveredHit(int index);
    void cancelPressedHit() { m_pressedId.clear(); }
    void label(QPainter &p, const QRectF &rect, const QString &text, int pixels = 14,
               bool bold = false, const QColor &color = {},
               int flags = Qt::AlignLeft | Qt::AlignVCenter) const;
    bool drawReferenceIcon(QPainter &, const QRectF &, const QString &, const QColor &) const;
    void glyph(QPainter &p, const QRectF &rect, const QString &id, const QColor &color = {}) const;
    void batteryGlyph(QPainter &p, const QRectF &rect, int level, const QColor &color = {}) const;
    void button(QPainter &p, const QRectF &rect, const QString &title, bool selected = false);
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    QTimer m_footprintSettle;
    QRegion m_frameFootprint;
    WId m_footprintWindow = 0;
    bool m_footprintAwaitingSwap = false;
    bool m_dismissOutside = false, m_interactive = false, m_shapeInput = false;
    QString m_pressedId;
    quint64 m_presentationGeneration = 0;
};
