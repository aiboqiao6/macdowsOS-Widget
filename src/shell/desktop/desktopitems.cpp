#include "desktopitems.h"
#include "app/appsettings.h"
#include "rendering/nativewindows.h"
#include "shellfileoperations.h"
#include "shell/windows/windowmodel.h"
#include "shell/settings/shellpreferences.h"
#include "shell/shellmotion.h"
#include "ui/dialogs/windowtransitions.h"
#include "ui/menus/liquidglassmenu.h"
#include "ui/dialogs/macdialog.h"
#include "widgets/desktop/desktopwidget.h"
#include "shell/shellappearance.h"
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QInputDialog>
#include <QLineEdit>
#include <QApplication>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDir>
#include "ui/widgets/gridplacementoverlay.h"
#include <QDrag>
#include <QDragLeaveEvent>
#include <QFileInfo>
#include <QFormLayout>
#include <QFontMetrics>
#include <QVBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMimeDatabase>
#include <QPushButton>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QScreen>
#include <QUrl>
#include <QWindow>
#include <QtConcurrentRun>
#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {
class DesktopIconDragPreview final : public QWidget {
public:
    DesktopIconDragPreview(const QImage& image, const QRect& icon, QPoint grabPoint)
        : QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint |
                            Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus),
          m_image(image), m_iconSize(icon.size()), m_grabOffset(icon.center() - grabPoint) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setProperty("windowTransitionsExcluded", true);
        setFixedSize(qCeil(m_iconSize.width() * maxScale) + 2, qCeil(m_iconSize.height() * maxScale) + 2);
        m_follow.setInterval(16);
        m_follow.setTimerType(Qt::PreciseTimer);
        connect(&m_follow, &QTimer::timeout, this, [this] { followCursor(); });
        connect(&m_grow, &QVariantAnimation::valueChanged, this, [this] { update(); });
        followCursor();
        show();
        m_follow.start();
        WindowTransitions::startOpacity(m_grow, 1., maxScale,
            ShellMotion::duration("motion.desktopAvoidanceMs", .52), ShellMotion::curve("out"));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF size = m_iconSize * m_grow.currentValue().toReal();
        QSizeF imageSize = m_image.size();
        imageSize.scale(size, Qt::KeepAspectRatio);
        const QPointF origin((width() - imageSize.width()) / 2., (height() - imageSize.height()) / 2.);
        painter.drawImage(QRectF(origin, imageSize), m_image);
    }

private:
    void followCursor() {
        const QPoint origin = QCursor::pos() + m_grabOffset - QPoint(width() / 2, height() / 2);
        if (origin != pos())
            move(origin);
    }

    static constexpr qreal maxScale = 1.16;
    const QImage m_image;
    const QSizeF m_iconSize;
    const QPoint m_grabOffset;
    QTimer m_follow;
    QVariantAnimation m_grow;
};

constexpr int noSort = 4;
constexpr int snapToGrid = 5;
const QString positionsSetting = QStringLiteral("shell/desktop/iconPositions");
const QString stacksSetting = QStringLiteral("shell/desktop/stacks");
const QString groupingSetting = QStringLiteral("shell/desktop/stackGroup");
const QString tagsSetting = QStringLiteral("shell/desktop/itemTags");
struct FileTag { QString name; QColor color; };
const std::array<FileTag, 8> tags {{
    {QStringLiteral("无标签"), {}},
    {QStringLiteral("红色"), QColor("#ff453a")}, {QStringLiteral("橙色"), QColor("#ff9f0a")},
    {QStringLiteral("黄色"), QColor("#ffd60a")}, {QStringLiteral("绿色"), QColor("#30d158")},
    {QStringLiteral("蓝色"), QColor("#0a84ff")}, {QStringLiteral("紫色"), QColor("#bf5af2")},
    {QStringLiteral("灰色"), QColor("#98989d")},
}};
int fileTag(const QVariantMap& values, const QString& id) {
    return qBound(0, values.value(id).toInt(), int(tags.size()) - 1);
}

QString fileCategory(const QString& path) {
    const auto mime = QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchExtension);
    const auto type = mime.name();
    if (type.startsWith("image/")) return QStringLiteral("图像");
    if (type.startsWith("video/")) return QStringLiteral("影片");
    if (type.startsWith("audio/")) return QStringLiteral("音乐");
    if (type == "application/pdf") return QStringLiteral("PDF 文稿");
    if (mime.inherits("application/zip") || mime.inherits("application/x-tar") ||
        type == "application/x-7z-compressed" || type == "application/x-rar")
        return QStringLiteral("归档");
    if (type.contains("presentation") || type == "application/vnd.ms-powerpoint")
        return QStringLiteral("演示文稿");
    if (type.contains("spreadsheet") || type == "application/vnd.ms-excel" || type == "text/csv" ||
        type == "text/tab-separated-values")
        return QStringLiteral("电子表格");
    if (type.startsWith("text/") || type.contains("document") || type == "application/msword" ||
        type == "application/rtf")
        return QStringLiteral("文稿");
    return QStringLiteral("其他");
}

QString dateGroup(const QDateTime& timestamp) {
    if (!timestamp.isValid()) return QStringLiteral("未知日期");
    const QDate date = timestamp.date();
    const auto days = date.daysTo(QDate::currentDate());
    if (days == 0) return QStringLiteral("今天");
    if (days == 1) return QStringLiteral("昨天");
    if (days >= 2 && days < 7) return QStringLiteral("最近 7 天");
    if (days >= 7 && days < 30) return QStringLiteral("最近 30 天");
    return date.toString(QStringLiteral("yyyy 年 M 月"));
}

bool validItemName(const QString& name) {
    return !name.isEmpty() && !name.endsWith(u'.') &&
        std::none_of(name.begin(), name.end(), [](QChar character) {
            return character.unicode() < 32 || QStringView(u"\\/:*?\"<>|").contains(character);
        });
}

QString knownDirectory(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    const HRESULT result = SHGetKnownFolderPath(id, 0, nullptr, &path);
    const QString directory = SUCCEEDED(result) ? QString::fromWCharArray(path) : QString{};
    CoTaskMemFree(path);
    return directory;
}

bool openShellItem(WId owner, const QString& target, LPCWSTR verb = nullptr) {
    PIDLIST_ABSOLUTE item = nullptr;
    if (FAILED(SHParseDisplayName(reinterpret_cast<LPCWSTR>(target.utf16()), nullptr, &item, 0, nullptr)))
        return false;
    SHELLEXECUTEINFOW request{sizeof(request)};
    request.hwnd = reinterpret_cast<HWND>(owner);
    request.lpVerb = verb;
    request.fMask = SEE_MASK_IDLIST;
    request.lpIDList = item;
    request.nShow = SW_SHOWNORMAL;
    const bool opened = ShellExecuteExW(&request);
    CoTaskMemFree(item);
    return opened;
}
bool duplicateShellItem(WId owner, const QString& path) {
    const auto sourcePath = QDir::toNativeSeparators(path).toStdWString();
    const auto parentPath = QDir::toNativeSeparators(QFileInfo(path).absolutePath()).toStdWString();
    ComPtr<IShellItem> source, folder;
    ComPtr<IFileOperation> operation;
    BOOL aborted = FALSE;
    return SUCCEEDED(SHCreateItemFromParsingName(sourcePath.c_str(), nullptr, IID_PPV_ARGS(&source))) &&
        SUCCEEDED(SHCreateItemFromParsingName(parentPath.c_str(), nullptr, IID_PPV_ARGS(&folder))) &&
        SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation))) &&
        SUCCEEDED(operation->SetOwnerWindow(reinterpret_cast<HWND>(owner))) &&
        SUCCEEDED(operation->SetOperationFlags(FOF_RENAMEONCOLLISION | FOFX_EARLYFAILURE)) &&
        SUCCEEDED(operation->CopyItem(source.Get(), folder.Get(), nullptr, nullptr)) &&
        SUCCEEDED(operation->PerformOperations()) &&
        SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted;
}

bool makeShortcut(const QString& path) {
    const QFileInfo source(path);
    const QDir folder(source.absolutePath());
    const auto base = source.fileName() + QStringLiteral("的替身");
    QString name = base + QStringLiteral(".lnk");
    for (int suffix = 2; folder.exists(name); ++suffix)
        name = QStringLiteral("%1 %2.lnk").arg(base).arg(suffix);
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    const auto nativeSource = QDir::toNativeSeparators(path).toStdWString();
    const auto destination = QDir::toNativeSeparators(folder.filePath(name)).toStdWString();
    return SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
        SUCCEEDED(link->SetPath(nativeSource.c_str())) && SUCCEEDED(link.As(&persist)) &&
        SUCCEEDED(persist->Save(destination.c_str(), TRUE));
}

void showItemInfo(QWidget* owner, const QString& name, const QString& path, const QString& target,
                  const QImage& icon, bool isFolder) {
    const QFileInfo file(path);
    auto* dialog = new MacDialog(owner);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("%1的简介").arg(name));
    auto* details = new QFormLayout(dialog->body());
    details->setContentsMargins(20, 12, 20, 18);
    details->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto valueLabel = [dialog](const QString& value) {
        auto* field = new QLabel(value, dialog->body());
        field->setTextFormat(Qt::PlainText);
        field->setTextInteractionFlags(Qt::TextSelectableByMouse);
        field->setWordWrap(true);
        return field;
    };
    auto* preview = new QLabel(dialog->body());
    const auto image = icon.isNull() ? ShellFileOperations::fallbackImage(isFolder) : icon;
    preview->setPixmap(QPixmap::fromImage(image.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    details->addRow(preview, valueLabel(name));
    const QLocale locale;
    const auto type = isFolder ? QStringLiteral("文件夹") : QMimeDatabase().mimeTypeForFile(file, QMimeDatabase::MatchExtension).comment();
    details->addRow(QStringLiteral("种类"), valueLabel(type));
    if (!isFolder)
        details->addRow(QStringLiteral("大小"), valueLabel(locale.formattedDataSize(file.size())));
    details->addRow(QStringLiteral("位置"), valueLabel(QDir::toNativeSeparators(file.absolutePath())));
    if (file.birthTime().isValid())
        details->addRow(QStringLiteral("创建时间"), valueLabel(locale.toString(file.birthTime(), QLocale::ShortFormat)));
    if (file.lastModified().isValid())
        details->addRow(QStringLiteral("修改时间"), valueLabel(locale.toString(file.lastModified(), QLocale::ShortFormat)));
    auto* properties = new QPushButton(QStringLiteral("系统属性…"), dialog->body());
    details->addRow(properties);
    QObject::connect(properties, &QPushButton::clicked, dialog, [dialog, target] {
        openShellItem(dialog->winId(), target, L"properties");
    });
    dialog->resize(380, dialog->sizeHint().height());
    dialog->show();
}

void quickLook(QWidget* owner, const QString& path, const QString& name, const QImage& icon, bool folder) {
    auto* dialog = new MacDialog(owner);
    dialog->setObjectName(QStringLiteral("desktopQuickLook"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(name);
    auto* layout = new QVBoxLayout(dialog->body());
    layout->setContentsMargins(18, 12, 18, 14);
    auto* preview = new QLabel(dialog->body());
    preview->setAlignment(Qt::AlignCenter);
    preview->setAccessibleName(QStringLiteral("快速查看"));
    const QSize extent(460, 280);
    preview->setFixedSize(extent);
    layout->addWidget(preview);
    const auto fallback = icon.isNull() ? ShellFileOperations::fallbackImage(folder) : icon;
    preview->setPixmap(QPixmap::fromImage(fallback.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation)));

    auto* detail = new QLabel(dialog->body());
    detail->setTextFormat(Qt::PlainText);
    detail->setText(folder ? QStringLiteral("文件夹") : QLocale().formattedDataSize(QFileInfo(path).size()));
    auto* open = new QPushButton(QStringLiteral("打开"), dialog->body());
    auto* footer = new QHBoxLayout;
    footer->addWidget(detail);
    footer->addStretch();
    footer->addWidget(open);
    layout->addLayout(footer);
    QObject::connect(open, &QPushButton::clicked, dialog, [dialog, path] {
        if (ShellFileOperations::openInExplorer(path))
            dialog->close();
    });
    if (!folder) {
        auto* thumbnail = new QFutureWatcher<QImage>(dialog);
        QObject::connect(thumbnail, &QFutureWatcher<QImage>::finished, dialog, [thumbnail, preview, extent] {
            const auto image = thumbnail->result();
            if (!image.isNull())
                preview->setPixmap(QPixmap::fromImage(image.scaled(extent, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            thumbnail->deleteLater();
        });
        thumbnail->setFuture(QtConcurrent::run(ShellFileOperations::fileImage, path, 512, true));
    }
    dialog->show();
}

}

DesktopItems::DesktopItems(std::function<void()> contentsReady, std::function<void()> wallpaperClicked,
                           std::function<void(const QString&)> settingsRequested,
                           std::function<void(const QString&)> showInFiles,
                           std::function<void(const QString&)> reportError)
    : QtGlassFlowScene(nullptr),
      m_contentsReady(std::move(contentsReady)), m_wallpaperClicked(std::move(wallpaperClicked)),
      m_settingsRequested(std::move(settingsRequested)), m_showInFiles(std::move(showInFiles)),
      m_reportError(std::move(reportError)) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setGlassObjectVisible(0, false);
    setLightSurface(true);
    setLiquidGlassSurface(LiquidGlassStyle::Surface::DesktopCard);
    setObjectName(QStringLiteral("desktopManagedItems"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAcceptDrops(true);
    setProperty("windowTransitionsExcluded", true);
    NativeWindows::markDesktopItems(winId());
    m_groupBackdropTimer.setTimerType(Qt::PreciseTimer);
    const auto updateBackdropCadence = [this] {
        const bool realtime = ShellPreferences::instance()->value("appearance/liveBackdrop", true).toBool();
        setRealtimeBackdropRendering(realtime);
        const auto interval = realtime ? displayFrameInterval(screen()) : std::chrono::milliseconds(500);
        m_groupBackdropTimer.setInterval(interval);
    };
    connect(&m_groupBackdropTimer, &QChronoTimer::timeout, this, &DesktopItems::refreshGroupBackdrop);
    connect(this, &QtGlassFlowScene::displayCadenceChanged, this, updateBackdropCadence);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [updateBackdropCadence](const QString& key) {
        if (key == "appearance/liveBackdrop")
            updateBackdropCadence();
    });
    updateBackdropCadence();
    connect(&m_avoidance, &QVariantAnimation::valueChanged, this, [this] { update(m_avoidanceDamage); });
    connect(&m_avoidance, &QVariantAnimation::finished, this, [this] { m_avoidanceStart.clear(); });
    connect(&m_groupResizeAnimation, &QVariantAnimation::valueChanged, this, [this] {
        syncGroupGlass(m_groupResize.index);
        update();
    });
    connect(&m_groupResizeAnimation, &QVariantAnimation::finished, this, [this] {
        m_groupResize = {};
        update();
    });
    NativeWindows::observeTopology(this, [this] {
        if (!isVisible())
            return;
        if (!NativeWindows::isAtDesktopLayer(winId(), {}))
            NativeWindows::placeDesktop(winId());
        if (WindowModel::desktopIconsVisible())
            m_contentsReady();
    });
    const AppSettings settings;
    m_positions = settings.value(positionsSetting).toMap();
    m_tags = settings.value(tagsSetting).toMap();
    loadIconGroups();
    setRenderScale(settings.value("performance/renderScale", .6).toFloat());
    reloadMaterialFromSettings(ShellPreferences::instance()->dark(), lightSurface());
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [this](const QString& key) {
        if (key.startsWith("material/") || key.startsWith("appearance/") || key == "shell/theme") {
            reloadMaterialFromSettings(ShellPreferences::instance()->dark(), lightSurface());
        } else if (key == "performance/renderScale") {
            setRenderScale(AppSettings().value(key, .6).toFloat());
        } else if (key == "shell/desktop/sort") {
            m_page = 0;
            reload();
        } else if (key == stacksSetting || key == groupingSetting) {
            m_page = 0;
            m_expandedStacks.clear();
            rebuildStacks();
        } else if (key == "shell/desktop/iconPreviews") {
            for (auto& item : m_items)
                item.image = {};
            for (auto& item : m_desktopItems)
                item.image = {};
            ++m_revision;
            requestIcons();
            update();
        } else if (key.startsWith("shell/desktop/")) {
            update();
        }
    });
    m_reload.setSingleShot(true);
    m_reload.setInterval(125);
    connect(&m_files, &QFileSystemWatcher::directoryChanged, &m_reload, qOverload<>(&QTimer::start));
    connect(&m_reload, &QTimer::timeout, this, &DesktopItems::reload);
    connect(&m_scan, &QFutureWatcherBase::finished, this, [this] {
        m_scanning = false;
        auto snapshot = m_scan.result();
        if (snapshot.valid) {
            QHash<QString, const Item*> cachedIcons;
            for (const auto& item : std::as_const(m_desktopItems))
                if (!item.image.isNull())
                    cachedIcons.insert(item.target, &item);
            for (auto& item : snapshot.items) {
                const auto* cached = cachedIcons.value(item.target);
                if (cached && cached->filePath == item.filePath && cached->folder == item.folder
                    && cached->modified == item.modified && cached->bytes == item.bytes)
                    item.image = cached->image;
            }
            m_desktopItems = std::move(snapshot.items);
            m_desktop = snapshot.desktop;
            QStringList paths{snapshot.desktop, snapshot.commonDesktop};
            paths.removeAll(QString{});
            paths.removeDuplicates();
            for (const auto& path : paths)
                if (!m_files.directories().contains(path))
                    m_files.addPath(path);
            m_ready = true;
            rebuildStacks();
            m_contentsReady();
        }
        if (std::exchange(m_scanAgain, false))
            reload();
    });
    connect(&m_icons, &QFutureWatcherBase::finished, this, [this] {
        m_loadingIcons = false;
        const auto result = m_icons.result();
        if (result.revision == m_revision) {
            QRegion dirty;
            for (const auto& [target, image] : result.images) {
                auto item = std::find_if(m_items.begin(), m_items.end(), [&target](const Item& entry) {
                    return entry.target == target;
                });
                if (item != m_items.end()) {
                    item->image = image;
                    const QRect bounds = itemRect(int(item - m_items.begin()));
                    if (!bounds.isEmpty()) {
                        dirty |= bounds;
                    } else {
                        const QRect group = m_groupRects.value(groupOf(target));
                        if (group.size() == m_spacing)
                            dirty |= group;
                    }
                }
                const auto original = std::find_if(m_desktopItems.begin(), m_desktopItems.end(), [&target](const Item& entry) {
                    return entry.target == target;
                });
                if (original != m_desktopItems.end())
                    original->image = image;
            }
            if (!dirty.isEmpty())
                update(dirty);
        }
        requestIcons();
    });
    reload();
}

DesktopItems::~DesktopItems() { clearDragPreview(); }

DesktopItems::Contents DesktopItems::readDesktop(int sort) {
    Contents result;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
        return result;
    {
        ComPtr<IShellFolder> desktop;
        ComPtr<IEnumIDList> entries;
        if (SUCCEEDED(SHGetDesktopFolder(&desktop)) &&
            SUCCEEDED(desktop->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &entries))) {
            result.desktop = knownDirectory(FOLDERID_Desktop);
            result.commonDesktop = knownDirectory(FOLDERID_PublicDesktop);
            result.valid = true;
            PITEMID_CHILD id = nullptr;
            const auto name = [](PCIDLIST_ABSOLUTE item, SIGDN type) {
                PWSTR value = nullptr;
                const auto status = SHGetNameFromIDList(item, type, &value);
                const QString text = SUCCEEDED(status) ? QString::fromWCharArray(value) : QString{};
                CoTaskMemFree(value);
                return text;
            };
            while (entries && entries->Next(1, &id, nullptr) == S_OK) {
                const auto absolute = reinterpret_cast<PCIDLIST_ABSOLUTE>(id);
                Item entry;
                entry.name = name(absolute, SIGDN_NORMALDISPLAY);
                entry.target = name(absolute, SIGDN_DESKTOPABSOLUTEPARSING);
                entry.filePath = QDir::fromNativeSeparators(name(absolute, SIGDN_FILESYSPATH));
                SFGAOF attributes = SFGAO_FOLDER;
                PCUITEMID_CHILD child = id;
                entry.folder = SUCCEEDED(desktop->GetAttributesOf(1, &child, &attributes)) &&
                    (attributes & SFGAO_FOLDER);
                CoTaskMemFree(id);
                if (!entry.name.isEmpty() && !entry.target.isEmpty())
                    result.items.append(std::move(entry));
            }
        }
    }
    if (SUCCEEDED(initialized))
        CoUninitialize();
    for (auto& item : result.items) {
        if (item.filePath.isEmpty())
            continue;
        const QFileInfo file(item.filePath);
        item.modified = file.lastModified();
        item.created = file.birthTime();
        item.bytes = item.folder ? 0 : file.size();
        if (!item.folder)
            item.category = fileCategory(item.filePath);
    }
    sortItems(result.items, sort);
    return result;
}

void DesktopItems::sortItems(QList<Item>& items, int sort) {
    QCollator order;
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(items.begin(), items.end(), [&order, sort](const Item& a, const Item& b) {
        if (sort == 1) {
            if (a.folder != b.folder)
                return a.folder;
            const int kind = order.compare(a.category, b.category);
            if (kind)
                return kind < 0;
        }
        if (sort == 2 && a.modified != b.modified)
            return a.modified > b.modified;
        if (sort == 3 && a.bytes != b.bytes)
            return a.bytes > b.bytes;
        if (sort == 6 && a.created != b.created)
            return a.created > b.created;
        const int comparison = order.compare(a.name, b.name);
        return comparison == 0 ? a.target < b.target : comparison < 0;
    });
}

void DesktopItems::rebuildStacks(bool animate) {
    resetGroupResize();
    const auto displayed = animate ? displayedLooseItems() : QHash<QString, QRect>{};
    const QString selected = m_items.value(m_selected).target;
    m_items.clear();
    auto* prefs = ShellPreferences::instance();
    QList<Item> loose;
    QList<Item> groupedItems;
    for (const auto& item : std::as_const(m_desktopItems))
        (groupOf(item.target) >= 0 ? groupedItems : loose).append(item);
    m_groupItemCount = int(groupedItems.size());
    if (!prefs->value(stacksSetting).toBool()) {
        m_items = std::move(loose);
    } else {
        const int mode = prefs->value(groupingSetting).toInt();
        QList<QString> groups;
        QHash<QString, QList<Item>> grouped;
        for (const auto& item : std::as_const(loose)) {
            if (mode == 3 ? item.filePath.isEmpty() : item.category.isEmpty()) {
                m_items.append(item);
                continue;
            }
            const QString name = mode == 3 ? tags.at(fileTag(m_tags, item.target)).name :
                mode == 0 ? item.category : dateGroup(mode == 1 ? item.modified : item.created);
            if (!grouped.contains(name))
                groups.append(name);
            grouped[name].append(item);
        }
        for (const auto& name : groups) {
            const auto members = grouped.value(name);
            Item stack;
            stack.name = name;
            stack.target = QStringLiteral("stack:%1:%2").arg(mode).arg(name);
            stack.stackSize = int(members.size());
            m_items.append(stack);
            if (m_expandedStacks.contains(stack.target))
                m_items.append(members);
        }
    }
    m_items.append(groupedItems);
    m_selected = -1;
    QSet<QString> visibleTargets;
    for (int index = 0; index < m_items.size(); ++index) {
        visibleTargets.insert(m_items[index].target);
        if (m_items[index].target == selected)
            m_selected = index;
    }
    m_selection.intersect(visibleTargets);
    m_pressed = false;
    m_avoidance.stop();
    m_avoidanceStart.clear();
    m_dragPlacements.clear();
    ++m_revision;
    refreshLayout();
    if (animate)
        animateAvoidance(displayed);
    update();
}

void DesktopItems::toggleStack(const QString& id) {
    if (!m_expandedStacks.remove(id))
        m_expandedStacks.insert(id);
    rebuildStacks();
}

bool DesktopItems::manualPlacement() const {
    const auto* prefs = ShellPreferences::instance();
    const auto sort = prefs->value("shell/desktop/sort", noSort).toInt();
    return !prefs->value(stacksSetting).toBool() && (sort == noSort || sort == snapToGrid);
}

void DesktopItems::savePositions() {
    AppSettings().setValue(positionsSetting, m_positions);
}

void DesktopItems::cleanUp(int sort) {
    m_positions.clear();
    m_page = 0;
    if (sort >= 0) {
        sortItems(m_desktopItems, sort);
        int slot = 0;
        for (const auto& item : std::as_const(m_desktopItems)) {
            if (slot == m_slots.size())
                break;
            if (groupOf(item.target) >= 0)
                continue;
            m_positions.insert(item.target, QVariantList{
                m_layoutArea.right() - m_slots.at(slot).right(),
                m_slots.at(slot).top() - m_layoutArea.top()});
            ++slot;
        }
    } else {
        QSet<int> used;
        for (int i = 0; i < qMin(qsizetype(looseItemCount()), m_slots.size()); ++i) {
            const QPoint origin = itemRect(i).center();
            int best = -1;
            for (int slot = 0; slot < m_slots.size(); ++slot)
                if (!used.contains(slot) && (best < 0 ||
                    (m_slots.at(slot).center() - origin).manhattanLength() <
                    (m_slots.at(best).center() - origin).manhattanLength()))
                    best = slot;
            if (best >= 0) {
                used.insert(best);
                m_positions.insert(m_items.at(i).target, QVariantList{
                    m_layoutArea.right() - m_slots.at(best).right(),
                    m_slots.at(best).top() - m_layoutArea.top()});
            }
        }
    }
    savePositions();
    rebuildStacks();
}

void DesktopItems::reload() {
    if (m_scanning) {
        m_scanAgain = true;
        return;
    }
    m_scanning = true;
    m_scan.setFuture(QtConcurrent::run(&DesktopItems::readDesktop,
        ShellPreferences::instance()->value("shell/desktop/sort").toInt()));
}

void DesktopItems::apply(QScreen* screen, bool visible, int columnWidth, int rowHeight, int iconSize, bool showItems) {
    m_showItems = showItems;
    const QSize spacing(columnWidth, rowHeight);
    const bool screenChanged = screen && windowHandle()->screen() != screen;
    if (screenChanged || spacing != m_spacing || !visible || !showItems)
        resetGroupResize();
    const bool iconsChanged = m_iconSize != iconSize || screenChanged;
    if (iconsChanged) {
        m_iconSize = iconSize;
        ++m_revision;
        for (auto& item : m_items)
            item.image = {};
        for (auto& item : m_desktopItems)
            item.image = {};
    }
    m_spacing = spacing;
    const bool present = screen && m_ready && visible;
    if (!present) {
        m_groupBackdropTimer.stop();
        hide();
        return;
    }
    if (screenChanged) {
        windowHandle()->setScreen(screen);
        NativeWindows::markDesktopItems(winId());
    }
    const QRect geometry = screen->availableGeometry();
    const bool opening = !isVisible();
    if (QWidget::geometry() != geometry)
        setGeometry(geometry);
    refreshLayout();
    if (opening) {
        show();
        NativeWindows::placeDesktop(winId());
        requestIcons();
    }
    if (iconsChanged)
        update();
}

QRect DesktopItems::cell(QRect bounds, QSize spacing, int index) {
    if (index < 0 || bounds.isEmpty() || spacing.isEmpty())
        return {};
    const int rows = qMax(1, bounds.height() / spacing.height());
    const int columns = qMax(1, bounds.width() / spacing.width());
    if (index / rows >= columns)
        return {};
    const int x = bounds.right() + 1 - (index / rows + 1) * spacing.width();
    const int y = bounds.top() + index % rows * spacing.height();
    return QRect(QPoint(x, y), spacing).intersected(bounds);
}

void DesktopItems::refreshLayout() {
    const auto previous = m_pageRects;
    const int previousPage = m_page;
    const int previousPageCount = pageCount();
    QRegion reserved;
    for (const auto* widget : DesktopWidget::desktopInstances()) {
        if (widget->isVisible() && !widget->isMinimized()) {
            const QRect footprint = widget->frameGeometry().adjusted(-6, -6, 6, 6);
            reserved += footprint.translated(-geometry().topLeft());
        }
    }
    const QRect area = rect().adjusted(10, 12, -10, -28);
    if (area != m_layoutArea)
        resetGroupResize();
    const bool sameArea = isVisible() && area == m_layoutArea;
    const auto displayed = sameArea ? displayedLooseItems() : QHash<QString, QRect>{};
    m_layoutArea = area;
    m_widgetFootprints = reserved;
    reserved |= layoutGroups();
    const bool avoiding = sameArea && reserved != m_reservedFootprints;
    m_reservedFootprints = reserved;
    QList<QRect> availableCells;
    if (m_showItems) {
        for (int i = 0;; ++i) {
            const QRect candidate = cell(area, m_spacing, i);
            if (candidate.isEmpty())
                break;
            if (!reserved.intersects(candidate))
                availableCells.append(candidate);
        }
    }
    if (m_slots != availableCells) {
        m_slots = std::move(availableCells);
        m_pressed = false;
        m_marquee = {};
    }
    m_page = qBound(0, m_page, qMax(0, pageCount() - 1));
    layoutPage();
    requestIcons();
    if (previous != m_pageRects || previousPage != m_page || previousPageCount != pageCount() ||
        (avoiding && !m_dragPlacements.isEmpty())) {
        m_dragPlacements.clear();
        if (avoiding && previousPage == m_page)
            animateAvoidance(displayed);
        else {
            m_avoidance.stop();
            m_avoidanceStart.clear();
        }
        update();
    }
}

int DesktopItems::pageCapacity() const {
    return int(m_slots.size());
}

int DesktopItems::pageCount() const {
    const int capacity = pageCapacity();
    return capacity ? (looseItemCount() + capacity - 1) / capacity : 0;
}

void DesktopItems::layoutPage() {
    m_pageRects = m_slots;
    if (!manualPlacement() || m_positions.isEmpty() || m_slots.isEmpty())
        return;
    const int first = m_page * pageCapacity();
    const int count = qMin(pageCapacity(), looseItemCount() - first);
    QList<QRect> placed(count);
    QRegion occupied = m_reservedFootprints;
    const bool snap = ShellPreferences::instance()->value("shell/desktop/sort").toInt() == snapToGrid;
    for (int i = 0; i < count; ++i) {
        const auto saved = m_positions.value(m_items.at(first + i).target).toList();
        if (saved.size() != 2)
            continue;
        const QRect wanted(QPoint(m_layoutArea.right() + 1 - m_spacing.width() - saved.at(0).toInt(),
                                  m_layoutArea.top() + saved.at(1).toInt()), m_spacing);
        if (m_layoutArea.contains(wanted) && !occupied.intersects(wanted) &&
            (!snap || m_slots.contains(wanted))) {
            placed[i] = wanted;
            occupied |= wanted;
        }
    }
    for (auto& position : placed) {
        if (!position.isEmpty())
            continue;
        const auto slot = std::find_if(m_slots.cbegin(), m_slots.cend(),
            [&occupied](const QRect& bounds) { return !occupied.intersects(bounds); });
        if (slot == m_slots.cend())
            return;
        position = *slot;
        occupied |= position;
    }
    m_pageRects = std::move(placed);
}

QHash<QString, QRect> DesktopItems::displayedLooseItems() const {
    QHash<QString, QRect> displayed;
    const int first = m_page * pageCapacity();
    const int end = qMin(looseItemCount(), first + int(m_pageRects.size()));
    for (int index = first; index < end; ++index)
        displayed.insert(m_items.at(index).target, itemRect(index));
    return displayed;
}

void DesktopItems::setDragPlacements(QHash<QString, QRect> placements) {
    if (placements == m_dragPlacements)
        return;
    const auto displayed = displayedLooseItems();
    m_dragPlacements = std::move(placements);
    animateAvoidance(displayed);
    update();
}

void DesktopItems::animateAvoidance(const QHash<QString, QRect>& previous) {
    m_avoidance.stop();
    m_avoidanceStart.clear();
    m_avoidanceDamage = {};
    const int duration = ShellMotion::duration("motion.desktopAvoidanceMs");
    if (!duration)
        return;
    const int first = m_page * pageCapacity();
    const int count = qMin(looseItemCount() - first, int(m_pageRects.size()));
    for (int slot = 0; slot < count; ++slot) {
        const auto& target = m_items[first + slot].target;
        const QRect from = previous.value(target);
        if (target == m_dragTarget)
            continue;
        const QRect destination = m_dragPlacements.value(target, m_pageRects.at(slot));
        if (!from.isEmpty() && from != destination) {
            m_avoidanceStart.insert(target, from);
            m_avoidanceDamage |= from.united(destination).adjusted(-4, -4, 4, 4);
        }
    }
    if (!m_avoidanceStart.isEmpty())
        WindowTransitions::startOpacity(m_avoidance, 0., 1., duration, ShellMotion::curve("out"));
}

bool DesktopItems::movesWithDrag(int index, int candidate) const {
    const auto& item = m_items.at(candidate);
    return candidate == index || (!item.stackSize && m_selection.contains(m_items.at(index).target) &&
                                  m_selection.contains(item.target));
}

QRect DesktopItems::itemPlacement(int index, QPoint topLeft, QList<QRect>* layout) const {
    const int first = m_page * pageCapacity();
    const int end = qMin(looseItemCount(), first + pageCapacity());
    if (index < first || index >= end || !manualPlacement() || m_slots.isEmpty())
        return {};
    const QPoint bounded(qBound(m_layoutArea.left(), topLeft.x(),
                                qMax(m_layoutArea.left(), m_layoutArea.right() + 1 - m_spacing.width())),
                         qBound(m_layoutArea.top(), topLeft.y(),
                                qMax(m_layoutArea.top(), m_layoutArea.bottom() + 1 - m_spacing.height())));
    QRect destination(bounded, m_spacing);
    const bool snap = ShellPreferences::instance()->value("shell/desktop/sort").toInt() == snapToGrid;
    const auto nearest = std::min_element(m_slots.cbegin(), m_slots.cend(), [bounded](const QRect& a, const QRect& b) {
        return (a.topLeft() - bounded).manhattanLength() < (b.topLeft() - bounded).manhattanLength();
    });
    const QPoint offset = nearest->topLeft() - bounded;
    const bool nearSlot = qAbs(offset.x()) <= m_spacing.width() / 5
                       && qAbs(offset.y()) <= m_spacing.height() / 5;
    if (snap || nearSlot)
        destination = *nearest;
    const QPoint delta = destination.topLeft() - itemRect(index, true).topLeft();
    QRegion occupied = m_reservedFootprints;
    QList<QRect> placed(end - first);
    QList<QRect> available = m_slots;
    QList<int> displaced;
    for (int i = first; i < end; ++i) {
        if (!movesWithDrag(index, i))
            continue;
        const QRect origin = itemRect(i, true);
        const QRect position = origin.translated(delta);
        if (!m_layoutArea.contains(position) || occupied.intersects(position) ||
            (snap && !m_slots.contains(position)))
            return {};
        placed[i - first] = position;
        occupied |= position;
        if (!snap && !m_slots.contains(origin))
            available.prepend(origin);
    }
    for (int i = first; i < end; ++i) {
        auto& position = placed[i - first];
        if (!position.isEmpty())
            continue;
        const QRect origin = itemRect(i, true);
        if (occupied.intersects(origin)) {
            displaced.append(i);
        } else {
            position = origin;
            occupied |= position;
        }
    }
    for (const int i : std::as_const(displaced)) {
        const QRect origin = itemRect(i, true);
        QRect closest;
        int distance = std::numeric_limits<int>::max();
        for (const auto& candidate : std::as_const(available)) {
            const int candidateDistance = (candidate.topLeft() - origin.topLeft()).manhattanLength();
            if (candidateDistance < distance && !occupied.intersects(candidate)) {
                closest = candidate;
                distance = candidateDistance;
            }
        }
        if (closest.isEmpty())
            return {};
        placed[i - first] = closest;
        occupied |= closest;
    }
    if (layout)
        *layout = std::move(placed);
    return destination;
}

QRect DesktopItems::previewItemPlacement(int dragged, QPoint topLeft) {
    QList<QRect> layout;
    const QRect placement = itemPlacement(dragged, topLeft, &layout);
    QHash<QString, QRect> displaced;
    const int first = m_page * pageCapacity();
    for (int slot = 0; slot < layout.size(); ++slot) {
        const int index = first + slot;
        const QRect bounds = layout.at(slot);
        if (!movesWithDrag(dragged, index) && itemRect(index, true) != bounds)
            displaced.insert(m_items.at(index).target, bounds);
    }
    setDragPlacements(std::move(displaced));
    return placement;
}

bool DesktopItems::moveItem(int index, QPoint topLeft) {
    QList<QRect> layout;
    if (!itemPlacement(index, topLeft, &layout).isValid())
        return false;
    auto displayed = displayedLooseItems();
    const int first = m_page * pageCapacity();
    for (int i = 0; i < layout.size(); ++i) {
        const auto& target = m_items.at(first + i).target;
        const QRect position = layout.at(i);
        if (movesWithDrag(index, first + i))
            displayed.remove(target);
        m_positions.insert(target, QVariantList{
            m_layoutArea.right() - position.right(), position.top() - m_layoutArea.top()});
    }
    m_dragPlacements.clear();
    layoutPage();
    animateAvoidance(displayed);
    savePositions();
    update();
    return true;
}

QRect DesktopItems::itemRect(int index, bool settled) const {
    if (index < 0 || index >= m_items.size())
        return {};
    const auto& target = m_items.at(index).target;
    if (index >= looseItemCount())
        return settled ? m_groupItemRects.value(target) : groupMemberVisual(index).bounds;
    const QRect base = m_pageRects.value(index - m_page * pageCapacity());
    if (settled || base.isEmpty())
        return base;
    const QRect destination = m_dragPlacements.value(target, base);
    const auto from = m_avoidanceStart.constFind(target);
    if (from == m_avoidanceStart.cend())
        return destination;
    const auto offset = QPointF(from->topLeft() - destination.topLeft()) * (1. - m_avoidance.currentValue().toReal());
    return destination.translated(offset.toPoint());
}

QFont DesktopItems::labelFont() const {
    QFont result = font();
    result.setPixelSize(ShellPreferences::instance()->value("shell/desktop/labelSize", 13).toInt());
    return result;
}

DesktopItems::ItemGeometry DesktopItems::itemGeometry(int index, const QFontMetrics& metrics,
                                                      bool sideLabel, bool info, bool settled) const {
    const auto bounds = itemRect(index, settled);
    if (bounds.isEmpty())
        return {};
    const auto& item = m_items.at(index);
    const bool grouped = index >= looseItemCount();
    const int line = metrics.height();
    const bool details = info && (item.stackSize || (!item.folder && !item.filePath.isEmpty())) &&
        (!grouped || bounds.height() >= 2 * line + 25);
    const int height = line * (details ? 2 : 1);
    const int margin = grouped ? 3 : 7;
    const int verticalPadding = grouped ? 6 : 16;
    const int size = sideLabel
        ? std::min({m_iconSize, bounds.width() / 2 - 8, bounds.height() - verticalPadding})
        : std::min({m_iconSize, bounds.width() - 2 * margin, bounds.height() - height - verticalPadding});
    if (size < 1)
        return {};
    const int iconTop = grouped ? bounds.top() + (bounds.height() - size - height - 3) / 2
                                : bounds.top() + margin;
    const QPoint origin = sideLabel ? QPoint(bounds.left() + 7, bounds.center().y() - size / 2)
                                    : QPoint(bounds.center().x() - size / 2, iconTop);
    const QRect icon(origin, QSize(size, size));
    const QRect available = sideLabel
        ? QRect(bounds.left() + size + 12, bounds.center().y() - height / 2, bounds.width() - size - 17, line)
        : QRect(bounds.left() + 5, grouped ? icon.bottom() + 4 : bounds.top() + size + 10, bounds.width() - 10, line);
    const int pad = fileTag(m_tags, item.target) ? 20 : 8;
    const QString title = metrics.elidedText(item.name, Qt::ElideMiddle, qMax(0, available.width() - pad));
    const int width = qMin(available.width(), metrics.horizontalAdvance(title) + pad);
    const int x = sideLabel ? available.x() : available.x() + (available.width() - width) / 2;
    return {icon, QRect(x, available.y(), width, line), details ? available.translated(0, line) : QRect{}, title};
}

int DesktopItems::itemAt(QPoint point, bool settled) const {
    const auto* prefs = ShellPreferences::instance();
    const QFontMetrics metrics(labelFont());
    const bool sideLabel = prefs->value("shell/desktop/labelPosition").toInt() == 1;
    const bool info = prefs->value("shell/desktop/itemInfo").toBool();
    const auto visible = visibleItems();
    for (auto it = visible.crbegin(); it != visible.crend(); ++it) {
        const int index = *it;
        if (!settled && m_groupResize.members.contains(m_items.at(index).target) &&
            (groupMemberVisual(index).opacity <= 0. || !displayedGroupBounds(m_groupResize.index).contains(point)))
            continue;
        const auto bounds = itemGeometry(index, metrics, sideLabel, info, settled);
        if (!bounds.icon.isEmpty() && (bounds.icon.adjusted(-4, -4, 4, 4).contains(point) ||
            bounds.label.contains(point) || bounds.detail.contains(point)))
            return index;
    }
    return -1;
}

void DesktopItems::repaintSelection(const QSet<QString>& previous) {
    QRegion changed;
    for (int index : visibleItems()) {
        const auto& target = m_items.at(index).target;
        if (previous.contains(target) != m_selection.contains(target))
            changed |= itemRect(index);
    }
    if (!changed.isEmpty())
        update(changed);
}

void DesktopItems::updateMarquee(QPoint cursor) {
    const auto previous = m_selection;
    const QRect old = m_marquee;
    m_marquee = QRect(m_press, cursor).normalized().intersected(rect());
    m_selection = m_extendSelection ? m_selectionBeforePress : QSet<QString>{};
    const auto* prefs = ShellPreferences::instance();
    const bool sideLabel = prefs->value("shell/desktop/labelPosition").toInt() == 1;
    const bool info = prefs->value("shell/desktop/itemInfo").toBool();
    const QFontMetrics metrics(labelFont());
    for (int index : visibleItems()) {
        const auto visual = itemGeometry(index, metrics, sideLabel, info);
        if (visual.selectionBounds().intersects(m_marquee))
            m_selection.insert(m_items.at(index).target);
    }
    repaintSelection(previous);
    update(old.united(m_marquee).adjusted(-2, -2, 2, 2));
}

bool DesktopItems::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    if (type == "windows_generic_MSG" && message && isVisible()) {
        const auto* native = static_cast<const MSG*>(message);
        if (native->message == WM_SETTINGCHANGE && native->wParam == SPI_SETDESKWALLPAPER) {
            QTimer::singleShot(0, this, &DesktopItems::refreshLayout);
        }
        if (native->message == WM_MOUSEACTIVATE) {
            *result = MA_NOACTIVATE;
            return true;
        }
        if (native->message == WM_WINDOWPOSCHANGING) {
            auto* position = reinterpret_cast<WINDOWPOS*>(native->lParam);
            if (position && !(position->flags & SWP_NOZORDER)) {
                position->flags |= SWP_NOACTIVATE | SWP_NOOWNERZORDER;
                position->hwndInsertAfter = reinterpret_cast<HWND>(
                    NativeWindows::desktopInsertAfter(reinterpret_cast<WId>(native->hwnd)));
            }
        }
    }
    return QtGlassFlowScene::nativeEvent(type, message, result);
}

const QImage& DesktopItems::itemImage(const Item& item) {
    static const QImage folder = ShellFileOperations::fallbackImage(true);
    static const QImage document = ShellFileOperations::fallbackImage(false);
    return item.image.isNull() ? (item.folder ? folder : document) : item.image;
}

void DesktopItems::paintItemImage(QPainter& painter, const QRect& bounds, const Item& item) {
    const auto& image = itemImage(item);
    QRect fitted(QPoint(), image.size().scaled(bounds.size(), Qt::KeepAspectRatio));
    fitted.moveCenter(bounds.center());
    painter.drawImage(fitted, image);
}

void DesktopItems::requestIcons() {
    if (!isVisible() || m_loadingIcons)
        return;
    QStringList pending;
    const auto add = [&](int index) {
        const auto& item = m_items.at(index);
        if (pending.size() < 16 && !item.stackSize && item.image.isNull())
            pending.append(item.target);
    };
    for (int group = 0; group < m_groupRects.size(); ++group) {
        if (m_groupRects.at(group).size() == m_spacing) {
            const auto& members = m_groupMembers.at(group);
            for (int slot = 0; slot < qMin(4, int(members.size())); ++slot)
                add(members.at(slot));
        }
    }
    for (int index : visibleItems()) {
        if (pending.size() == 16)
            break;
        add(index);
    }
    if (pending.isEmpty())
        return;
    m_loadingIcons = true;
    const int size = qRound(std::min({m_iconSize, m_spacing.width() - 14, m_spacing.height() - 28}) * devicePixelRatioF());
    const auto revision = m_revision;
    const bool previews = ShellPreferences::instance()->value("shell/desktop/iconPreviews", true).toBool();
    m_icons.setFuture(QtConcurrent::run([pending, size, revision, previews] {
        Icons result{{}, revision};
        for (const auto& target : pending) {
            auto image = ShellFileOperations::fileImage(target, size, previews);
            if (image.isNull())
                image = ShellFileOperations::fallbackImage(QFileInfo(target).isDir());
            result.images.append({target, std::move(image)});
        }
        return result;
    }));
}

void DesktopItems::paintOverlay(QPainter& painter) {
    // Nonzero alpha keeps the empty desktop available for marquee selection and drops.
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    painter.fillRect(rect(), QColor(0, 0, 0, 1));
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const auto* prefs = ShellPreferences::instance();
    const bool sideLabel = prefs->value("shell/desktop/labelPosition").toInt() == 1;
    const bool info = prefs->value("shell/desktop/itemInfo").toBool();
    painter.setFont(labelFont());
    const auto metrics = painter.fontMetrics();
    const QColor accent = prefs->accent();
    const bool darkGroupInk = !groupUsesLightInk();
    paintGroups(painter);
    const int dragging = m_draggingVisual ? draggedItem() : -1;
    const QRect groupClip = displayedGroupBounds(m_groupResize.index).adjusted(4, 4, -4, -4);
    for (int i : visibleItems(true)) {
        if (dragging >= 0 && movesWithDrag(dragging, i))
            continue;
        const auto& item = m_items.at(i);
        const auto visual = itemGeometry(i, metrics, sideLabel, info);
        if (visual.icon.isEmpty())
            continue;
        const bool resizing = m_groupResize.members.contains(item.target);
        if (resizing) {
            const qreal opacity = groupMemberVisual(i).opacity;
            if (opacity <= 0.)
                continue;
            painter.save();
            painter.setClipRect(groupClip, Qt::IntersectClip);
            painter.setOpacity(opacity);
        }
        const bool selected = m_selection.contains(item.target);
        if (selected) {
            painter.setPen(QPen(QColor(255, 255, 255, 75), 1));
            painter.setBrush(QColor(24, 26, 31, 108));
            painter.drawRoundedRect(visual.icon.adjusted(-4, -4, 4, 4), 8, 8);
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(visual.label, 4, 4);
        }
        if (item.stackSize) {
            const QRect pile = visual.icon;
            painter.setPen(QPen(QColor(75, 85, 105, 170), 1));
            for (int layer = 2; layer >= 0; --layer) {
                painter.setBrush(QColor(230 - layer * 13, 239 - layer * 10, 252 - layer * 8, 245));
                painter.drawRoundedRect(pile.adjusted(5 + layer * 3, 8 - layer * 3, -8 + layer * 3, -2 - layer * 3), 5, 5);
            }
            painter.setPen(QColor(42, 56, 78));
            painter.drawText(pile, Qt::AlignCenter, m_expandedStacks.contains(item.target)
                ? QStringLiteral("⌄") : QString::number(item.stackSize));
        } else {
            paintItemImage(painter, visual.icon, item);
        }
        const auto drawLabel = [&](const QRect& line, const QString& text, const QColor& color, bool shadow) {
            if (shadow) {
                painter.setPen(QColor(0, 0, 0, 225));
                painter.drawText(line.translated(0, 1), Qt::AlignCenter, text);
            }
            painter.setPen(color);
            painter.drawText(line, Qt::AlignCenter, text);
        };
        const int tag = fileTag(m_tags, item.target);
        QRect labelText = visual.label;
        if (tag) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(tags.at(tag).color);
            painter.drawEllipse(QPoint(visual.label.left() + 7, visual.label.center().y()), 3, 3);
            labelText.adjust(12, 0, 0, 0);
        }
        const bool darkInk = darkGroupInk && i >= looseItemCount();
        const QColor labelInk = (!selected && darkInk) ? QColor(26, 42, 64) : Qt::white;
        drawLabel(labelText, visual.title, labelInk, !selected && !darkInk);
        if (!visual.detail.isEmpty())
            drawLabel(visual.detail,
                item.stackSize ? QStringLiteral("%1 个项目").arg(item.stackSize) : QLocale().formattedDataSize(item.bytes),
                darkInk ? QColor(65, 86, 114) : QColor(225, 235, 248), !darkInk);
        if (resizing)
            painter.restore();
    }
    if (!m_marquee.isEmpty()) {
        painter.setBrush(QColor(255, 255, 255, 33));
        painter.setPen(QPen(QColor(255, 255, 255, 155), 1));
        painter.drawRect(m_marquee.adjusted(0, 0, -1, -1));
    }
    if (pageCount() > 1) {
        painter.setPen(Qt::white);
        painter.drawText(rect().adjusted(0, height() - 26, -16, 0), Qt::AlignRight | Qt::AlignVCenter,
                         QStringLiteral("%1 / %2").arg(m_page + 1).arg(pageCount()));
    }
}

void DesktopItems::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_press = event->position().toPoint();
    const int group = groupAt(m_press);
    if (group >= 0) {
        m_resizingGroup = groupHandle(displayedGroupBounds(group)).contains(m_press);
        if (m_resizingGroup || itemAt(m_press) < 0) {
            m_editingGroup = group;
            m_groupPressBounds = m_groupRects.at(group);
            return;
        }
    }
    m_pressed = true;
    m_marquee = {};
    m_selectionBeforePress = m_selection;
    m_extendSelection = bool(event->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::ShiftModifier));
    m_pressedItem = itemAt(m_press);
    m_selected = m_pressedItem;
    if (m_pressedItem < 0) {
        if (!m_extendSelection)
            m_selection.clear();
    } else {
        const auto target = m_items.at(m_pressedItem).target;
        if (m_extendSelection && m_selection.remove(target)) {
            m_selected = -1;
        } else {
            if (!m_extendSelection && !m_selection.contains(target))
                m_selection.clear();
            m_selection.insert(target);
        }
    }
    repaintSelection(m_selectionBeforePress);
}

void DesktopItems::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;
    if (const int group = std::exchange(m_editingGroup, -1); group >= 0) {
        unsetCursor();
        const QPoint point = event->position().toPoint();
        if (m_groupRects.value(group) != m_groupPressBounds) {
            saveIconGroups();
        } else if (!m_resizingGroup &&
                   (point - m_press).manhattanLength() < QApplication::startDragDistance() &&
                   groupPreviewHit(group).contains(m_press) && groupPreviewHit(group).contains(point)) {
            openGroupPreview(group);
        }
        return;
    }
    if (!std::exchange(m_pressed, false))
        return;
    if (!m_marquee.isEmpty()) {
        update(m_marquee.adjusted(-2, -2, 2, 2));
        m_marquee = {};
        return;
    }
    const int released = itemAt(event->position().toPoint());
    if (m_pressedItem >= 0 && released == m_pressedItem && !m_extendSelection) {
        if (m_items.at(released).stackSize) {
            toggleStack(m_items.at(released).target);
            return;
        }
        const auto previous = m_selection;
        m_selection = {m_items.at(released).target};
        repaintSelection(previous);
        return;
    }
    if (m_pressedItem < 0 && released < 0 && !m_extendSelection
        && (m_press - event->position().toPoint()).manhattanLength() < QApplication::startDragDistance())
        m_wallpaperClicked();
}

void DesktopItems::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressed = false;
        const int index = itemAt(event->position().toPoint());
        if (index >= 0 && !m_items[index].stackSize)
            openItem(index);
    }
}

void DesktopItems::openItem(int index) {
    if (index >= 0 && index < m_items.size())
        openItem(m_items.at(index));
}

void DesktopItems::openItem(const Item& item) {
    const QString suffix = QFileInfo(item.filePath).suffix().toLower();
    const bool launcher = suffix == "lnk" || suffix == "url" || suffix == "exe" || suffix == "appref-ms";
    const bool opened = launcher ? openShellItem(winId(), item.target)
        : ShellFileOperations::openInExplorer(item.target);
    if (!opened)
        m_reportError(QStringLiteral("无法打开 %1").arg(item.name));
}

void DesktopItems::mouseMoveEvent(QMouseEvent* event) {
    const QPoint point = event->position().toPoint();
    if (m_editingGroup >= 0) {
        resizeGroupFromPointer(point);
        return;
    }
    if (!m_pressed) {
        const int group = groupAt(point);
        if (group >= 0 && groupHandle(displayedGroupBounds(group)).contains(point))
            setCursor(Qt::SizeFDiagCursor);
        else if (group >= 0 && groupPreviewHit(group).contains(point))
            setCursor(Qt::PointingHandCursor);
        else if (group >= 0 && groupTitleBand(group).contains(point))
            setCursor(Qt::SizeAllCursor);
        else
            unsetCursor();
    }
    if (!m_pressed || (m_marquee.isEmpty() &&
            (m_press - event->position().toPoint()).manhattanLength() < QApplication::startDragDistance()))
        return;
    if (m_pressedItem < 0) {
        updateMarquee(event->position().toPoint());
        return;
    }
    if (m_pressedItem >= m_items.size())
        return;
    m_pressed = false;
    const auto item = m_items[m_pressedItem];
    if (item.stackSize)
        return;
    const auto* prefs = ShellPreferences::instance();
    const auto icon = itemGeometry(m_pressedItem, QFontMetrics(labelFont()),
        prefs->value("shell/desktop/labelPosition").toInt() == 1,
        prefs->value("shell/desktop/itemInfo").toBool()).icon;
    if (icon.isEmpty())
        return;
    m_dragTarget = item.target;
    m_dragOffset = m_press - itemRect(m_pressedItem).topLeft();
    auto* drag = new QDrag(this);
    auto* data = new QMimeData;
    QList<QUrl> files;
    for (const auto& entry : std::as_const(m_items))
        if (!entry.filePath.isEmpty() && m_selection.contains(entry.target))
            files.append(QUrl::fromLocalFile(entry.filePath));
    if (!files.isEmpty())
        data->setUrls(files);
    data->setData("application/x-macdows-desktop-item", {});
    drag->setMimeData(data);
    // Keep native file transfers, with a separate visual that can animate during the drag.
    QPixmap transparent(1, 1);
    transparent.fill(Qt::transparent);
    drag->setPixmap(transparent);
    drag->setHotSpot(QPoint(0, 0));
    DesktopIconDragPreview preview(itemImage(item), icon, m_press);
    m_draggingVisual = true;
    update();
    const QPointer<QDrag> activeDrag(drag);
    drag->exec(Qt::CopyAction | Qt::MoveAction);
    preview.hide();
    if (activeDrag) {
        clearDragPreview();
        m_dragTarget.clear();
        m_draggingVisual = false;
        update();
        activeDrag->deleteLater();
    }
}

void DesktopItems::saveTags() {
    AppSettings().setValue(tagsSetting, m_tags);
}

void DesktopItems::addTagsMenu(LiquidGlassMenu* menu, const QStringList& targets) {
    if (targets.isEmpty())
        return;
    auto* submenu = LiquidGlassMenu::reusable(menu, QStringLiteral("desktop-tags"));
    if (!submenu)
        return;
    submenu->setTitle(QStringLiteral("标签"));
    menu->addMenu(submenu);
    for (int label = 0; label < int(tags.size()); ++label) {
        const auto& tag = tags.at(label);
        auto* action = submenu->addAction(tag.name);
        action->setCheckable(true);
        action->setChecked(std::all_of(targets.cbegin(), targets.cend(), [this, label](const QString& id) {
            return fileTag(m_tags, id) == label;
        }));
        if (label) {
            QPixmap icon(16, 16);
            icon.fill(Qt::transparent);
            QPainter mark(&icon);
            mark.setRenderHint(QPainter::Antialiasing);
            mark.setPen(Qt::NoPen);
            mark.setBrush(tag.color);
            mark.drawEllipse(QRect(3, 3, 10, 10));
            mark.end();
            action->setIcon(QIcon(icon));
        }
        connect(action, &QAction::triggered, this, [this, targets, label] {
            for (const auto& id : targets) {
                if (label)
                    m_tags.insert(id, label);
                else
                    m_tags.remove(id);
            }
            saveTags();
            rebuildStacks();
        });
    }
}

LiquidGlassMenu* DesktopItems::prepareDesktopMenu() {
    // A native popup owned by this layered HWND can restack the entire desktop
    // when Qt creates the popup or initializes its OpenGL backing store.
    if (!m_contextMenu) {
        m_contextMenu = std::make_unique<LiquidGlassMenu>(font());
        m_contextMenu->setHostWidget(this);
    }
    auto* menu = m_contextMenu.get();
    menu->clear();
    menu->setFont(font());
    return menu;
}

void DesktopItems::contextMenuEvent(QContextMenuEvent* event) {
    if (m_contextMenu && m_contextMenu->isVisible()) {
        event->accept();
        return;
    }
    const auto previous = m_selection;
    const int index = itemAt(event->pos());
    m_selected = index;
    if (index < 0 || !m_selection.contains(m_items.at(index).target)) {
        m_selection.clear();
        if (index >= 0)
            m_selection.insert(m_items.at(index).target);
    }
    if (previous != m_selection) {
        repaintSelection(previous);
        // Commit the selected icon before the popup samples the desktop.
        QApplication::sendPostedEvents(this, QEvent::UpdateRequest);
    }
    auto* menu = prepareDesktopMenu();
    QStringList selectedPaths, selectedTargets;
    for (const auto& item : std::as_const(m_items)) {
        if (!item.filePath.isEmpty() && m_selection.contains(item.target)) {
            selectedPaths.append(item.filePath);
            selectedTargets.append(item.target);
        }
    }
    const int hitGroup = groupAt(event->pos());
    const int memberGroup = index >= 0 ? groupOf(m_items.at(index).target) : -1;
    const QRect groupBounds = displayedGroupBounds(hitGroup);
    if (hitGroup >= 0 && (memberGroup < 0 || groupHandle(groupBounds).contains(event->pos()))) {
        addGroupMenu(menu, hitGroup);
        menu->popupContext(event, LiquidGlassMenu::ContextTarget::Desktop,
                           groupBounds.translated(mapToGlobal(QPoint())));
        return;
    }
    if (memberGroup >= 0) {
        auto* submenu = LiquidGlassMenu::reusable(menu, QStringLiteral("desktop-group"));
        if (submenu) {
            submenu->setTitle(QStringLiteral("分组设置"));
            addGroupMenu(submenu, memberGroup);
            menu->addMenu(submenu);
        }
        const auto target = m_items.at(index).target;
        connect(menu->addAction(QStringLiteral("移出图标分组")), &QAction::triggered, this,
                [this, target] { removeFromGroups({target}); });
        menu->addSeparator();
    }
    if (selectedPaths.size() > 1) {
        auto* group = menu->addAction(QStringLiteral("用所选项目新建文件夹（%1 个项目）").arg(selectedPaths.size()));
        group->setEnabled(!m_desktop.isEmpty());
        connect(group, &QAction::triggered, this, [this, selectedPaths] {
            const QDir desktop(m_desktop);
            const auto base = QStringLiteral("包含项目的新建文件夹");
            QString name = base;
            for (int suffix = 2; desktop.exists(name); ++suffix)
                name = QStringLiteral("%1 %2").arg(base).arg(suffix);
            if (!desktop.mkdir(name)) {
                m_reportError(QStringLiteral("无法创建文件夹"));
                return;
            }
            const auto result = ShellFileOperations::transfer(selectedPaths, desktop.filePath(name), Qt::MoveAction, winId());
            if (!result.completed)
                desktop.rmdir(name); // Remove only an empty folder if the transfer was cancelled.
            if (!result.error.isEmpty())
                m_reportError(result.error);
            reload();
        });
        connect(menu->addAction(QStringLiteral("拷贝")), &QAction::triggered, this, [selectedPaths] {
            auto* mime = new QMimeData;
            QList<QUrl> urls;
            for (const auto& path : selectedPaths)
                urls.append(QUrl::fromLocalFile(path));
            mime->setUrls(urls);
            QApplication::clipboard()->setMimeData(mime);
        });
        connect(menu->addAction(QStringLiteral("拷贝为路径名称")), &QAction::triggered, this, [selectedPaths] {
            QStringList names;
            for (const auto& path : selectedPaths)
                names.append(QDir::toNativeSeparators(path));
            QApplication::clipboard()->setText(names.join(u'\n'));
        });
        addTagsMenu(menu, selectedTargets);
    } else if (index >= 0 && m_items.at(index).stackSize) {
        const auto id = m_items.at(index).target;
        const auto label = m_expandedStacks.contains(id) ? QStringLiteral("收起叠放") : QStringLiteral("展开叠放");
        connect(menu->addAction(label), &QAction::triggered, this, [this, id] { toggleStack(id); });
    } else if (index >= 0) {
        const auto item = m_items[index];
        connect(menu->addAction(QStringLiteral("打开")), &QAction::triggered, this, [this, item] {
            openItem(item);
        });
        if (!item.folder && !item.filePath.isEmpty()) {
            connect(menu->addAction(QStringLiteral("打开方式…")), &QAction::triggered, this, [this, item] {
                const auto path = QDir::toNativeSeparators(item.filePath).toStdWString();
                const OPENASINFO request{path.c_str(), nullptr, OAIF_EXEC};
                if (FAILED(SHOpenWithDialog(reinterpret_cast<HWND>(winId()), &request)))
                    m_reportError(QStringLiteral("无法选择 %1 的打开方式").arg(item.name));
            });
        }
        if (!item.filePath.isEmpty()) {
            menu->addSeparator();
            connect(menu->addAction(QStringLiteral("移到废纸篓")), &QAction::triggered, this, [this, item] {
                if (!QFile::moveToTrash(item.filePath))
                    m_reportError(QStringLiteral("无法将 %1 移到废纸篓").arg(item.name));
                else
                    reload();
            });
        }
        menu->addSeparator();
        connect(menu->addAction(QStringLiteral("显示简介")), &QAction::triggered, this, [this, item] {
            if (!item.filePath.isEmpty())
                showItemInfo(this, item.name, item.filePath, item.target, item.image, item.folder);
            else if (!openShellItem(winId(), item.target, L"properties"))
                m_reportError(QStringLiteral("无法显示 %1 的简介").arg(item.name));
        });
        if (!item.filePath.isEmpty()) {
            connect(menu->addAction(QStringLiteral("重新命名…")), &QAction::triggered, this, [this, item] {
                QTimer::singleShot(0, this, [this, item] {
                    const QFileInfo file(item.filePath);
                    bool accepted = false;
                    const auto name = QInputDialog::getText(this, QStringLiteral("重新命名"),
                        QStringLiteral("名称"), QLineEdit::Normal, file.fileName(), &accepted).trimmed();
                    if (!accepted || name == file.fileName())
                        return;
                    QDir dir(file.absolutePath());
                    if (!validItemName(name) || !dir.rename(file.fileName(), name)) {
                        m_reportError(QStringLiteral("无法将 %1 重新命名为 %2").arg(item.name, name));
                        return;
                    }
                    const auto renamed = QDir::toNativeSeparators(dir.filePath(name));
                    if (const int group = groupOf(item.target); group >= 0) {
                        auto& members = m_groups[group].members;
                        members[members.indexOf(item.target)] = renamed;
                        saveIconGroups();
                    }
                    if (const auto tag = m_tags.take(item.target); tag.isValid()) {
                        m_tags.insert(renamed, tag);
                        saveTags();
                    }
                    reload();
                });
            });
            connect(menu->addAction(QStringLiteral("复制")), &QAction::triggered, this, [this, item] {
                if (duplicateShellItem(winId(), item.filePath))
                    reload();
                else
                    m_reportError(QStringLiteral("无法复制 %1").arg(item.name));
            });
            connect(menu->addAction(QStringLiteral("制作替身")), &QAction::triggered, this, [this, item] {
                if (makeShortcut(item.filePath))
                    reload();
                else
                    m_reportError(QStringLiteral("无法为 %1 制作替身").arg(item.name));
            });
            connect(menu->addAction(QStringLiteral("快速查看")), &QAction::triggered, this, [this, item] {
                quickLook(this, item.filePath, item.name, item.image, item.folder);
            });
            menu->addSeparator();
            connect(menu->addAction(QStringLiteral("拷贝")), &QAction::triggered, this, [item] {
                auto* mime = new QMimeData;
                mime->setUrls({QUrl::fromLocalFile(item.filePath)});
                QApplication::clipboard()->setMimeData(mime);
            });
            connect(menu->addAction(QStringLiteral("拷贝为路径名称")), &QAction::triggered, this, [item] {
                QApplication::clipboard()->setText(QDir::toNativeSeparators(item.filePath));
            });
            connect(menu->addAction(QStringLiteral("在文件资源管理器中定位")), &QAction::triggered, this,
                    [this, item] { m_showInFiles(item.filePath); });
            addTagsMenu(menu, selectedTargets);
        }
    } else {
        auto* newFolder = menu->addAction(QStringLiteral("新建文件夹"));
        newFolder->setEnabled(!m_desktop.isEmpty());
        connect(newFolder, &QAction::triggered, this, [this] {
            QDir desktop(m_desktop);
            const QString base = QStringLiteral("未命名文件夹");
            QString name = base;
            for (int number = 2; desktop.exists(name); ++number)
                name = QStringLiteral("%1 %2").arg(base).arg(number);
            if (desktop.mkdir(name))
                reload();
            else
                m_reportError(QStringLiteral("无法创建文件夹"));
        });
        const auto* clipboard = QApplication::clipboard()->mimeData();
        if (!m_desktop.isEmpty() && ShellFileOperations::validDropSources(clipboard)) {
            QStringList paths;
            for (const auto& url : clipboard->urls())
                paths.append(url.toLocalFile());
            connect(menu->addAction(QStringLiteral("粘贴项目")), &QAction::triggered, this, [this, paths] {
                const auto result = ShellFileOperations::transfer(paths, m_desktop, Qt::CopyAction, winId());
                if (!result.error.isEmpty())
                    m_reportError(result.error);
            });
        }
        menu->addSeparator();
        connect(menu->addAction(QStringLiteral("更改墙纸…")), &QAction::triggered, this,
                [] { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:personalization-background"))); });
        connect(menu->addAction(QStringLiteral("编辑小组件…")), &QAction::triggered, this,
                [this] { m_settingsRequested(QStringLiteral("library")); });
        menu->addSeparator();
        connect(menu->addAction(QStringLiteral("打开桌面文件夹")), &QAction::triggered, this,
                [this] { ShellFileOperations::openInExplorer(m_desktop); });
        auto* prefs = ShellPreferences::instance();
        auto* stacks = menu->addAction(QStringLiteral("使用叠放"));
        stacks->setCheckable(true);
        stacks->setChecked(prefs->value(stacksSetting).toBool());
        connect(stacks, &QAction::triggered, this, [prefs](bool enabled) { prefs->setValue(stacksSetting, enabled); });
        const auto choices = [this, menu](const QString& role, const QString& title, const QStringList& names,
                                          const QList<int>& modes, int current, std::function<void(int)> change) {
            auto* submenu = LiquidGlassMenu::reusable(menu, role);
            if (!submenu)
                return;
            submenu->setTitle(title);
            menu->addMenu(submenu);
            for (int mode : modes) {
                auto* action = submenu->addAction(names.at(mode));
                action->setCheckable(current >= 0);
                action->setChecked(current == mode);
                connect(action, &QAction::triggered, this, [change, mode] { change(mode); });
            }
        };
        if (stacks->isChecked()) {
            choices(QStringLiteral("desktop-group"), QStringLiteral("叠放分组方式"),
                {QStringLiteral("种类"), QStringLiteral("修改日期"), QStringLiteral("创建日期"), QStringLiteral("标签")},
                {0, 1, 2, 3}, prefs->value(groupingSetting).toInt(),
                [prefs](int mode) { prefs->setValue(groupingSetting, mode); });
        } else {
            const QStringList labels{QStringLiteral("名称"), QStringLiteral("种类"), QStringLiteral("修改日期"),
                QStringLiteral("大小"), QStringLiteral("无"), QStringLiteral("对齐网格"), QStringLiteral("创建日期")};
            choices(QStringLiteral("desktop-sort"), QStringLiteral("排序方式"), labels,
                {noSort, snapToGrid, 0, 1, 2, 6, 3}, prefs->value("shell/desktop/sort", noSort).toInt(),
                [prefs](int mode) { prefs->setValue("shell/desktop/sort", mode); });
            if (manualPlacement()) {
                connect(menu->addAction(QStringLiteral("整理")), &QAction::triggered, this, [this] { cleanUp(-1); });
                choices(QStringLiteral("desktop-cleanup"), QStringLiteral("整理方式"), labels, {0, 1, 2, 6, 3},
                    -1, [this](int mode) { cleanUp(mode); });
            }
        }
        connect(menu->addAction(QStringLiteral("查看显示选项")), &QAction::triggered, this,
                [this] { m_settingsRequested(QStringLiteral("settings:DesktopTakeover")); });
    }
    const auto* prefs = ShellPreferences::instance();
    const auto item = itemGeometry(index, QFontMetrics(labelFont()),
        prefs->value("shell/desktop/labelPosition").toInt() == 1,
        prefs->value("shell/desktop/itemInfo").toBool());
    const QRect hit = item.icon.isEmpty() ? QRect{}
        : item.icon.adjusted(-4, -4, 4, 4).united(item.label).united(item.detail);
    menu->popupContext(event, LiquidGlassMenu::ContextTarget::Desktop, hit.translated(mapToGlobal(QPoint())));
    event->accept();
}

void DesktopItems::wheelEvent(QWheelEvent* event) {
    const int pages = pageCount();
    const int delta = event->angleDelta().y() ? event->angleDelta().y() : event->pixelDelta().y();
    if (!delta || pages < 2)
        return;
    m_page = qBound(0, m_page + (delta < 0 ? 1 : -1), pages - 1);
    m_selected = -1;
    m_selection.clear();
    m_pressed = false;
    m_avoidance.stop();
    m_avoidanceStart.clear();
    m_dragPlacements.clear();
    layoutPage();
    requestIcons();
    update();
    event->accept();
}

QString DesktopItems::dropFolder(QPoint point, bool settled) const {
    const int index = itemAt(point, settled);
    return index >= 0 && m_items[index].folder && !m_items[index].filePath.isEmpty()
        ? m_items[index].filePath : m_desktop;
}

void DesktopItems::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

int DesktopItems::draggedItem() const {
    const auto dragged = std::find_if(m_items.cbegin(), m_items.cend(), [this](const Item& item) {
        return !m_dragTarget.isEmpty() && item.target == m_dragTarget;
    });
    return dragged == m_items.cend() ? -1 : int(dragged - m_items.cbegin());
}

void DesktopItems::clearDragPreview() {
    setDragPlacements({});
    if (!std::exchange(m_dragPreviewVisible, false))
        return;
    GridPlacementOverlay::dismiss();
}

void DesktopItems::dragLeaveEvent(QDragLeaveEvent* event) {
    clearDragPreview();
    event->accept();
}

void DesktopItems::dragMoveEvent(QDragMoveEvent* event) {
    const QPoint point = event->position().toPoint();
    const bool ownDrag = event->source() == this;
    const bool rearrange = ownDrag && !event->modifiers().testFlag(Qt::ControlModifier);
    if (rearrange) {
        const QRect group = groupDrop(point, event->modifiers().testFlag(Qt::ShiftModifier), false);
        if (!group.isEmpty()) {
            setDragPlacements({});
            m_dragPreviewVisible = true;
            GridPlacementOverlay::display(QRect(mapToGlobal(group.topLeft()), group.size()));
            event->setDropAction(Qt::MoveAction);
            event->accept(QRect());
            return;
        }
    }
    const QString destination = dropFolder(point, ownDrag);
    if (rearrange && destination == m_desktop && manualPlacement()) {
        const QRect placement = previewItemPlacement(draggedItem(), point - m_dragOffset);
        if (placement.isEmpty()) {
            clearDragPreview();
            event->ignore(QRect());
            return;
        }
        if (m_slots.contains(placement)) {
            m_dragPreviewVisible = true;
            GridPlacementOverlay::display(QRect(mapToGlobal(placement.topLeft()), placement.size()));
        } else if (std::exchange(m_dragPreviewVisible, false)) {
            GridPlacementOverlay::dismiss();
        }
        event->setDropAction(Qt::MoveAction);
        event->accept(QRect());
        return;
    }
    clearDragPreview();
    const auto action = ShellFileOperations::dropAction(event, destination);
    if (action == Qt::IgnoreAction) {
        event->ignore();
        return;
    }
    event->setDropAction(action);
    event->accept();
}

void DesktopItems::dropEvent(QDropEvent* event) {
    const QPoint point = event->position().toPoint();
    const bool ownDrag = event->source() == this;
    const bool rearrange = ownDrag && !event->modifiers().testFlag(Qt::ControlModifier);
    if (rearrange && !groupDrop(point, event->modifiers().testFlag(Qt::ShiftModifier), true).isEmpty()) {
        clearDragPreview();
        event->setDropAction(Qt::MoveAction);
        event->accept();
        return;
    }
    const QString destination = dropFolder(point, ownDrag);
    if (rearrange && destination == m_desktop) {
        if (moveItem(draggedItem(), point - m_dragOffset)) {
            event->setDropAction(Qt::MoveAction);
            event->accept();
        }
        clearDragPreview();
        return;
    }
    clearDragPreview();
    const auto action = ShellFileOperations::dropAction(event, destination);
    if (action == Qt::IgnoreAction || destination.isEmpty())
        return;
    QStringList sources;
    for (const auto& url : event->mimeData()->urls())
        sources.append(url.toLocalFile());
    if (action == Qt::MoveAction && std::all_of(sources.cbegin(), sources.cend(), [&destination](const QString& source) {
            return QFileInfo(source).absolutePath().compare(destination, Qt::CaseInsensitive) == 0;
        }))
        return;
    const auto result = ShellFileOperations::transfer(sources, destination, action, winId());
    if (result.completed || result.skipped) {
        event->setDropAction(action);
        event->accept();
    } else if (!result.error.isEmpty()) {
        m_reportError(result.error);
    }
}
