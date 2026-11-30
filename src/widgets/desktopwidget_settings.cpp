#include "ui/macdialog.h"
#include "ui/textcontrols.h"
#include "widgets/desktopwidget.h"
#include "ui/scaleselector.h"
#include "ui/settingsdialog.h"
#include "ui/settingsappearance.h"
#include "ui/settingscontrolpaint.h"
#include "ui/widgetlibrarydialog.h"
#include "app/appsettings.h"
#include "config.h"
#include "shell/shellsettings.h"
#include "shell/shellpreferences.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QEventLoop>
#include <QPointer>
#include <QVBoxLayout>

void DesktopWidget::showSettingsDialog()
{
    static QPointer<SettingsDialog> activeSettings;
    if (activeSettings) {
        activeSettings->showNormal(); activeSettings->raise(); activeSettings->activateWindow();
        return;
    }
    const AppSettings saved;
    const qreal initialScale = qBound<qreal>(.4, saved.value("appearance/scale", 1.0).toDouble(), 2.0);
    const auto darkModeEnabled = [] { return AppSettings().value("appearance/darkMode", false).toBool(); };
    // One nonmodal settings window: cards, tray and menus keep receiving input.
    SettingsDialog dialog(darkModeEnabled());
    activeSettings = &dialog;
    connect(qApp, &QCoreApplication::aboutToQuit, &dialog, &QDialog::reject);
    dialog.setInterfaceScale(initialScale);
    DesktopSettings::populate(dialog);
    auto* generalGroup = dialog.addGroup(SettingsDialog::General, QStringLiteral("桌面交互"));
    auto* appearanceGroup = dialog.addGroup(SettingsDialog::Appearance, QStringLiteral("显示"));
    auto* materialGroup = dialog.addGroup(SettingsDialog::Material, QStringLiteral("材质参数"));
    auto* weatherGroup = dialog.addGroup(SettingsDialog::Weather, QStringLiteral("位置"));
    auto* customGroup = dialog.addGroup(SettingsDialog::Widgets, QStringLiteral("小组件工作室"));
    auto* customEditor = new QPushButton(QStringLiteral("打开工作室…"), &dialog);
    customEditor->setObjectName(QStringLiteral("customWidgetEditor"));
    customEditor->setAutoDefault(false);
    dialog.addRow(customGroup, QStringLiteral("创建你的组件"), customEditor,
        QStringLiteral("使用低代码或 HTML 创建，支持导入和导出。保存后可在组件库中添加到桌面。"));
    connect(customEditor, &QPushButton::clicked, &dialog, [&dialog]() {
        openCustomWidgetEditor({}, &dialog);
    });
    auto* colorMode = new MacComboBox(&dialog);
    colorMode->setObjectName(QStringLiteral("colorMode"));
    colorMode->addItem(QStringLiteral("亮色"), false);
    colorMode->addItem(QStringLiteral("暗色"), true);
    colorMode->setCurrentIndex(colorMode->findData(darkModeEnabled()));
    dialog.addRow(appearanceGroup, QStringLiteral("外观模式"), colorMode);
    connect(colorMode, &QComboBox::currentIndexChanged, &dialog, [&] {
        const bool dark = colorMode->currentData().toBool();
        setGlobalDarkMode(dark);
        ShellPreferences::instance()->setValue("shell/theme",dark ? 1 : 0);
        dialog.setDarkAppearance(dark);
    });
    auto* scaleSelector = new ScaleSelector(qRound(initialScale * 100), &dialog);
    scaleSelector->findChild<QLabel*>(QStringLiteral("scaleValue"))->setStyleSheet(
        QStringLiteral("font-size:20px; font-weight:600; color:#0a84ff;"));
    auto* scaleHint = scaleSelector->findChild<QLabel*>(QStringLiteral("scalePreviewHint"));
    scaleHint->setStyleSheet({});
    scaleHint->setProperty("secondary", true);
    scaleSelector->findChild<QSlider*>(QStringLiteral("scaleSlider"))->setStyleSheet(QStringLiteral(
        "QSlider::groove:horizontal { height:5px; border:0; border-radius:2px; background:#86868b; }"
        "QSlider::sub-page:horizontal { border:0; border-radius:2px; background:#0a84ff; }"
        "QSlider::handle:horizontal { width:18px; margin:-7px 0; border:1px solid #b9b9bf; border-radius:9px; background:white; }"));
    auto* scaleGroup = dialog.addGroup(SettingsDialog::Appearance, QStringLiteral("小组件大小"));
    SettingsAppearance::margins(scaleGroup, "groupInset", "rowPadding", "groupInset", "rowPadding");
    scaleGroup->addWidget(scaleSelector);

    auto* renderingGroup = dialog.addGroup(SettingsDialog::Appearance, QStringLiteral("渲染"));
    auto* liveBackdrop = new QCheckBox(&dialog);
    liveBackdrop->setObjectName(QStringLiteral("liveBackdrop"));
    liveBackdrop->setChecked(saved.value("appearance/liveBackdrop", true).toBool());
    dialog.addRow(renderingGroup, QStringLiteral("实时背景"), liveBackdrop,
        QStringLiteral("显示组件下方的窗口内容。关闭时使用桌面壁纸；右键菜单始终实时更新。"));

    auto* qualityBox = new MacComboBox(&dialog);
    qualityBox->setObjectName(QStringLiteral("renderQuality"));
    qualityBox->addItem(QStringLiteral("节能 · 60%"), 0.60);
    qualityBox->addItem(QStringLiteral("均衡 · 80%"), 0.80);
    qualityBox->addItem(QStringLiteral("原生 · 100%"), 1.00);
    qualityBox->addItem(QStringLiteral("高质量 · 125%（推荐）"), 1.25);
    qualityBox->addItem(QStringLiteral("极致 · 150%"), 1.50);
    qualityBox->setToolTip(QStringLiteral("按设备像素设置渲染比例，超过 100% 时使用超采样。"));
    int qualityIndex = 2;
    for (int i = 0; i < qualityBox->count(); ++i) {
        if (qAbs(qualityBox->itemData(i).toDouble() - saved.value("performance/renderScale", .60).toDouble()) < 0.001) {
            qualityIndex = i;
            break;
        }
    }
    qualityBox->setCurrentIndex(qualityIndex);
    dialog.addRow(renderingGroup, QStringLiteral("渲染清晰度"), qualityBox);

    auto* fontQuality = new MacComboBox(&dialog);
    fontQuality->setObjectName(QStringLiteral("fontAntialiasing"));
    fontQuality->addItem(QStringLiteral("关闭"), 0);
    fontQuality->addItem(QStringLiteral("标准 · 8 倍面积采样"), 2);
    fontQuality->addItem(QStringLiteral("精细 · 16 倍面积采样（推荐）"), 4);
    fontQuality->addItem(QStringLiteral("高精度 · 32 倍面积采样"), 5);
    const int savedFontQuality = globalFontSmoothing();
    if (fontQuality->findData(savedFontQuality) < 0)
        fontQuality->addItem(QStringLiteral("兼容已有设置"), savedFontQuality);
    fontQuality->setCurrentIndex(fontQuality->findData(savedFontQuality));
    dialog.addRow(renderingGroup, QStringLiteral("字体抗锯齿"), fontQuality,
        QStringLiteral("使用灰度面积覆盖，减少细笔画锯齿和彩边；字形缓存复用于后续帧。"));
    connect(fontQuality, &QComboBox::currentIndexChanged, &dialog, [fontQuality] {
        setGlobalFontSmoothing(fontQuality->currentData().toInt());
    });

    auto* imageAntialiasing = new QCheckBox(QStringLiteral("开启（推荐）"), &dialog);
    imageAntialiasing->setObjectName(QStringLiteral("imageAntialiasing"));
    imageAntialiasing->setChecked(saved.value("appearance/imageAntialiasing", true).toBool());
    dialog.addRow(renderingGroup, QStringLiteral("图像抗锯齿"), imageAntialiasing,
        QStringLiteral("平滑电量圆环、设备图标、时钟指针与图片边缘。调整后立即应用到所有组件。"));

    const auto sharedMaterial = QtGlassFlowScene::savedMaterialConfiguration(darkModeEnabled());
    const MaterialParameters originalMaterial = sharedMaterial.parameters;
    auto* styleBox = new MacComboBox(&dialog);
    styleBox->setObjectName(QStringLiteral("materialStyle"));
    styleBox->addItem(QStringLiteral("液态玻璃"),
                      LiquidGlassStyle::styleIndex(LiquidGlassStyle::Style::LiquidGlass));
    styleBox->addItem(QStringLiteral("磨砂玻璃"),
                      LiquidGlassStyle::styleIndex(LiquidGlassStyle::Style::Ios18Blur));
    styleBox->setCurrentIndex(qMax(0, styleBox->findData(
        LiquidGlassStyle::styleIndex(sharedMaterial.style))));
    dialog.addRow(materialGroup, QStringLiteral("材质样式"), styleBox,
        QStringLiteral("液态玻璃有曲面折射与边缘反光；磨砂玻璃是平整的高强度磨砂，"
                       "只保留一条 1 像素亮边。"));
    const auto currentStyle = [styleBox]() {
        return LiquidGlassStyle::styleFromIndex(styleBox->currentData().toInt());
    };
    auto* transparencyRow = new QWidget(&dialog);
    auto* transparencyLayout = new QHBoxLayout(transparencyRow);
    transparencyLayout->setContentsMargins(0, 0, 0, 0);
    auto* transparencySlider = new QSlider(Qt::Horizontal, transparencyRow);
    transparencySlider->setObjectName(QStringLiteral("liquidGlassTransparency"));
    transparencySlider->setAccessibleName(QStringLiteral("液态玻璃透明度"));
    transparencySlider->setRange(0, 1000);
    transparencySlider->setSingleStep(1);
    transparencySlider->setPageStep(50);
    transparencySlider->setValue(qRound(sharedMaterial.transparency * transparencySlider->maximum()));
    transparencySlider->setMinimumWidth(SettingsAppearance::em(&dialog) * 8);
    new SettingsAppearance::FocusIndicator(&dialog, transparencySlider);
    auto* transparencyValue = new AppText::Label(transparencyRow);
    transparencyValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    transparencyValue->setMinimumWidth(transparencyValue->fontMetrics().horizontalAdvance(QStringLiteral("100.0%")));
    transparencyLayout->addWidget(transparencySlider, 1);
    transparencyLayout->addWidget(transparencyValue);
    const auto updateTransparencyDisplay = [=](int value) {
        transparencyValue->setText(QStringLiteral("%1%").arg(value / 10.0, 0, 'f', 1));
    };
    updateTransparencyDisplay(transparencySlider->value());
    transparencySlider->setEnabled(currentStyle() == LiquidGlassStyle::Style::LiquidGlass);
    dialog.addRow(materialGroup, QStringLiteral("液态玻璃透明度"), transparencyRow,
        QStringLiteral("0% 为磨砂玻璃效果，100% 显示清透折射。"));
    const auto addMaterialNumber = [&](const QString& name, const QString& label,
                                       double minimum, double maximum, int decimals,
                                       double step, double value) {
        auto* number = new AppText::DoubleSpinBox(&dialog);
        number->setObjectName(name);
        number->setRange(minimum, maximum);
        number->setDecimals(decimals);
        number->setSingleStep(step);
        number->setValue(value);
        dialog.addRow(materialGroup, label, number);
        return number;
    };
    auto* materialOpacity = addMaterialNumber(QStringLiteral("materialOpacity"),
        QStringLiteral("材质不透明度"), 5, 100, 0, 1, originalMaterial.opacity * 100.0);
    materialOpacity->setSuffix(QStringLiteral(" %"));
    auto* materialRefraction = addMaterialNumber(QStringLiteral("materialRefraction"),
        QStringLiteral("折射强度"), 0, 3, 2, 0.05, originalMaterial.refraction);
    // iOS 18 材质是平整的磨砂表面，没有折射透镜，这一项对它不生效。
    materialRefraction->setEnabled(currentStyle() == LiquidGlassStyle::Style::LiquidGlass);
    auto* materialBlur = addMaterialNumber(QStringLiteral("materialBlurRadius"),
        QStringLiteral("模糊半径"), 0, 32, 2, 0.25, originalMaterial.blurRadius);
    auto* materialIterations = new AppText::SpinBox(&dialog);
    materialIterations->setObjectName(QStringLiteral("materialBlurIterations"));
    materialIterations->setRange(1, 8);
    materialIterations->setValue(originalMaterial.blurIterations);
    dialog.addRow(materialGroup, QStringLiteral("模糊次数"), materialIterations);
    auto* materialNoise = addMaterialNumber(QStringLiteral("materialNoise"),
        QStringLiteral("颗粒强度"), 0, 0.1, 3, 0.001, originalMaterial.noise);
    auto* materialInfo = dialog.addGroup(SettingsDialog::Material);
    dialog.addRow(materialInfo, QStringLiteral("实时应用"), nullptr,
        QStringLiteral("调整会立即应用并自动保存。\n较高的模糊设置会增加渲染开销。"));
    auto* materialSaveError = new AppText::Label(
        QStringLiteral("无法保存材质设置，请检查配置目录是否可写后重试。"), &dialog);
    materialSaveError->setObjectName(QStringLiteral("materialSaveError"));
    materialSaveError->setWordWrap(true);
    materialSaveError->hide();
    materialInfo->addWidget(materialSaveError);
    auto* resetMaterial = new QPushButton(QStringLiteral("恢复默认材质"), &dialog);
    resetMaterial->setObjectName(QStringLiteral("resetMaterial"));
    resetMaterial->setAutoDefault(false);
    dialog.addRow(materialInfo, QStringLiteral("还原材质"), resetMaterial);

    const auto saveTransparency = [=] {
        AppSettings settings;
        settings.setValue(QString::fromLatin1(LiquidGlassStyle::kTransparencySetting),
            transparencySlider->value() / double(transparencySlider->maximum()));
        materialSaveError->setVisible(!settings.sync());
    };
    QTimer transparencySaveTimer;
    transparencySaveTimer.setSingleShot(true);
    transparencySaveTimer.setInterval(140);
    connect(&transparencySaveTimer, &QTimer::timeout, &dialog, saveTransparency);
    connect(transparencySlider, &QSlider::valueChanged, &dialog, [&](int value) {
        updateTransparencyDisplay(value);
        const float transparency = value / float(transparencySlider->maximum());
        for (QWidget* widget : QApplication::allWidgets())
            if (auto* surface = qobject_cast<QtGlassFlowScene*>(widget))
                surface->setLiquidGlassTransparency(transparency);
        transparencySaveTimer.start();
    });
    connect(transparencySlider, &QSlider::sliderReleased, &dialog, [&] {
        if (!transparencySaveTimer.isActive()) return;
        transparencySaveTimer.stop();
        saveTransparency();
    });
    const auto selectedMaterial = [=]() {
        return MaterialParameters{float(materialOpacity->value() / 100.0),
            float(materialRefraction->value()), float(materialBlur->value()),
            materialIterations->value(), float(materialNoise->value())};
    };
    const auto applyMaterial = [&]() {
        const MaterialParameters parameters = selectedMaterial();
        const LiquidGlassStyle::Style style = currentStyle();
        AppSettings settings;
        settings.setValue(QStringLiteral("material/style"), LiquidGlassStyle::styleIndex(style));
        settings.setValue(QStringLiteral("material/opacity"), parameters.opacity);
        settings.setValue(QStringLiteral("material/refraction"), parameters.refraction);
        settings.setValue(QStringLiteral("material/blurRadius"), parameters.blurRadius);
        settings.setValue(QStringLiteral("material/blurIterations"), parameters.blurIterations);
        settings.setValue(QStringLiteral("material/noise"), parameters.noise);
        materialSaveError->setVisible(!settings.sync());
        for (QWidget* widget : QApplication::allWidgets()) {
            auto* surface = qobject_cast<QtGlassFlowScene*>(widget);
            if (surface) {
                surface->setMaterialStyle(style);
                surface->setMaterialParameters(parameters);
            }
        }
    };
    // 选中样式后把它的预设填回控件，之后仍可单独微调；改回其它样式同样如此。
    connect(styleBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        const LiquidGlassStyle::Style style = currentStyle();
        const MaterialParameters preset = QtGlassFlowScene::styleParameters(style, darkModeEnabled());
        const QSignalBlocker opacityBlock(materialOpacity), refractionBlock(materialRefraction),
            blurBlock(materialBlur), iterationsBlock(materialIterations), noiseBlock(materialNoise);
        materialOpacity->setValue(preset.opacity * 100.0);
        materialRefraction->setValue(preset.refraction);
        materialBlur->setValue(preset.blurRadius);
        materialIterations->setValue(preset.blurIterations);
        materialNoise->setValue(preset.noise);
        const bool liquidGlass = style == LiquidGlassStyle::Style::LiquidGlass;
        materialRefraction->setEnabled(liquidGlass);
        transparencySlider->setEnabled(liquidGlass);
        applyMaterial();
    });
    for (QDoubleSpinBox* number : {materialOpacity, materialRefraction, materialBlur, materialNoise})
        connect(number, &QDoubleSpinBox::valueChanged, &dialog, applyMaterial);
    connect(materialIterations, &QSpinBox::valueChanged, &dialog, applyMaterial);
    connect(resetMaterial, &QPushButton::clicked, &dialog, [&]() {
        // 还原到当前样式的预设，而不是固定还原成液态玻璃。
        const MaterialParameters defaults =
            QtGlassFlowScene::styleParameters(currentStyle(), darkModeEnabled());
        const QSignalBlocker opacityBlock(materialOpacity), refractionBlock(materialRefraction),
            blurBlock(materialBlur), iterationsBlock(materialIterations), noiseBlock(materialNoise);
        if (currentStyle() == LiquidGlassStyle::Style::LiquidGlass)
            transparencySlider->setValue(qRound(LiquidGlassStyle::kDefaultTransparency * transparencySlider->maximum()));
        materialOpacity->setValue(defaults.opacity * 100.0);
        materialRefraction->setValue(defaults.refraction);
        materialBlur->setValue(defaults.blurRadius);
        materialIterations->setValue(defaults.blurIterations);
        materialNoise->setValue(defaults.noise);
        applyMaterial();
    });

    auto* locationRow = new QWidget(&dialog);
    auto* locationLayout = new QHBoxLayout(locationRow);
    locationLayout->setContentsMargins(0, 0, 0, 0);
    locationLayout->setSpacing(8);
    auto* locationEdit = new AppText::LineEdit(
        AppSettings().value(QStringLiteral("weather/location"), QStringLiteral("北京")).toString(),
        locationRow);
    locationEdit->setReadOnly(true);
    locationEdit->setPlaceholderText(QStringLiteral("请搜索并选择区县"));
    auto* locationButton = new QPushButton(QStringLiteral("搜索区县…"), locationRow);
    locationButton->setAutoDefault(false);
    locationLayout->addWidget(locationEdit, 1);
    locationLayout->addWidget(locationButton);
    dialog.addRow(weatherGroup, QStringLiteral("天气地区"), locationRow);
    connect(locationButton, &QPushButton::clicked, &dialog, [&dialog, locationEdit]() {
        searchWeatherCity(&dialog);
        locationEdit->setText(
            AppSettings().value(QStringLiteral("weather/location"), QStringLiteral("北京")).toString());
    });

    auto* mouseThrough = new QCheckBox(&dialog);
    mouseThrough->setObjectName(QStringLiteral("mouseThrough"));
    mouseThrough->setChecked(saved.value("interaction/mouseThrough", false).toBool());
    dialog.addRow(generalGroup, QStringLiteral("鼠标穿透"), mouseThrough,
        QStringLiteral("让点击穿过小组件，直接操作桌面。"));

    auto* lowPower = new QCheckBox(&dialog);
    lowPower->setObjectName(QStringLiteral("lowPowerRefresh"));
    lowPower->setChecked(saved.value("interaction/lowPowerRefresh", false).toBool());
    lowPower->setEnabled(mouseThrough->isChecked());
    dialog.addRow(generalGroup, QStringLiteral("节能刷新"), lowPower,
        QStringLiteral("鼠标穿透开启时可用，以 4 FPS 降低后台开销。"));

    auto* startupGroup = dialog.addGroup(SettingsDialog::General, QStringLiteral("启动"));
    auto* startup = new QCheckBox(&dialog);
    startup->setObjectName(QStringLiteral("startupEnabled"));
    startup->setChecked(isStartupEnabled());
    dialog.addRow(startupGroup, QStringLiteral("登录时自动启动"), startup,
        QStringLiteral("登录 Windows 后自动显示桌面小组件。"));

    // Each option updates only its affected surfaces. In particular, dragging
    // the scale slider must not rebuild every gallery preview or toggle input.
    QTimer scaleTimer;
    scaleTimer.setSingleShot(true);
    scaleTimer.setInterval(16);
    const auto applyScaleSelection = [&] {
        const qreal scale = scaleSelector->percent() / 100.0;
        AppSettings().setValue(QStringLiteral("appearance/scale"), scale);
        bool changed = false;
        for (DesktopWidget* widget : s_instances) {
            if (!qFuzzyCompare(widget->m_widgetScale, scale)) {
                widget->applyScale(scale);
                changed = true;
            }
        }
        if (changed) saveAllConfigurations();
    };
    connect(&scaleTimer, &QTimer::timeout, &dialog, applyScaleSelection);
    connect(scaleSelector->slider(), &QSlider::valueChanged, &dialog, [&] {
        if (scaleSelector->slider()->isSliderDown()) {
            if (!scaleTimer.isActive()) scaleTimer.start();
        } else {
            scaleTimer.stop();
            applyScaleSelection();
            dialog.setInterfaceScale(scaleSelector->percent() / 100.0);
        }
    });
    connect(scaleSelector->slider(), &QSlider::sliderReleased, &dialog, [&] {
        scaleTimer.stop();
        applyScaleSelection();
        dialog.setInterfaceScale(scaleSelector->percent() / 100.0);
    });
    connect(liveBackdrop, &QCheckBox::toggled, &dialog, [=](bool enabled) {
        AppSettings().setValue(QStringLiteral("appearance/liveBackdrop"), enabled);
        for (DesktopWidget* widget : s_instances) {
            widget->setLiveBackdropEnabled(enabled, false);
        }
        if (m_library) m_library->setLiveBackdropEnabled(enabled, false);
    });
    connect(qualityBox, &QComboBox::currentIndexChanged, &dialog, [=] {
        const float quality = qualityBox->currentData().toFloat();
        AppSettings().setValue(QStringLiteral("performance/renderScale"), quality);
        for (DesktopWidget* widget : s_instances) {
            widget->setRenderScale(quality);
        }
        if (m_library) m_library->setRenderScale(quality);
    });
    connect(imageAntialiasing, &QCheckBox::toggled, &dialog, &DesktopWidget::setGlobalImageAntialiasing);
    const auto applyInteraction = [=] {
        const bool through = mouseThrough->isChecked();
        lowPower->setEnabled(through);
        if (!through) {
            const QSignalBlocker blocker(lowPower);
            lowPower->setChecked(false);
        }
        const bool power = through && lowPower->isChecked();
        AppSettings().setValue("interaction/mouseThrough", through);
        AppSettings().setValue("interaction/lowPowerRefresh", power);
        for (DesktopWidget* widget : s_instances) {
            widget->setMouseThroughEnabled(through);
            widget->setLowPowerRefreshEnabled(power);
        }
    };
    connect(mouseThrough, &QCheckBox::toggled, &dialog, applyInteraction);
    connect(lowPower, &QCheckBox::toggled, &dialog, applyInteraction);
    connect(startup, &QCheckBox::toggled, &dialog, [=](bool enabled) {
        setStartupEnabled(enabled);
        if (m_startupAction) {
            QSignalBlocker blocker(m_startupAction);
            m_startupAction->setChecked(enabled);
        }
    });
    QEventLoop settingsLoop;
    connect(&dialog, &QDialog::finished, &settingsLoop, &QEventLoop::quit);
    dialog.show();
    settingsLoop.exec();
    activeSettings = nullptr;
    if (transparencySaveTimer.isActive())
        saveTransparency();
    // Closing or pressing Escape also flushes the last coalesced drag value.
    if (scaleTimer.isActive()) {
        scaleTimer.stop();
        applyScaleSelection();
    }
}

bool DesktopWidget::isStartupEnabled()
{
#ifdef Q_OS_WIN
    QSettings runKey(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                    QSettings::NativeFormat);
    return runKey.contains(QStringLiteral("macdowsOS Desktop"))
           || runKey.contains(QStringLiteral("macdowsOS Widget"))
           || runKey.contains(QStringLiteral("macdowsOSBattery"));
#else
    return false;
#endif
}

void DesktopWidget::setStartupEnabled(bool enabled)
{
#ifdef Q_OS_WIN
    QSettings runKey(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                    QSettings::NativeFormat);
    constexpr auto kStartupName = "macdowsOS Desktop";
    if (enabled) {
        const QString path = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        runKey.setValue(QString::fromLatin1(kStartupName), QStringLiteral("\"%1\"").arg(path));
    } else {
        runKey.remove(QString::fromLatin1(kStartupName));
        runKey.remove(QStringLiteral("macdowsOSBattery"));
    }
    runKey.remove(QStringLiteral("macdowsOS Widget"));
    runKey.sync();
    if (m_startupAction) {
        const QSignalBlocker blocker(m_startupAction);
        m_startupAction->setChecked(enabled);
    }
    AppSettings().setValue(QStringLiteral("startup/enabled"), enabled);
#else
    Q_UNUSED(enabled);
#endif
}

void DesktopWidget::showAboutDialog()
{
    MacDialog dialog(this);
    dialog.setObjectName(QStringLiteral("aboutDialog"));
    dialog.setDarkAppearance(darkModeEnabled());
    dialog.setWindowTitle(QStringLiteral("关于 macdowsOS Desktop"));
    dialog.setModal(true);
    auto* layout = new QVBoxLayout(dialog.body());
    layout->setContentsMargins(28, 24, 28, 20);
    auto* title = new AppText::Label(QStringLiteral("macdowsOS Desktop"), &dialog);
    title->setStyleSheet(QStringLiteral("font-size:20px; font-weight:600;"));
    layout->addWidget(title);
    auto* text = new AppText::Label(QStringLiteral("雾蓝回针MistBlueSt 版本 %1 版本号 %2")
        .arg(QString::fromLatin1(AppConfig::Version),
            QString::fromLatin1(AppConfig::BuildId)), &dialog);
    text->setProperty("secondary", true);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}
