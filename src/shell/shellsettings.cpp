#include "ui/macdialog.h"
#include "ui/macfiledialog.h"
#include "shellsettings.h"
#include "shellpreferences.h"
#include "ui/settingsdialog.h"
#include "ui/textcontrols.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
namespace DesktopSettings {
namespace {
QComboBox *folderChoice(SettingsDialog &dialog, ShellPreferences *prefs, const ShellSetting &row)
{
    auto *combo = new MacComboBox(&dialog);
    const int presetCount = row.choices.size();
    const auto sync = [combo, prefs, key = row.key, choices = row.choices] {
        const QSignalBlocker blocker(combo);
        const QVariant value = prefs->value(key);
        const QString folder = QUrl(value.toString()).toLocalFile();
        const QString path = QDir::toNativeSeparators(folder);
        combo->clear();
        combo->addItems(choices);
        if (!folder.isEmpty()) {
            const QString name = QFileInfo(folder).fileName();
            combo->addItem(QIcon(QStringLiteral(":/desktop/folder.png")), name.isEmpty() ? path : name);
            combo->setItemData(choices.size(), path, Qt::ToolTipRole);
        }
        combo->addItem(QStringLiteral("其他…"));
        combo->setCurrentIndex(folder.isEmpty() ? value.toInt() : choices.size());
        combo->setToolTip(path);
    };
    sync();
    QObject::connect(prefs, &ShellPreferences::changed, combo,
                     [sync, key = row.key](const QString &changed) {
                         if (changed == key)
                             sync();
                     });
    QObject::connect(combo, &QComboBox::activated, combo,
                     [combo, &dialog, prefs, sync, presetCount, key = row.key](int index) {
                         if (index < presetCount) {
                             if (!prefs->setValue(key, index))
                                 sync();
                             return;
                         }
                         if (index != combo->count() - 1)
                             return;

                         sync();
                         const QString initial = QUrl(prefs->value(key).toString()).toLocalFile();
                         auto *picker = new MacFileDialog(&dialog, QStringLiteral("选取文件夹"),
                                                          MacFileDialog::Directory, initial);
                         picker->setAttribute(Qt::WA_DeleteOnClose);
                         QObject::connect(picker, &QDialog::accepted, combo, [picker, prefs, key] {
                             prefs->setValue(key, QUrl::fromLocalFile(picker->selectedFile()).toString(QUrl::FullyEncoded));
                         });
                         picker->open();
                     });
    return combo;
}
}
void flushPending(SettingsDialog &dialog) {
    const auto timers = dialog.findChildren<QTimer *>("desktopSettingWrite");
    for (auto *timer : timers)
        if (timer->isActive()) {
            timer->stop();
            QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
        }
    // Hiding or destroying the window need not move focus out of every editor.
    // Commit only changed fields; untouched fields must not overwrite preferences.
    for (auto *editor : dialog.findChildren<QWidget *>())
        if (editor->property("desktopSettingDirty").toBool())
            QMetaObject::invokeMethod(editor, "editingFinished", Qt::DirectConnection);
}
void populate(SettingsDialog &dialog) {
    auto *prefs = ShellPreferences::instance();
    QHash<QString, QVBoxLayout *> groups;
    const QHash<QString, SettingsDialog::Page> pages = {
        {"Appearance", SettingsDialog::Appearance},
        {"Desktop", SettingsDialog::Desktop},
        {"MenuBar", SettingsDialog::MenuBar},
        {"Windows", SettingsDialog::Windows},
        {"Notifications", SettingsDialog::Notifications}};
    for (const auto &row : ShellPreferences::schema()) {
        const QString id = row.page + "/" + row.group;
        auto *group = groups.value(id);
        if (!group) {
            group = dialog.addGroup(pages.value(row.page), row.group);
            groups.insert(id, group);
        }
        QWidget *control = nullptr;
        if (row.kind == ShellSetting::Toggle) {
            auto *toggle = new QCheckBox(&dialog);
            toggle->setChecked(prefs->value(row.key, row.initial).toBool());
            QObject::connect(toggle, &QCheckBox::toggled, &dialog,
                             [prefs, key = row.key](bool value) { prefs->setValue(key, value); });
            control = toggle;
            QObject::connect(prefs, &ShellPreferences::changed, toggle,
                             [toggle, prefs, key = row.key](const QString &changed) {
                                 if (changed == key) {
                                     QSignalBlocker blocker(toggle);
                                     toggle->setChecked(prefs->value(key).toBool());
                                 }
                             });
        } else if (row.kind == ShellSetting::Choice) {
            auto *combo = new MacComboBox(&dialog);
            combo->addItems(row.choices);
            combo->setCurrentIndex(
                qBound(0, prefs->value(row.key, row.initial).toInt(), int(row.choices.size()) - 1));
            QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog,
                             [prefs, key = row.key](int value) { prefs->setValue(key, value); });
            control = combo;
            QObject::connect(prefs, &ShellPreferences::changed, combo,
                             [combo, prefs, key = row.key](const QString &changed) {
                                 if (changed == key) {
                                     QSignalBlocker blocker(combo);
                                     combo->setCurrentIndex(prefs->value(key).toInt());
                                 }
                             });
        } else if (row.kind == ShellSetting::FolderChoice) {
            control = folderChoice(dialog, prefs, row);
        } else if (row.kind == ShellSetting::Slider) {
            auto *holder = new QWidget(&dialog);
            auto *layout = new QHBoxLayout(holder);
            layout->setContentsMargins(0, 0, 0, 0);
            auto *slider = new QSlider(Qt::Horizontal, holder);
            slider->setRange(row.minimum, row.maximum);
            slider->setValue(prefs->value(row.key, row.initial).toInt());
            auto *value = new AppText::Label(QString::number(slider->value()), holder);
            value->setMinimumWidth(40);
            layout->addWidget(slider, 1);
            layout->addWidget(value);
            slider->setObjectName(row.key);
            slider->setAccessibleName(row.label);
            auto *settle = new QTimer(slider);
            settle->setObjectName("desktopSettingWrite");
            settle->setSingleShot(true);
            settle->setInterval(35);
            QObject::connect(slider, &QSlider::valueChanged, settle, [value, settle](int number) {
                value->setText(QString::number(number));
                if (!settle->isActive())
                    settle->start();
            });
            QObject::connect(settle, &QTimer::timeout, slider, [prefs, slider, key = row.key] {
                prefs->setValue(key, slider->value());
            });
            QObject::connect(slider, &QSlider::sliderReleased, slider,
                             [prefs, slider, settle, key = row.key] {
                                 settle->stop();
                                 prefs->setValue(key, slider->value());
                             });
            QObject::connect(prefs, &ShellPreferences::changed, slider,
                             [prefs, slider, value, key = row.key](const QString &changed) {
                                 if (changed == key && !slider->isSliderDown()) {
                                     QSignalBlocker b(slider);
                                     slider->setValue(prefs->value(key).toInt());
                                     value->setText(QString::number(slider->value()));
                                 }
                             });
            control = holder;
        } else if (row.kind == ShellSetting::Action) {
            auto *button = new QPushButton(QStringLiteral("打开…"), &dialog);
            button->setAutoDefault(false);
            QObject::connect(
                button, &QPushButton::clicked, &dialog,
                [uri = row.initial.toString()] { QDesktopServices::openUrl(QUrl(uri)); });
            control = button;
        } else if (row.key.startsWith("shell/shortcuts/")) {
            auto *editor = new QKeySequenceEdit(
                QKeySequence(prefs->value(row.key, row.initial).toString()), &dialog);
            editor->setMaximumSequenceLength(1);
            QObject::connect(editor, &QKeySequenceEdit::keySequenceChanged, editor,
                             [editor] { editor->setProperty("desktopSettingDirty", true); });
            QObject::connect(editor, &QKeySequenceEdit::editingFinished, &dialog,
                             [prefs, editor, key = row.key] {
                                 editor->setProperty("desktopSettingDirty", false);
                                 prefs->setValue(key, editor->keySequence().toString(
                                                          QKeySequence::PortableText));
                             });
            QObject::connect(prefs, &ShellPreferences::changed, editor,
                             [prefs, editor, key = row.key](const QString &changed) {
                                 if (changed != key)
                                     return;
                                 editor->setProperty("desktopSettingDirty", false);
                                 const QKeySequence next(prefs->value(key).toString());
                                 if (editor->keySequence() != next) {
                                     QSignalBlocker blocker(editor);
                                     editor->setKeySequence(next);
                                 }
                             });
            control = editor;
        } else {
            auto *text = new AppText::LineEdit(&dialog);
            text->setText(prefs->value(row.key, row.initial).toString());
            text->setClearButtonEnabled(true);
            if (row.key == "shell/search/directories")
                text->setPlaceholderText(QStringLiteral("留空使用默认文件夹"));
            QObject::connect(text, &QLineEdit::textChanged, text,
                             [text] { text->setProperty("desktopSettingDirty", true); });
            QObject::connect(
                text, &QLineEdit::editingFinished, &dialog,
                [prefs, text, key = row.key] {
                    text->setProperty("desktopSettingDirty", false);
                    prefs->setValue(key, text->text().trimmed());
                });
            QObject::connect(prefs, &ShellPreferences::changed, text,
                             [prefs, text, key = row.key](const QString &changed) {
                                 if (changed != key)
                                     return;
                                 text->setProperty("desktopSettingDirty", false);
                                 const QString next = prefs->value(key).toString();
                                 if (text->text() != next) {
                                     QSignalBlocker blocker(text);
                                     text->setText(next);
                                 }
                             });
            control = text;
        }
        if (control) {
            if (control->objectName().isEmpty())
                control->setObjectName(row.key);
            control->setAccessibleName(row.label);
            dialog.addRow(group, row.label, control, row.description);
        }
    }
    auto *error = new AppText::Label(&dialog);
    error->setWordWrap(true);
    error->hide();
    auto *general = dialog.addGroup(SettingsDialog::Desktop);
    general->addWidget(error);
    QObject::connect(prefs, &ShellPreferences::saveFailed, error, [error](const QString &text) {
        error->setText(text);
        error->show();
    });
    const QList<QPair<QString, QString>> tips = {
        {"设备专有功能", "键盘亮度、耳机降噪/通透/"
                         "空间音频、原彩显示取决于设备驱动。控制中心显示实际能力"
                         "，并提供设备或 Windows 设置入口。"},
        {"文档与虚拟桌面", "第三方应用的标签页、保存询问与退出恢复由对应应用控制。Windows "
                           "虚拟桌面和切换策略可在系统多任务设置配置。"}};
    auto *capabilities = dialog.addGroup(SettingsDialog::Windows, QStringLiteral("系统能力"));
    for (const auto &tip : tips)
        dialog.addRow(capabilities, tip.first, nullptr, tip.second);
    auto *links = dialog.addGroup(SettingsDialog::MenuBar, QStringLiteral("更多控制"));
    auto *edit = new QPushButton(QStringLiteral("编辑控制…"), &dialog);
    edit->setAutoDefault(false);
    edit->setObjectName("editDesktopControls");
    dialog.addRow(links, QStringLiteral("控制中心"), edit);
    QObject::connect(edit, &QPushButton::clicked, &dialog, [] {
        if (auto *shell = qApp->property("desktopShellController").value<QObject *>())
            QMetaObject::invokeMethod(shell, "dispatch", Qt::QueuedConnection,
                                      Q_ARG(QString, QStringLiteral("panel:edit")));
    });
}
} // namespace DesktopSettings
