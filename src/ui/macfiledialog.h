#pragma once
#include "macdialog.h"
#include <memory>

class QFileSystemModel;
class QFileIconProvider;
class QTreeView;
class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;

class MacFileDialog final : public MacDialog {
  public:
    enum Mode { Open, Save, Directory };
    MacFileDialog(QWidget *parent, const QString &title, Mode mode, const QString &initial = {},
                  const QString &filter = {});
    ~MacFileDialog() override;
    QString selectedFile() const { return m_selected; }
    static QString getOpenFileName(QWidget *, const QString &title, const QString &initial = {},
                                   const QString &filter = {});
    static QString getSaveFileName(QWidget *, const QString &title, const QString &initial = {},
                                   const QString &filter = {});

  protected:
    void accept() override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    friend class WidgetRegression;
    void navigate(const QString &path, bool remember = true);
    void updateFilter();
    void updateHistory();
    void newFolder();
    void showError(const QString &error);
    Mode m_mode;
    QString m_directory, m_selected, m_defaultSuffix;
    QStringList m_history;
    int m_historyIndex = -1;
    std::unique_ptr<QFileIconProvider> m_icons;
    QFileSystemModel *m_model = nullptr;
    QTreeView *m_files = nullptr;
    QLineEdit *m_location = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_search = nullptr;
    QComboBox *m_filter = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_back = nullptr;
    QPushButton *m_forward = nullptr;
};
