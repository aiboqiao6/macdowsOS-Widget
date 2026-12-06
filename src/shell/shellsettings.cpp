#include "ui/macdialog.h"
#include "shellsettings.h"
#include "shellpreferences.h"
#include "ui/settingsappearance.h"
#include "ui/settingscontrolpaint.h"
#include "ui/settingsdialog.h"
#include "ui/textcontrols.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSet>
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
    const auto add = [&](QVBoxLayout *group, const QString &key, const QString &title = {}) {
        const auto row = settings.value(key);
        dialog.addRow(group, title.isEmpty() ? row.label : title, settingControl(dialog, prefs, row), row.description);
    };
    const auto addRows = [&](QVBoxLayout *group, std::initializer_list<const char *> keys) {
        for (const auto *key : keys)
            add(group, QString::fromLatin1(key));
    };

    QObject::connect(prefs, &ShellPreferences::changed, &dialog, [&dialog, prefs](const QString &key) {
        if (key == "shell/theme")
            dialog.setDarkAppearance(prefs->dark());
    });
    QHash<QString, QVBoxLayout *> appearanceGroups;
    for (const auto &row : ShellPreferences::schema()) {
        if (row.page != "Appearance")
            continue;
        auto *group = appearanceGroups.value(row.group);
        if (!group) {
            group = dialog.addGroup(SettingsDialog::Appearance, row.group);
            appearanceGroups.insert(row.group, group);
        }
        add(group, row.key);
    }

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
    auto *dockPosition = dialog.addGroup(SettingsDialog::Desktop);
    add(dockPosition, "shell/dock/position", QStringLiteral("置于屏幕上的程序坞位置"));
    add(dockPosition, "shell/dock/minimizeAnimation");
    add(dockPosition, "shell/windows/titleDoubleClick");
    add(dockPosition, "shell/dock/minimizeIntoApp", QStringLiteral("将窗口最小化至应用程序图标"));
    auto *dockBehavior = dialog.addGroup(SettingsDialog::Desktop);
    addRows(dockBehavior, {"shell/dock/autoHide", "shell/dock/bounce", "shell/dock/indicators", "shell/dock/recents"});
    auto *desktop = dialog.addGroup(SettingsDialog::DesktopTakeover);
    addRows(desktop, {"shell/desktop/takeover", "shell/desktop/icons", "shell/desktop/clickWallpaper"});
    auto *desktopGrid = dialog.addGroup(SettingsDialog::DesktopTakeover, QStringLiteral("图标排列"));
    addRows(desktopGrid, {"shell/desktop/sort", "shell/desktop/stacks", "shell/desktop/stackGroup",
                          "shell/desktop/columnWidth", "shell/desktop/rowHeight", "shell/desktop/iconSize",
                          "shell/desktop/labelSize", "shell/desktop/labelPosition",
                          "shell/desktop/itemInfo", "shell/desktop/iconPreviews"});
    auto *stage = dialog.addGroup(SettingsDialog::Desktop);
    dialog.addRow(stage, QStringLiteral("台前调度"), settingControl(dialog, prefs, settings.value("shell/stage/enabled")),
                  QStringLiteral("“台前调度”将你最近使用的窗口整理成单个条状布局，避免杂乱并供你快速取用。"));
    add(stage, "shell/stage/desktopItems");
    add(stage, "shell/stage/recent", QStringLiteral("在台前调度中显示最近使用的 App"));
    add(stage, "shell/stage/allWindows");
    auto *widgets = dialog.addGroup(SettingsDialog::Desktop, QStringLiteral("小组件"));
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
    add(dialog.addGroup(SettingsDialog::Desktop), "shell/defaultBrowser");
    addRows(dialog.addGroup(SettingsDialog::Desktop, QStringLiteral("窗口")),
            {"shell/windows/tileEdges", "shell/windows/tileTop", "shell/windows/tileModifier", "shell/windows/margins"});
    addRows(dialog.addGroup(SettingsDialog::Desktop, QStringLiteral("调度中心")),
            {"shell/overview/recent", "shell/overview/group", "shell/overview/topEdge", "shell/overview/allDisplays"});
    auto *corners = dialog.addGroup(SettingsDialog::Desktop, QStringLiteral("触发角"));
    for (int i = 0; i < 4; ++i)
        add(corners, QStringLiteral("shell/corners/%1").arg(i));

    addRows(dialog.addGroup(SettingsDialog::MenuBar), {"shell/bar/autoHide", "shell/bar/background", "shell/recentCount"});
    add(dialog.addGroup(SettingsDialog::MenuBar), "shell/controls/suggestions", QStringLiteral("在控制资料库中显示建议"));
    const QSet<QString> nativeDesktopRows{"shell/dock/minimizeAnimation", "shell/windows/titleDoubleClick",
        "shell/windows/tileEdges", "shell/windows/tileTop", "shell/windows/tileModifier", "shell/windows/margins",
        "shell/overview/recent", "shell/overview/group", "shell/overview/topEdge", "shell/overview/allDisplays"};
    const QSet<QString> compatibilityRows{"shell/dock/enabled", "shell/dock/reserve", "shell/dock/click",
        "shell/display", "shell/bar/enabled", "shell/bar/reserve"};
    QHash<QString, QVBoxLayout *> groups;
    for (const auto &row : ShellPreferences::schema()) {
        if (compatibilityRows.contains(row.key)) {
            const QString id = "compatibility";
            if (!groups.contains(id))
                groups.insert(id, dialog.addGroup(SettingsDialog::Windows, QStringLiteral("Windows 桌面集成")));
            add(groups.value(id), row.key);
        } else if (row.page == "Notifications" || (row.page == "Windows"
                   && !nativeDesktopRows.contains(row.key) && !row.key.startsWith("shell/corners/")
                   && !row.key.startsWith("shell/shortcuts/"))) {
            const QString id = row.page + "/" + row.group;
            if (!groups.contains(id))
                groups.insert(id, dialog.addGroup(row.page == "Windows" ? SettingsDialog::Windows
                                                                        : SettingsDialog::Notifications, row.group));
            add(groups.value(id), row.key);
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
}
} // namespace DesktopSettings
