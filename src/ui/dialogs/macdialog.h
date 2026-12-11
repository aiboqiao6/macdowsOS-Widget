#pragma once

#include <QDialog>
#include <QComboBox>
#include <QPointer>
#include <QStringList>

class MacComboBox final : public QComboBox {
  public:
    using QComboBox::QComboBox;
    void showPopup() override;
};

class QLabel;
class QComboBox;
class QPushButton;
class QVBoxLayout;
class MacAlertSurface;
class QScrollArea;
class QBoxLayout;
class QResizeEvent;

// Project-owned chrome. Qt retains input, accessibility and dialog result handling.
class MacDialog : public QDialog {
  public:
    enum class Presentation { Window, Alert };
    explicit MacDialog(QWidget *parent = nullptr, Qt::WindowFlags type = Qt::Dialog,
                       Presentation presentation = Presentation::Window);
    ~MacDialog() override;
    QWidget *body() const { return m_body; }
    void setDarkAppearance(bool dark);
    void setResizable(bool enabled);
    bool isResizable() const { return m_resizable; }
    void setVisible(bool visible) override;

  protected:
    bool event(QEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void changeEvent(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    bool nativeEvent(const QByteArray &, void *, qintptr *) override;

  private:
    void applyTheme();
    void prepareControls();
    MacAlertSurface *m_alertSurface = nullptr;
    bool m_alert = false;
    QWidget *m_body = nullptr;
    QWidget *m_toolbar = nullptr;
    QLabel *m_title = nullptr;
    QPushButton *m_minimize = nullptr;
    QPushButton *m_zoom = nullptr;
    WId m_registeredWindow = 0;
    bool m_resizable = false;
    bool m_dragging = false;
    bool m_applyingTheme = false;
    QPoint m_dragOffset;
};

class MacMessageDialog final : public MacDialog {
  public:
    enum Choice { Cancel, Accept, Discard };
    enum class Symbol { Application, Trash };
    enum class Buttons { Confirm, Acknowledge };
    MacMessageDialog(QWidget *parent, const QString &title, const QString &message,
                     const QString &action = QStringLiteral("好"), bool destructive = false,
                     const QString &discard = {}, Symbol symbol = Symbol::Application,
                     Buttons buttons = Buttons::Confirm);
    static bool confirm(QWidget *parent, const QString &title, const QString &message,
                        const QString &action, bool destructive = false,
                        Symbol symbol = Symbol::Application);
    QPushButton *actionButton() const { return m_action; }

  protected:
    bool event(QEvent *) override;
    void showEvent(QShowEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;

  private:
    void fitToScreen();
    void reflowContent(int contentWidth);
    QPushButton *m_action = nullptr;
    QScrollArea *m_scroll = nullptr;
    QWidget *m_content = nullptr;
    QBoxLayout *m_actions = nullptr;
    int m_preferredWidth = 416;
    bool m_ready = false;
    bool m_fitting = false;
};

namespace MacUi {
void install();
void showChoices(QComboBox *combo, QWidget *host);
} // namespace MacUi
