#include "ui/dialogs/macdialog.h"
#include "shellsettings.h"
#include "shellpreferences.h"
#include "ui/settings/settingsappearance.h"
#include "ui/settings/settingscontrolpaint.h"
#include "ui/settings/settingsdialog.h"
#include "ui/settings/textcontrols.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QSlider>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
namespace DesktopSettings {
namespace {
QComboBox *screenChoice(SettingsDialog &dialog, ShellPreferences *prefs, const QString &key)
{
    auto *combo = new MacComboBox(&dialog);
    const auto sync = [combo, prefs, key] {
        const QSignalBlocker blocker(combo);
        const QString selected = prefs->value(key).toString();
        combo->clear();
        combo->addItem(QStringLiteral("自动"), QString{});
        for (const auto *screen : QGuiApplication::screens()) {
            const QString name = screen->name();
            if (!name.isEmpty())
                combo->addItem(name, name);
        }
        int index = combo->findData(selected);
        if (index < 0) {
            index = combo->count();
            combo->addItem(QStringLiteral("%1（未连接）").arg(selected), selected);
            auto *model = qobject_cast<QStandardItemModel *>(combo->model());
            model->item(index)->setEnabled(false);
        }
        combo->setCurrentIndex(index);
    };
    sync();
    QObject::connect(qApp, &QGuiApplication::screenAdded, combo, sync);
    QObject::connect(qApp, &QGuiApplication::screenRemoved, combo, sync);
    QObject::connect(prefs, &ShellPreferences::changed, combo, [sync, key](const QString &changed) {
        if (changed == key)
            sync();
    });
    QObject::connect(combo, &QComboBox::currentIndexChanged, combo, [combo, prefs, sync, key](int index) {
        if (index >= 0 && !prefs->setValue(key, combo->itemData(index).toString()))
            sync();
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
namespace {
QWidget *settingControl(SettingsDialog &dialog, ShellPreferences *prefs, const ShellSetting &row) {
    QWidget *control = nullptr;
    if (row.key == "shell/display") {
        control = screenChoice(dialog, prefs, row.key);
    } else if (row.kind == ShellSetting::Toggle) {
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
        if (row.key == "shell/dock/minimizeAnimation") {
            for (int index : {3, 0, 1, 2})
                combo->addItem(row.choices.at(index), index);
        } else {
            for (qsizetype index = 0; index < row.choices.size(); ++index)
                combo->addItem(row.choices.at(index), int(index));
        }
        combo->setCurrentIndex(
            qMax(0, combo->findData(prefs->value(row.key, row.initial).toInt())));
        QObject::connect(combo, &QComboBox::currentIndexChanged, &dialog,
                         [prefs, combo, key = row.key](int index) {
                             if (index >= 0) prefs->setValue(key, combo->itemData(index));
                         });
        control = combo;
        QObject::connect(prefs, &ShellPreferences::changed, combo,
                         [combo, prefs, key = row.key](const QString &changed) {
                             if (changed == key) {
                                 QSignalBlocker blocker(combo);
                                 combo->setCurrentIndex(combo->findData(prefs->value(key).toInt()));
                             }
                         });
    } else if (row.kind == ShellSetting::Percent) {
        auto *size = new QSpinBox(&dialog);
        size->setRange(row.minimum, row.maximum);
        size->setSuffix(QStringLiteral(" %"));
        size->setSingleStep(5);
        size->setKeyboardTracking(false);
        size->setValue(prefs->value(row.key, row.initial).toInt());
        const auto sync = [size, prefs, key = row.key] {
            const QSignalBlocker blocker(size);
            size->setValue(prefs->value(key).toInt());
        };
        QObject::connect(size, &QSpinBox::valueChanged, size, [prefs, key = row.key, sync](int value) {
            if (!prefs->setValue(key, value))
                sync();
        });
        QObject::connect(prefs, &ShellPreferences::changed, size, [sync, key = row.key](const QString &changed) {
            if (changed == key)
                sync();
        });
        control = size;
    } else if (row.kind == ShellSetting::Slider) {
        auto *slider = new QSlider(Qt::Horizontal, &dialog);
        const bool magnification = row.key == "shell/dock/magnification";
        slider->setRange(row.minimum - int(magnification), row.maximum);
        slider->setTracking(true);
        SettingsAppearance::height(slider, "sliderHeight");
        new SettingsAppearance::FocusIndicator(&dialog, slider);
        const auto sync = [slider, prefs, row, magnification] {
            if (slider->isSliderDown())
                return;
            const QSignalBlocker blocker(slider);
            slider->setValue(magnification && !prefs->value("shell/dock/magnificationEnabled").toBool()
                ? slider->minimum() : prefs->value(row.key, row.initial).toInt());
        };
        sync();
        auto *settle = new QTimer(slider);
        settle->setObjectName("desktopSettingWrite");
        settle->setSingleShot(true);
        settle->setInterval(35);
        const auto write = [prefs, slider, row, magnification] {
            const int value = slider->value();
            if (magnification) {
                const bool enabled = value >= row.minimum;
                if (enabled)
                    prefs->setValue(row.key, value);
                prefs->setValue("shell/dock/magnificationEnabled", enabled);
            } else {
                prefs->setValue(row.key, value);
            }
        };
        QObject::connect(slider, &QSlider::valueChanged, settle, [settle] {
            if (!settle->isActive())
                settle->start();
        });
        QObject::connect(settle, &QTimer::timeout, slider, write);
        QObject::connect(slider, &QSlider::sliderReleased, slider, [settle, write] {
            settle->stop();
            write();
        });
        QObject::connect(prefs, &ShellPreferences::changed, slider, [sync, settle, row, magnification](const QString &key) {
            if (!settle->isActive() && (key == row.key || (magnification && key == "shell/dock/magnificationEnabled")))
                sync();
        });
        control = slider;
    } else if (row.kind == ShellSetting::Action) {
        auto *button = new QPushButton(QStringLiteral("打开…"), &dialog);
        button->setAutoDefault(false);
        QObject::connect(
            button, &QPushButton::clicked, &dialog,
            [uri = row.initial.toString()] { QDesktopServices::openUrl(QUrl(uri)); });
        control = button;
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
    control->setObjectName(row.key);
    control->setAccessibleName(row.label);
    return control;
}

void bindCheck(QCheckBox *check, ShellPreferences *prefs, const QString &key, int enabled = 1) {
    const auto sync = [check, prefs, key] {
        const QSignalBlocker blocker(check);
        check->setChecked(prefs->value(key).toBool());
    };
    sync();
    QObject::connect(prefs, &ShellPreferences::changed, check, [key, sync](const QString &changed) {
        if (changed == key)
            sync();
    });
    QObject::connect(check, &QCheckBox::toggled, check, [prefs, key, enabled](bool checked) {
        prefs->setValue(key, checked ? enabled : 0);
    });
}

QWidget *displayLocations(SettingsDialog &dialog, ShellPreferences *prefs,
                          const QString &desktop, const QString &stage) {
    auto *holder = new QWidget(&dialog);
    auto *layout = new QHBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    const QList<QPair<QString, QString>> options{{desktop, QStringLiteral("桌面上")},
                                               {stage, QStringLiteral("在台前调度中")}};
    for (const auto &[key, title] : options) {
        auto *check = new QCheckBox(title, holder);
        check->setProperty("inlineSettingCheck", true);
        check->setObjectName(key);
        bindCheck(check, prefs, key);
        layout->addWidget(check);
    }
    return holder;
}
}

void populate(SettingsDialog &dialog) {
    auto *prefs = ShellPreferences::instance();
    QHash<QString, ShellSetting> settings;
    for (const auto &row : ShellPreferences::schema())
        settings.insert(row.key, row);
    QObject::connect(prefs, &ShellPreferences::changed, &dialog, [&dialog, prefs](const QString &key) {
        if (key == "shell/theme")
            dialog.setDarkAppearance(prefs->dark());
    });
    auto *sliders = dialog.addGroup(SettingsDialog::Desktop, QStringLiteral("程序坞"));
    auto *sliderRow = new QHBoxLayout;
    for (const auto &[key, title] : QList<QPair<QString, QString>>{
             {"shell/dock/size", QStringLiteral("大小")}, {"shell/dock/magnification", QStringLiteral("放大")}}) {
        auto *column = new QVBoxLayout;
        column->addWidget(new AppText::Label(title, &dialog));
        column->addWidget(settingControl(dialog, prefs, settings.value(key)));
        auto *ends = new QHBoxLayout;
        ends->addWidget(new AppText::Label(key.endsWith("magnification") ? QStringLiteral("关闭  小") : QStringLiteral("小"), &dialog));
        ends->addStretch();
        ends->addWidget(new AppText::Label(QStringLiteral("大"), &dialog));
        column->addLayout(ends);
        sliderRow->addLayout(column, 1);
    }
    auto *sliderPanel = new QWidget(&dialog);
    sliderPanel->setLayout(sliderRow);
    SettingsAppearance::margins(sliderRow, "", "rowPadding", "", "rowPadding", "rowGap");
    sliders->addWidget(sliderPanel);
    auto *widgets = dialog.addGroup(SettingsDialog::Widgets, QStringLiteral("显示"));
    dialog.addRow(widgets, QStringLiteral("显示小组件"), displayLocations(dialog, prefs, "shell/widgets/desktop", "shell/widgets/stage"));
    auto *dim = new MacComboBox(&dialog);
    dim->setObjectName("shell/widgets/alwaysDim");
    dim->addItems({QStringLiteral("永不"), QStringLiteral("始终")});
    dim->setCurrentIndex(prefs->value("shell/widgets/alwaysDim").toBool());
    QObject::connect(dim, &QComboBox::currentIndexChanged, dim, [prefs](int index) {
        prefs->setValue("shell/widgets/alwaysDim", index == 1);
    });
    QObject::connect(prefs, &ShellPreferences::changed, dim, [prefs, dim](const QString &key) {
        if (key == "shell/widgets/alwaysDim") {
            const QSignalBlocker blocker(dim);
            dim->setCurrentIndex(prefs->value(key).toBool());
        }
    });
    dialog.addRow(widgets, settings.value("shell/widgets/alwaysDim").label, dim);
    const QHash<QString, SettingsDialog::Page> pages = {
        {"General", SettingsDialog::General},
        {"Appearance", SettingsDialog::Appearance},
        {"Material", SettingsDialog::Material},
        {"Desktop", SettingsDialog::Desktop},
        {"DesktopTakeover", SettingsDialog::DesktopTakeover},
        {"Widgets", SettingsDialog::Widgets},
        {"Windows", SettingsDialog::Windows},
        {"MenuBar", SettingsDialog::MenuBar},
        {"Controls", SettingsDialog::Controls},
        {"Search", SettingsDialog::Search},
        {"Notifications", SettingsDialog::Notifications}
    };
    const QStringList combined = {"shell/dock/size", "shell/dock/magnification",
                                  "shell/dock/magnificationEnabled", "shell/widgets/desktop",
                                  "shell/widgets/stage", "shell/widgets/alwaysDim"};
    QHash<QString, QVBoxLayout *> groups;
    for (const auto &row : ShellPreferences::schema()) {
        if (combined.contains(row.key) || row.key.startsWith("shell/shortcuts/"))
            continue;
        const auto page = pages.constFind(row.page);
        if (page == pages.cend())
            continue;
        const QString id = row.page + '/' + row.group;
        auto *group = groups.value(id);
        if (!group) {
            group = dialog.addGroup(*page, row.group);
            groups.insert(id, group);
        }
        dialog.addRow(group, row.label, settingControl(dialog, prefs, row), row.description);
    }
    auto *error = new AppText::Label(&dialog);
    error->setWordWrap(true);
    error->hide();
    groups.value(QStringLiteral("Appearance/主题"))->addWidget(error);
    QObject::connect(prefs, &ShellPreferences::saveFailed, error, [error](const QString &text) {
        error->setText(text);
        error->show();
    });
}
} // namespace DesktopSettings
