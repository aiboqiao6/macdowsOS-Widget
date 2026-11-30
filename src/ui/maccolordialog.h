#pragma once
#include "macdialog.h"
#include <QColor>
#include <array>

class QLineEdit;
class QSlider;
class QSpinBox;
class MacColorPlane;
class MacColorSwatch;

class MacColorDialog final : public MacDialog {
  public:
    explicit MacColorDialog(const QColor &initial, QWidget *parent = nullptr,
                            const QString &title = QStringLiteral("颜色"));
    QColor currentColor() const { return m_color; }
    void setCurrentColor(const QColor &color);
    static QColor getColor(const QColor &initial, QWidget *parent = nullptr,
                           const QString &title = QStringLiteral("颜色"));

  private:
    friend class WidgetRegression;
    QColor m_color;
    float m_hue = 0;
    MacColorPlane *m_plane = nullptr;
    MacColorSwatch *m_swatch = nullptr;
    QLineEdit *m_hex = nullptr;
    QSlider *m_hueSlider = nullptr;
    std::array<QSpinBox *, 4> m_components{};
};
