#include "maccolordialog.h"
#include "ui/settings/settingsappearance.h"
#include "ui/settings/textcontrols.h"
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>
#include <functional>

class MacColorPreset final : public QPushButton {
  public:
    MacColorPreset(const QColor &color, QWidget *parent) : QPushButton(parent), m_color(color) {
        setFixedSize(28, 28);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setObjectName("macColorPreset");
        setStyleSheet(
            QStringLiteral("QPushButton{min-width:28px;max-width:28px;min-height:28px;max-height:"
                           "28px;padding:0;border:0;background:transparent;}"));
        setAutoDefault(false);
        setCursor(Qt::PointingHandCursor);
    }

    QSize sizeHint() const override { return QSize(28, 28); }
    QSize minimumSizeHint() const override { return QSize(28, 28); }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF circle = QRectF(rect()).adjusted(3, 3, -3, -3);
        p.setPen(QPen(SettingsAppearance::color(window(), "separator"), 1));
        p.setBrush(isDown() ? m_color.darker(112) : m_color);
        p.drawEllipse(circle);
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(SettingsAppearance::color(window(), "accent"), 2));
            p.drawEllipse(circle.adjusted(-2, -2, 2, 2));
        }
    }

  private:
    QColor m_color;
};
class MacHueSlider final : public QSlider {
  public:
    explicit MacHueSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent) {
        setFixedHeight(26);
        setFocusPolicy(Qt::StrongFocus);
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF track(9, (height() - 12.) / 2, qMax(1, width() - 18), 12);
        QLinearGradient hue(track.topLeft(), track.topRight());
        for (int i = 0; i <= 6; ++i)
            hue.setColorAt(i / 6., QColor::fromHsvF(i == 6 ? 0 : i / 6., 1, 1));
        p.setPen(Qt::NoPen);
        p.setBrush(hue);
        p.drawRoundedRect(track, 6, 6);
        const QPointF center(
            track.left() +
                track.width() *
                    QStyle::sliderPositionFromValue(minimum(), maximum(), value(), 10000) / 10000.,
            height() / 2.);
        p.setPen(QPen(SettingsAppearance::color(window(), "separator"), 1));
        p.setBrush(Qt::white);
        p.drawEllipse(center, 9, 9);
        if (hasFocus()) {
            p.setPen(QPen(SettingsAppearance::color(window(), "accent"), 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(center, 11, 11);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) {
            QSlider::mousePressEvent(event);
            return;
        }
        setFocus();
        setSliderDown(true);
        select(event->position().x());
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (isSliderDown()) {
            select(event->position().x());
            event->accept();
        } else
            QSlider::mouseMoveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && isSliderDown()) {
            select(event->position().x());
            setSliderDown(false);
            event->accept();
        } else
            QSlider::mouseReleaseEvent(event);
    }

  private:
    void select(qreal x) {
        setValue(
            QStyle::sliderValueFromPosition(minimum(), maximum(),
                                            qRound(qBound(0., x - 9, qreal(qMax(1, width() - 18))) *
                                                   10000. / qMax(1, width() - 18)),
                                            10000));
    }
};
class MacColorPlane final : public QWidget {
  public:
    explicit MacColorPlane(QWidget *parent) : QWidget(parent) {
        setObjectName("macColorPlane");
        setAccessibleName(QStringLiteral("颜色饱和度和明度"));
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::CrossCursor);
        setMinimumSize(280, 180);
    }
    void setColor(float hue, float saturation, float value) {
        m_hue = hue;
        m_saturation = saturation;
        m_value = value;
        update();
    }
    std::function<void(float, float)> changed;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
        QPainterPath outline;
        outline.addRoundedRect(area, 9, 9);
        p.setClipPath(outline);
        p.fillRect(area, QColor::fromHsvF(m_hue, 1, 1));
        QLinearGradient white(area.topLeft(), area.topRight());
        white.setColorAt(0, Qt::white);
        white.setColorAt(1, Qt::transparent);
        p.fillRect(area, white);
        QLinearGradient black(area.topLeft(), area.bottomLeft());
        black.setColorAt(0, Qt::transparent);
        black.setColorAt(1, Qt::black);
        p.fillRect(area, black);
        p.setClipping(false);
        const QPointF point(area.left() + m_saturation * area.width(),
                            area.top() + (1 - m_value) * area.height());
        p.setPen(QPen(Qt::black, 3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(point, 6, 6);
        p.setPen(QPen(Qt::white, 2));
        p.drawEllipse(point, 6, 6);
        if (hasFocus()) {
            p.setPen(QPen(SettingsAppearance::color(window(), "accent"), 2));
            p.drawPath(outline);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            setFocus();
            pick(event->position());
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons().testFlag(Qt::LeftButton))
            pick(event->position());
    }
    void keyPressEvent(QKeyEvent *event) override {
        const float step = event->modifiers().testFlag(Qt::ShiftModifier) ? .1f : .01f;
        float s = m_saturation, v = m_value;
        switch (event->key()) {
        case Qt::Key_Left:
            s -= step;
            break;
        case Qt::Key_Right:
            s += step;
            break;
        case Qt::Key_Up:
            v += step;
            break;
        case Qt::Key_Down:
            v -= step;
            break;
        default:
            QWidget::keyPressEvent(event);
            return;
        }
        if (changed)
            changed(qBound(0.f, s, 1.f), qBound(0.f, v, 1.f));
        event->accept();
    }

  private:
    void pick(const QPointF &point) {
        if (changed)
            changed(qBound(0.f, float((point.x() - 1) / qMax(1, width() - 2)), 1.f),
                    qBound(0.f, float(1 - (point.y() - 1) / qMax(1, height() - 2)), 1.f));
    }
    float m_hue = 0, m_saturation = 0, m_value = 1;
};
class MacColorSwatch final : public QWidget {
  public:
    explicit MacColorSwatch(QWidget *parent) : QWidget(parent) { setFixedSize(68, 58); }
    QColor color;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath outline;
        outline.addRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 9, 9);
        p.setClipPath(outline);
        p.fillRect(rect(), Qt::white);
        for (int y = 0; y < height(); y += 8)
            for (int x = 0; x < width(); x += 8)
                if ((x / 8 + y / 8) % 2)
                    p.fillRect(x, y, 8, 8, QColor("#bfc2c9"));
        p.fillRect(rect(), color);
        p.setClipping(false);
        p.setPen(QColor("#888888"));
        p.drawPath(outline);
    }
};

MacColorDialog::MacColorDialog(const QColor &initial, QWidget *parent, const QString &title)
    : MacDialog(parent) {
    setObjectName("macColorDialog");
    setWindowTitle(title);
    setWindowModality(parent ? Qt::WindowModal : Qt::ApplicationModal);
    auto *root = new QVBoxLayout(body());
    root->setContentsMargins(23, 19, 23, 22);
    root->setSpacing(15);
    m_plane = new MacColorPlane(body());
    root->addWidget(m_plane, 1);
    m_hueSlider = new MacHueSlider(body());
    m_hueSlider->setObjectName("macHueSlider");
    m_hueSlider->setAccessibleName(QStringLiteral("色相"));
    m_hueSlider->setRange(0, 359);
    root->addWidget(m_hueSlider);
    auto *presets = new QHBoxLayout;
    const QStringList colors{"#ff453a", "#ff9f0a", "#ffd60a", "#30d158", "#64d2ff",
                             "#0a84ff", "#bf5af2", "#ff375f", "#ffffff", "#000000"};
    for (const auto &color : colors) {
        auto *button = new MacColorPreset(QColor(color), body());
        button->setAccessibleName(color);
        button->setToolTip(color);
        presets->addWidget(button);
        connect(button, &QPushButton::clicked, this,
                [this, color] { setCurrentColor(QColor(color)); });
    }
    root->addLayout(presets);
    auto *values = new QGridLayout;
    values->setHorizontalSpacing(9);
    m_swatch = new MacColorSwatch(body());
    m_swatch->setObjectName("macColorSwatch");
    values->addWidget(m_swatch, 0, 0, 2, 1);
    const QStringList labels{"R", "G", "B", QStringLiteral("Alpha")};
    for (int i = 0; i < 4; ++i) {
        auto *label = new AppText::Label(labels[i], body());
        label->setProperty("secondary", true);
        label->setAlignment(Qt::AlignCenter);
        values->addWidget(label, 0, i + 1);
        auto *component = new AppText::SpinBox(body());
        component->setRange(0, 255);
        component->setObjectName(QStringLiteral("macColor%1").arg(labels[i]));
        component->setAccessibleName(QStringList{QStringLiteral("红"), QStringLiteral("绿"),
                                                 QStringLiteral("蓝"), QStringLiteral("不透明度")}
                                         .at(i));
        component->setButtonSymbols(QAbstractSpinBox::NoButtons);
        component->setFixedWidth(65);
        values->addWidget(component, 1, i + 1);
        m_components[i] = component;
        connect(component, &QSpinBox::valueChanged, this, [this] {
            setCurrentColor(QColor(m_components[0]->value(), m_components[1]->value(),
                                   m_components[2]->value(), m_components[3]->value()));
        });
    }
    root->addLayout(values);
    auto *hexRow = new QHBoxLayout;
    hexRow->addWidget(new AppText::Label(QStringLiteral("十六进制"), body()));
    m_hex = new AppText::LineEdit(body());
    m_hex->setObjectName("macColorHex");
    m_hex->setAccessibleName(QStringLiteral("颜色十六进制值，含透明度时为 AARRGGBB"));
    m_hex->setMaxLength(9);
    hexRow->addWidget(m_hex, 1);
    root->addLayout(hexRow);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, body());
    buttons->button(QDialogButtonBox::Ok)->setProperty("primary", true);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_hex, &QLineEdit::textEdited, this, [this](const QString &text) {
        const QColor color(text);
        if (!color.isValid())
            return;
        const int cursor = m_hex->cursorPosition();
        setCurrentColor(color);
        m_hex->setText(text);
        m_hex->setCursorPosition(cursor);
    });
    connect(m_hex, &QLineEdit::editingFinished, this, [this] { setCurrentColor(m_color); });
    connect(m_hueSlider, &QSlider::valueChanged, this, [this](int hue) {
        m_hue = hue / 360.f;
        setCurrentColor(
            QColor::fromHsvF(m_hue, m_color.hsvSaturationF(), m_color.valueF(), m_color.alphaF()));
    });
    m_plane->changed = [this](float saturation, float value) {
        setCurrentColor(QColor::fromHsvF(m_hue, saturation, value, m_color.alphaF()));
    };
    setCurrentColor(initial.isValid() ? initial : QColor(Qt::white));
    resize(440, 510);
}
void MacColorDialog::setCurrentColor(const QColor &color) {
    if (!color.isValid())
        return;
    m_color = color.toRgb();
    if (color.hsvHueF() >= 0)
        m_hue = color.hsvHueF();
    m_plane->setColor(m_hue, color.hsvSaturationF(), color.valueF());
    m_swatch->color = color;
    m_swatch->update();
    const QSignalBlocker hueBlock(m_hueSlider);
    m_hueSlider->setValue(qRound(m_hue * 360) % 360);
    const int values[] = {color.red(), color.green(), color.blue(), color.alpha()};
    for (int i = 0; i < 4; ++i) {
        const QSignalBlocker blocker(m_components[i]);
        m_components[i]->setValue(values[i]);
    }
    m_hex->setText(color.name(color.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb).toUpper());
}
QColor MacColorDialog::getColor(const QColor &initial, QWidget *parent, const QString &title) {
    MacColorDialog dialog(initial, parent, title);
    return dialog.exec() == QDialog::Accepted ? dialog.currentColor() : QColor();
}
