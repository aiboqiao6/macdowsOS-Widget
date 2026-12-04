#include "shellpreferences.h"
#include "notificationstore.h"
#include "windowmotion.h"
#include "shellappearance.h"
#include "app/appsettings.h"
#include <QApplication>
#include <QColor>
#include <QFileInfo>
#include <QStyleHints>
#include <QUrl>

namespace {
QVariant normalizedShellValue(const ShellSetting& row, const QVariant& requested) {
    if (row.kind == ShellSetting::Slider) {
        bool valid = false;
        const qint64 number = requested.toLongLong(&valid);
        return valid ? QVariant(int(qBound(qint64(row.minimum), number, qint64(row.maximum)))) : row.initial;
    }
    if (row.kind == ShellSetting::FolderChoice) {
        const QUrl folder(requested.toString());
        if (folder.isValid() && folder.isLocalFile() && !folder.toLocalFile().isEmpty())
            return folder.toString(QUrl::FullyEncoded);
    }
    if (row.kind == ShellSetting::Choice || row.kind == ShellSetting::FolderChoice) {
        if (row.key == NotificationStore::relayBannerSetting) {
            // Older preferences stored this choice as a boolean toggle.
            const auto text = requested.toString();
            if (text == QStringLiteral("true"))
                return NotificationStore::RelayAlways;
            if (text == QStringLiteral("false"))
                return NotificationStore::RelayOff;
        }
        bool valid = false;
        const int index = requested.toInt(&valid);
        return valid && index >= 0 && index < row.choices.size() ? QVariant(index) : row.initial;
    }
    if (row.kind == ShellSetting::Toggle) {
        if (requested.metaType().id() == QMetaType::Bool) return requested;
        bool valid = false;
        const int number = requested.toInt(&valid);
        return valid && (number == 0 || number == 1) ? QVariant(bool(number)) : row.initial;
    }
    return requested;
}
}

const QList<ShellSetting> &ShellPreferences::schema() {
    static const QList<ShellSetting> rows = [] {
        QList<ShellSetting> r;
        auto add = [&](const char *key, const char *label, const char *page, const char *group,
                       ShellSetting::Kind kind, QVariant initial, QStringList choices = {},
                       int lo = 0, int hi = 100, const char *help = "") {
            r.append({QString::fromUtf8(key), QString::fromUtf8(label), QString::fromUtf8(page),
                      QString::fromUtf8(group), kind, initial, choices, lo, hi,
                      QString::fromUtf8(help)});
        };
        using S = ShellSetting;
        add("shell/dock/enabled", "启用程序坞", "Desktop", "程序坞", S::Toggle, true);
        add("shell/dock/size", "图标大小", "Desktop", "程序坞", S::Slider, qRound(ShellAppearance::number("dock.defaultIcon")), {},
            qRound(ShellAppearance::number("dock.minimumUserIcon")), qRound(ShellAppearance::number("dock.maximumUserIcon")));
        add("shell/dock/magnificationEnabled", "悬停时放大图标", "Desktop", "程序坞", S::Toggle, true);
        add("shell/dock/magnification", "放大倍数", "Desktop", "程序坞", S::Slider, qRound(ShellAppearance::number("dock.defaultMagnificationPercent")), {},
            qRound(ShellAppearance::number("dock.minimumMagnificationPercent")), qRound(ShellAppearance::number("dock.maximumMagnificationPercent")));
        add("shell/dock/position", "置于屏幕上的位置", "Desktop", "程序坞", S::Choice, 0,
            {"底部", "左侧", "右侧"});
        add("shell/display", "显示器", "Desktop", "程序坞", S::Text, QString(), {}, 0, 0,
            "留空可将指针推向另一屏的程序坞边缘来切换。填写系统显示器名称可固定显示位置。");
        add("shell/dock/reserve", "为程序坞保留工作区", "Desktop", "程序坞", S::Toggle, true,
            {}, 0, 0, "程序坞常驻时让最大化和贴靠的窗口避开程序坞。自动隐藏时释放这块区域。");
        add("shell/dock/autoHide", "自动隐藏和显示程序坞", "Desktop", "程序坞", S::Toggle, false);
        add("shell/dock/bounce", "弹跳打开应用程序", "Desktop", "程序坞", S::Toggle, true);
        add("shell/dock/indicators", "为打开的应用程序显示指示灯", "Desktop", "程序坞", S::Toggle,
            true);
        add("shell/dock/recents", "显示最近使用的应用程序", "Desktop", "程序坞", S::Toggle, true);
        add("shell/dock/click", "点按活动应用", "Desktop", "程序坞", S::Choice, 0,
            {"显示窗口", "最小化窗口"});
        add("shell/dock/minimizeAnimation", "最小化窗口动画", "Windows", "窗口", S::Choice, DesktopWindowMotion::Genie,
            {"缩放效果", "淡出", "关闭", "神奇效果"}, 0, 100,
            "选择窗口最小化时播放的效果。");
        add("shell/dock/nativeMinimize", "接管 Windows 最小化动画", "Windows", "窗口", S::Toggle, true,
            {}, 0, 100, "程序坞运行时，为 Windows 原生窗口播放所选的最小化效果。");
        add("finder/newWindowTarget", "新建访达窗口显示", "Windows", "访达", S::FolderChoice, 0,
            {"最近使用", "个人文件夹", "桌面", "文稿", "电脑"});
        add("finder/preferFolderTabs", "优先在标签页中打开文件夹", "Windows", "访达", S::Toggle, true);
        add("shell/windows/titleDoubleClick", "窗口标题栏连按操作", "Windows", "窗口", S::Choice, 0,
            {"缩放", "最小化", "不执行操作"});
        add("shell/dock/minimizeIntoApp", "最小化至应用图标", "Desktop", "程序坞", S::Toggle, true);
        add("shell/desktop/icons", "显示桌面图标", "Desktop", "桌面与台前调度", S::Toggle, true);
        add("shell/desktop/clickWallpaper", "点按壁纸显示桌面", "Desktop", "桌面与台前调度",
            S::Choice, 2, {"关闭", "始终", "仅台前调度"});
        add("shell/stage/enabled", "台前调度", "Desktop", "桌面与台前调度", S::Toggle, false);
        add("shell/stage/desktopItems", "在台前调度中显示桌面项目", "Desktop", "桌面与台前调度",
            S::Toggle, true);
        add("shell/stage/recent", "显示最近使用的应用程序", "Desktop", "桌面与台前调度", S::Toggle,
            true);
        add("shell/stage/allWindows", "显示应用程序窗口", "Desktop", "桌面与台前调度", S::Choice, 0,
            {"一次全部", "一次一个"});
        add("shell/widgets/desktop", "在桌面显示小组件", "Desktop", "小组件", S::Toggle, true);
        add("shell/widgets/stage", "在台前调度显示小组件", "Desktop", "小组件", S::Toggle, true);
        add("shell/widgets/alwaysDim", "调暗桌面小组件", "Desktop", "小组件", S::Toggle, false);
        add("shell/defaultBrowser", "默认网页浏览器", "Desktop", "默认应用", S::Action,
            "ms-settings:defaultapps", {}, 0, 0,
            "使用 Windows 默认应用设置选择浏览器，链接继续交给实际默认浏览器。");
        add("shell/bar/enabled", "启用菜单栏", "MenuBar", "菜单栏", S::Toggle, true);
        add("shell/bar/autoHide", "自动隐藏和显示菜单栏", "MenuBar", "菜单栏", S::Choice, 0,
            {"永不", "始终", "仅在全屏时", "仅在桌面上"});
        add("shell/bar/background", "显示菜单栏背景", "MenuBar", "菜单栏", S::Toggle, false);
        add("shell/bar/reserve", "为菜单栏保留工作区", "MenuBar", "菜单栏", S::Toggle, true);
        add("shell/recentCount", "最近使用的项目数量", "MenuBar", "菜单栏", S::Choice, 2,
            {"0", "5", "10", "15", "20"});
        add("shell/controls/suggestions", "在控制资料库显示建议", "MenuBar", "菜单栏", S::Toggle,
            true);
        add("shell/clock/date", "显示日期", "MenuBar", "时钟", S::Toggle, true);
        add("shell/clock/weekday", "显示星期", "MenuBar", "时钟", S::Toggle, true);
        add("shell/clock/seconds", "显示秒数", "MenuBar", "时钟", S::Toggle, false);
        add("shell/clock/24hour", "使用24小时制", "MenuBar", "时钟", S::Toggle, true);
        for (auto item : QList<QPair<QString, QString>>{{"search", "聚焦"},
                                                        {"wifi", "Wi-Fi"},
                                                        {"bluetooth", "蓝牙"},
                                                        {"battery", "电池"},
                                                        {"focus", "专注模式"},
                                                        {"mirror", "屏幕镜像"},
                                                        {"display", "显示器"},
                                                        {"sound", "声音"},
                                                        {"media", "播放中"},
                                                        {"user", "快速用户切换"},
                                                        {"input", "文字输入"}}) {
            add(qPrintable("shell/bar/" + item.first), qPrintable(item.second), "MenuBar",
                "菜单栏控制", S::Choice,
                (item.first == "search" || item.first == "wifi" || item.first == "battery" ||
                 item.first == "sound")
                    ? 1
                    : 0,
                {"隐藏", "始终显示", "使用时显示"});
        }
        add("shell/battery/percent", "显示电池百分比", "MenuBar", "电池", S::Toggle, true);
        add("shell/battery/showEnergyMode", "电池详情中的能耗模式", "MenuBar", "电池", S::Choice, 0,
            {"启用时显示", "始终显示"});
        add("shell/windows/tileEdges", "拖移窗口至左右边缘平铺", "Windows", "窗口平铺", S::Toggle,
            false, {}, 0, 100, "启用本项目边缘手势。Windows 自带 Snap 仍可在系统多任务设置调整。");
        add("shell/windows/tileTop", "拖移窗口至菜单栏充满屏幕", "Windows", "窗口平铺", S::Toggle,
            false);
        add("shell/windows/tileModifier", "按住 Alt 拖移时平铺", "Windows", "窗口平铺", S::Toggle,
            true);
        add("shell/windows/margins", "平铺窗口边缘空白", "Windows", "窗口平铺", S::Toggle, false);
        add("shell/overview/recent", "根据最近使用自动排列", "Windows", "调度中心", S::Toggle,
            true);
        add("shell/overview/group", "使窗口按应用程序成组", "Windows", "调度中心", S::Toggle,
            false);
        add("shell/overview/topEdge", "拖到顶部进入调度中心", "Windows", "调度中心", S::Toggle,
            false);
        add("shell/overview/allDisplays", "显示所有显示器的窗口", "Windows", "调度中心", S::Toggle,
            true);
        add("shell/windows/nativeMultitask", "虚拟桌面与系统多任务设置…", "Windows", "系统管理",
            S::Action, "ms-settings:multitasking", {}, 0, 0,
            "跨应用标签页、退出恢复、文档保存由各应用控制；Windows "
            "空间策略在系统多任务设置配置。");
        add("shell/shortcuts/search", "聚焦快捷键", "Windows", "快捷键", S::Text, "Ctrl+Alt+Space");
        add("shell/shortcuts/control", "控制中心快捷键", "Windows", "快捷键", S::Text,
            "Ctrl+Alt+C");
        add("shell/shortcuts/overview", "调度中心快捷键", "Windows", "快捷键", S::Text,
            "Ctrl+Alt+Up");
        add("shell/shortcuts/notifications", "通知中心快捷键", "Windows", "快捷键", S::Text,
            "Ctrl+Alt+N");
        add("shell/search/clipboard", "允许剪贴板的搜索结果", "Windows", "聚焦搜索", S::Toggle, false);
        add("shell/search/clipboardRetention", "剪贴板历史记录保留时间", "Windows", "聚焦搜索",
            S::Choice, 1, {"30 分钟", "8 小时", "7 天"});
        add("shell/search/directories", "文件搜索目录", "Windows", "聚焦搜索", S::Text,
            QString(), {}, 0, 0,
            "多个文件夹以英文分号分隔；留空搜索桌面、文稿和下载。只扫描有限层级与数量，"
            "文件仍由默认应用打开。更改后自动刷新搜索索引。");
        for (int corner = 0; corner < 4; ++corner)
            add(qPrintable(QString("shell/corners/%1").arg(corner)),
                qPrintable((QStringList{"左上角", "右上角", "左下角", "右下角"}[corner])),
                "Windows", "触发角", S::Choice, 0,
                {"无", "聚焦", "控制中心", "通知中心", "显示桌面", "调度中心", "锁屏"});
        add("shell/theme", "外壳外观", "Appearance", "主题", S::Choice, 2,
            {"浅色", "深色", "自动"});
        add("shell/accent", "主题颜色", "Appearance", "主题", S::Choice, 0,
            {"多色", "蓝色", "紫色", "粉色", "红色", "橙色", "黄色", "绿色", "灰色"});
        add("shell/highlight", "文本高亮标记颜色", "Appearance", "主题", S::Choice, 0,
            {"自动", "蓝色", "紫色", "粉色", "红色", "橙色", "黄色", "绿色", "灰色"});
        add("shell/iconStyle", "图标与小组件样式", "Appearance", "主题", S::Choice, 0,
            {"默认", "深色", "透明", "色调"});
        add("shell/folderColor", "文件夹颜色", "Appearance", "主题", S::Choice, 0,
            {"自动", "蓝色", "紫色", "粉色", "红色", "橙色", "黄色", "绿色", "灰色"});
        add("shell/sidebarSize", "边栏图标大小", "Appearance", "窗口", S::Choice, 1,
            {"小", "中", "大"});
        add("shell/wallpaperTint", "基于墙纸调整背景色调", "Appearance", "窗口", S::Toggle, true);
        add("shell/scrollbars", "显示滚动条", "Appearance", "窗口", S::Choice, 1,
            {"自动", "滚动时", "始终"});
        add("shell/scrollClick", "在滚动条中点按", "Appearance", "窗口", S::Choice, 0,
            {"跳至下一页", "跳到点按位置"});
        add("shell/notifications/enabled", "允许通知", "Notifications", "通知", S::Toggle, true);
        add(NotificationStore::takeOverSetting, "使用 macdowsOS 通知中心 (Win+N)", "Notifications", "通知", S::Toggle, true);
        add("shell/focus", "专注模式", "Notifications", "通知", S::Toggle, false);
        add("shell/notifications/banner", "显示本项目通知横幅", "Notifications", "通知", S::Toggle,
            true);
        add(NotificationStore::relayBannerSetting, "由 macdowsOS 显示 Windows 通知", "Notifications", "通知", S::Choice,
            NotificationStore::defaultBannerRelayMode, {"关闭", "始终", "随 Finder 启用"}, 0, 0,
            "默认独立于 Finder 接管普通 Windows 通知横幅。授权后将 Windows 勿扰切换到「仅闹钟」，停止时恢复原配置。");
        add("shell/notifications/sound", "播放本项目通知声音", "Notifications", "通知", S::Toggle,
            false);
        add(NotificationStore::previewSetting, "显示预览", "Notifications", "通知", S::Choice,
            NotificationStore::Always, {"始终", "解锁时", "永不"});
        add("shell/notifications/history", "保留通知历史", "Notifications", "通知", S::Toggle,
            true);
        add("shell/notifications/system", "Windows 通知设置…", "Notifications", "通知", S::Action,
            "ms-settings:notifications");
        return r;
    }();
    return rows;
}
ShellPreferences *ShellPreferences::instance() {
    static auto *p = new ShellPreferences(qApp);
    return p;
}
ShellPreferences::ShellPreferences(QObject *parent) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(70);
    connect(&m_debounce, &QTimer::timeout, this, &ShellPreferences::reload);
    connect(&m_files, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_files, &QFileSystemWatcher::directoryChanged, &m_debounce,
            qOverload<>(&QTimer::start));
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this] { emit changed("shell/theme"); });
    reload();
}
QVariant ShellPreferences::value(const QString &key, const QVariant &fallback) const {
    return m_values.value(key, fallback);
}
bool ShellPreferences::setValue(const QString &key, const QVariant &requested) {
    QVariant value = requested;
    for (const auto& row : schema())
        if (row.key == key) { value = normalizedShellValue(row, requested); break; }
    const bool valueChanged = m_values.value(key) != value;
    // An earlier failed save may contain a different value even when the UI
    // returns to its current value. Replace that queued write as well.
    if (!valueChanged && !AppSettings::hasPendingUpdate(key))
        return true;
    AppSettings settings;
    settings.setValue(key, value);
    if (!settings.sync()) {
        emit saveFailed(QStringLiteral("无法保存设置：%1").arg(AppSettings::filePath()));
        return false;
    }
    m_values.insert(key, value);
    if (valueChanged)
        emit changed(key);
    return true;
}
void ShellPreferences::reload() {
    QHash<QString, QVariant> next;
    {
        AppSettings s;
        // Retire focus-driven dimming. Preserve only an explicit "Always" choice.
        if (!s.contains("shell/widgets/alwaysDim") && s.contains("shell/widgets/dim"))
            s.setValue("shell/widgets/alwaysDim", s.value("shell/widgets/dim").toInt() == 2);
        for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
            if (s.contains(it.key()))
                next.insert(it.key(), s.value(it.key()));
        for (const auto &row : schema()) {
            if (row.kind == ShellSetting::Action)
                continue;
            QVariant fallback = row.initial;
            if (row.key == NotificationStore::previewSetting &&
                s.value("shell/notifications/private").toBool())
                fallback = NotificationStore::Never;
            next.insert(row.key, normalizedShellValue(row, s.value(row.key, fallback)));
        }
        for (const QString &key :
             {QString("shell/dock/pins"), QString("shell/dock/folders"), QString("shell/recent"), QString("shell/controls/order"),
              QString("shell/sidebar/widgets"), QString("shell/controls/hidden"),
              QString("shell/controls/energyModeVisible"), QString("shell/controls/sizes"),
              QString("shell/controls/positions"), QString("shell/controls/added"),
              QString("shell/search/categories"), QString("shell/search/clearedClipboardIds"),
              QString("shell/search/appsListView"), QString("shell/search/filesListView"),
              QString("shell/search/windowPlacements"),
              QString("shell/sidebar/customized"), QString("shell/sidebar/instances"),
              QString("shell/notifications/systemConnected"), QString("shell/notifications/grouping"),
              QString(NotificationStore::muteUntilSetting)}) {
            auto value = s.value(key);
            if (value.isValid() &&
                QStringList{"shell/dock/pins", "shell/recent", "shell/controls/order",
                            "shell/sidebar/widgets", "shell/controls/hidden", "shell/controls/added", "shell/search/clearedClipboardIds"}
                    .contains(key))
                value = value.toStringList();
            next.insert(key, value);
        }
        for (const QString &key :
             {QString("appearance/darkMode"), QString("appearance/liveBackdrop"),
              QString("material/transparency"), QString("material/style"),
              QString("material/liquidGlass"), QString("performance/renderScale")})
            next.insert(key, s.value(key));
    }
    const auto old = m_values;
    m_values = next;
    const QString config = AppSettings::filePath(), directory = QFileInfo(config).absolutePath();
    if (QFileInfo::exists(config) && !m_files.files().contains(config))
        m_files.addPath(config);
    if (QDir(directory).exists() && !m_files.directories().contains(directory))
        m_files.addPath(directory);
    for (auto it = next.cbegin(); it != next.cend(); ++it)
        if (old.value(it.key()) != it.value())
            emit changed(it.key());
    emit reloaded();
}
QColor ShellPreferences::accent() const {
    static const QStringList colors = {"#007aff", "#007aff", "#af52de", "#ff4fa3", "#ff453a",
                                       "#ff9f0a", "#ffd60a", "#30d158", "#8e8e93"};
    return QColor(colors.value(value("shell/accent").toInt(), colors[0]));
}
bool ShellPreferences::dark() const {
    const int theme = value("shell/theme", 2).toInt();
    return theme == 2 ? qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark : theme == 1;
}
void ShellPreferences::restoreGroup(const QString &prefix) {
    for (const auto &row : schema())
        if (row.key.startsWith(prefix) && row.kind != ShellSetting::Action)
            setValue(row.key, row.initial);
}
