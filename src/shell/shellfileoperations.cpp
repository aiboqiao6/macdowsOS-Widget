#include "shellfileoperations.h"
#include "shellappearance.h"
#include "shellpreferences.h"
#include "ui/macdialog.h"
#include <QCheckBox>
#include <QKeyEvent>
#include <QEventLoop>
#include <QFile>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QScopeGuard>
#include <QApplication>
#include <QPushButton>
#include <QStyle>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>
#include <QDir>
#include <QIcon>
#include <QFileInfo>
#include <QMimeData>
#include <QDropEvent>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QUrl>
#include <qt_windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <cstring>
#include <optional>
using Microsoft::WRL::ComPtr;
namespace {
struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool valid() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};
struct TransferState {
    std::atomic_bool stopped{false};
    std::atomic_int itemProgress{0};
};

struct FinderTransferWindow {
    MacDialog &dialog;
    const TransferState &state;
};

// This list is scoped to the synchronous GUI entry point; workers only update TransferState.
QList<FinderTransferWindow *> finderTransferWindows;

FinderTransferWindow *latestFinderTransferWindow()
{
    for (auto it = finderTransferWindows.crbegin(); it != finderTransferWindows.crend(); ++it)
        if (!(*it)->state.stopped.load())
            return *it;
    return nullptr;
}

class TransferProgress final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IFileOperationProgressSink> {
public:
    TransferProgress(TransferState *state, int index) : m_state(state), m_index(index) {}
    HRESULT result = S_OK;
    IFACEMETHODIMP StartOperations() override { return check(); }
    IFACEMETHODIMP FinishOperations(HRESULT status) override { return remember(status); }
    IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return check(); }
    IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT status, IShellItem*) override { return remember(status); }
    IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return check(); }
    IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT status, IShellItem*) override { return remember(status); }
    IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return check(); }
    IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT status, IShellItem*) override { return remember(status); }
    IFACEMETHODIMP PreDeleteItem(DWORD, IShellItem*) override { return check(); }
    IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT status, IShellItem*) override { return remember(status); }
    IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return check(); }
    IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT status, IShellItem*) override { return remember(status); }
    IFACEMETHODIMP UpdateProgress(UINT total, UINT done) override {
        const int part = total ? int(100ULL * qMin(done, total) / total) : 0;
        m_state->itemProgress.store(101 * m_index + part);
        return check();
    }
    IFACEMETHODIMP ResetTimer() override { return S_OK; }
    IFACEMETHODIMP PauseTimer() override { return S_OK; }
    IFACEMETHODIMP ResumeTimer() override { return S_OK; }
private:
    HRESULT check() const { return m_state->stopped.load() ? E_ABORT : S_OK; }
    HRESULT remember(HRESULT status) {
        if (FAILED(status)) result = status;
        return S_OK;
    }
    TransferState *m_state;
    int m_index;
};

void setStagingHidden(const QString &path, bool hidden)
{
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    const DWORD attributes = GetFileAttributesW(nativePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    const DWORD desired = hidden ? attributes | FILE_ATTRIBUTE_HIDDEN : attributes & ~FILE_ATTRIBUTE_HIDDEN;
    if (desired != attributes)
        SetFileAttributesW(nativePath.c_str(), desired);
}

struct TransferItem {
    QString path;
    QString name;
    bool replace = false;
    std::optional<FILE_ID_INFO> existingId;
};

QString destinationName(const QFileInfo &info, const QDir &destination,
                        ShellFileOperations::Naming naming, const QSet<QString> &reserved)
{
    if (info.absolutePath().compare(destination.absolutePath(), Qt::CaseInsensitive) != 0)
        return info.fileName();
    const bool finderDuplicate = naming == ShellFileOperations::Naming::FinderDuplicate;
    const QString name = info.fileName();
    QString extension;
    if (finderDuplicate) {
        const auto dot = name.indexOf(QLatin1Char('.'), 1);
        if (dot >= 0)
            extension = name.mid(dot);
    } else if (info.isFile() && !info.completeSuffix().isEmpty()) {
        extension = QStringLiteral(".") + info.completeSuffix();
    }
    QString base = name.chopped(extension.size());
    if (finderDuplicate) {
        static const QRegularExpression copySuffix(QStringLiteral("_副本[0-9]*$"));
        base.remove(copySuffix);
    }
    base += finderDuplicate ? QStringLiteral("_副本") : QStringLiteral(" 副本");
    for (int i = 1; i <= 4096; ++i) {
        const QString number = i == 1 ? QString{} : QString::number(i);
        const QString space = i > 1 && !finderDuplicate ? QStringLiteral(" ") : QString{};
        const QString name = base + space + number + extension;
        const QFileInfo existing(destination.filePath(name));
        if (!existing.exists() && !existing.isSymLink() && !reserved.contains(name.toCaseFolded()))
            return name;
    }
    return {};
}

HRESULT shellItem(const QString &path, ComPtr<IShellItem> &item) {
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    return SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&item));
}

bool renameWithoutReplacing(const QString &from, const QString &to)
{
    const auto source = QDir::toNativeSeparators(from).toStdWString();
    const auto target = QDir::toNativeSeparators(to).toStdWString();
    return MoveFileExW(source.c_str(), target.c_str(), 0);
}

bool pathExists(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

std::optional<FILE_ID_INFO> fileIdentity(const QString &path)
{
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    const HANDLE file = CreateFileW(nativePath.c_str(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::nullopt;
    FILE_ID_INFO identity{};
    const BOOL read = GetFileInformationByHandleEx(file, FileIdInfo, &identity, sizeof(identity));
    CloseHandle(file);
    if (!read)
        return std::nullopt;
    return identity;
}

bool isSameFile(const std::optional<FILE_ID_INFO> &expected, const QString &path)
{
    if (!expected)
        return false;
    const auto actual = fileIdentity(path);
    return actual && actual->VolumeSerialNumber == expected->VolumeSerialNumber &&
        std::memcmp(actual->FileId.Identifier, expected->FileId.Identifier,
                    sizeof(expected->FileId.Identifier)) == 0;
}

ShellFileOperations::TransferResult performTransfer(const QList<TransferItem> &items, const QString &target,
                                                     Qt::DropAction action, TransferState &state)
{
    ShellFileOperations::TransferResult result;
    Apartment apartment;
    if (!apartment.valid()) {
        result.error = QStringLiteral("无法启动文件操作。");
        return result;
    }
    for (int i = 0; i < items.size(); ++i) {
        if (state.stopped.load()) {
            result.cancelled = true;
            return result;
        }
        state.itemProgress.store(101 * i);
        const auto &item = items.at(i);
        const QString finalPath = QDir(target).filePath(item.name);
        // Give the Shell a private destination. Publish by renaming on the same volume
        // so another program creating the final path cannot trigger a native overwrite.
        QTemporaryDir staging(QDir(target).filePath(QStringLiteral(".macdows-transfer-XXXXXX")));
        if (!staging.isValid()) {
            result.error = QStringLiteral("无法在目标文件夹中准备传输。");
            return result;
        }
        setStagingHidden(staging.path(), true);
        const QString incoming = staging.filePath(item.name);
        ComPtr<IFileOperation> operation;
        ComPtr<IShellItem> source, destination;
        HRESULT status = shellItem(item.path, source);
        if (SUCCEEDED(status)) status = shellItem(staging.path(), destination);
        auto sink = Microsoft::WRL::Make<TransferProgress>(&state, i);
        DWORD cookie = 0;
        bool advised = false;
        if (!sink) status = E_OUTOFMEMORY;
        if (SUCCEEDED(status))
            status = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation));
        if (SUCCEEDED(status))
            status = operation->SetOperationFlags(FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR |
                                                  FOFX_EARLYFAILURE | FOFX_NOCOPYHOOKS);
        if (SUCCEEDED(status)) {
            status = operation->Advise(sink.Get(), &cookie);
            advised = SUCCEEDED(status);
        }
        const auto nativeName = item.name.toStdWString();
        if (SUCCEEDED(status)) status = action == Qt::CopyAction
            ? operation->CopyItem(source.Get(), destination.Get(), nativeName.c_str(), nullptr)
            : operation->MoveItem(source.Get(), destination.Get(), nativeName.c_str(), nullptr);
        if (SUCCEEDED(status)) status = operation->PerformOperations();
        BOOL aborted = FALSE;
        if (advised) {
            if (SUCCEEDED(status)) status = operation->GetAnyOperationsAborted(&aborted);
            operation->Unadvise(cookie);
            if (SUCCEEDED(status)) status = sink->result;
        }

        bool ready = SUCCEEDED(status) && !aborted && !state.stopped.load() && pathExists(incoming);
        QString saved;
        std::unique_ptr<QTemporaryDir> previous;
        if (ready && pathExists(finalPath)) {
            if (!item.replace) {
                result.error = QStringLiteral("目标位置出现了同名项目。请重新开始操作。");
                ready = false;
            } else if (!isSameFile(item.existingId, finalPath)) {
                result.error = QStringLiteral("无法确认目标位置的同名项目。请重新开始操作。");
                ready = false;
            } else {
                previous = std::make_unique<QTemporaryDir>(
                    QDir(target).filePath(QStringLiteral(".macdows-replaced-XXXXXX")));
                if (previous->isValid()) {
                    setStagingHidden(previous->path(), true);
                    const QString backupPath = previous->filePath(item.name);
                    if (renameWithoutReplacing(finalPath, backupPath)) saved = backupPath;
                }
                ready = !saved.isEmpty();
                // The destination may have changed between opening it and renaming it.
                if (ready && !isSameFile(item.existingId, saved)) {
                    result.error = QStringLiteral("目标位置的同名项目已更改。请重新开始操作。");
                    ready = false;
                }
            }
        }
        const bool completed = ready && !state.stopped.load() && renameWithoutReplacing(incoming, finalPath);
        if (!saved.isEmpty()) {
            const bool recovered = completed ? QFile::moveToTrash(saved) : renameWithoutReplacing(saved, finalPath);
            if (!recovered) {
                previous->setAutoRemove(false);
                setStagingHidden(previous->path(), false);
                result.error += QStringLiteral("\n目标文件夹中原有的项目保存在：%1").arg(QDir::toNativeSeparators(saved));
                result.changed = true;
            }
        }
        if (!completed) {
            result.cancelled = state.stopped.load() || status == E_ABORT || status == HRESULT_FROM_WIN32(ERROR_CANCELLED);
            if (action == Qt::MoveAction && pathExists(incoming)) {
                // A cross-volume move can be interrupted after some entries have
                // reached the staging directory. Keep those entries recoverable.
                if (!renameWithoutReplacing(incoming, item.path)) {
                    staging.setAutoRemove(false);
                    setStagingHidden(staging.path(), false);
                    result.error += QStringLiteral("\n正在移动的项目保存在：%1").arg(QDir::toNativeSeparators(incoming));
                    result.changed = true;
                }
            }
            if (!result.cancelled && result.error.isEmpty())
                result.error = QStringLiteral("无法完成文件操作。请检查目标位置和文件权限。");
            result.error = result.error.trimmed();
            return result;
        }
        result.changed = true;
        result.publishedPaths.append(finalPath);
        state.itemProgress.store(101 * i + 100);
    }
    result.error = result.error.trimmed();
    result.completed = true;
    return result;
}

void attachDialog(MacDialog &dialog, WId owner)
{
    for (auto *window : QGuiApplication::topLevelWindows()) {
        if (!window->handle() || window->winId() != owner)
            continue;
        dialog.winId();
        dialog.windowHandle()->setTransientParent(window);
        break;
    }
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setDarkAppearance(ShellPreferences::instance()->dark());
}

enum class CollisionChoice { Stop, KeepBoth, Replace, Skip };

class TransferConflictView final : public QWidget {
public:
    TransferConflictView(QWidget *parent, const TransferItem &item, bool multiple, Qt::DropAction action)
        : QWidget(parent)
    {
        const bool folder = QFileInfo(item.path).isDir();
        auto *layout = new QVBoxLayout(this);
        auto *message = new QHBoxLayout;
        auto *icon = new QLabel(this);
        const int iconSize = style()->pixelMetric(QStyle::PM_LargeIconSize, nullptr, this);
        const QIcon itemIcon(folder ? QStringLiteral(":/icons/entity-folder.png")
                                    : QStringLiteral(":/icons/entity-file.png"));
        icon->setPixmap(itemIcon.pixmap(QSize(iconSize, iconSize), devicePixelRatioF()));
        message->addWidget(icon, 0, Qt::AlignTop);
        const QString actionText = action == Qt::CopyAction ? QStringLiteral("拷贝") : QStringLiteral("移动");
        auto *question = new QLabel(folder
            ? QStringLiteral("此位置已经存在名为“%1”的文件夹。要用正在%2的文件夹替换它吗？").arg(item.name, actionText)
            : QStringLiteral("此位置已经存在名为“%1”的文件。要用正在%2的文件替换它吗？").arg(item.name, actionText),
            this);
        question->setTextFormat(Qt::PlainText);
        question->setWordWrap(true);
        message->addWidget(question, 1);
        layout->addLayout(message);

        m_applyAll = new QCheckBox(QStringLiteral("全部应用"), this);
        m_applyAll->setObjectName(QStringLiteral("finderTransferApplyAll"));
        m_applyAll->setVisible(multiple);
        layout->addWidget(m_applyAll);

        auto *buttons = new QHBoxLayout;
        buttons->addStretch();
        m_keep = new QPushButton(this);
        m_keep->setObjectName(QStringLiteral("finderTransferKeepBoth"));
        m_stop = new QPushButton(QStringLiteral("停止"), this);
        m_stop->setObjectName(QStringLiteral("finderTransferStop"));
        m_replace = new QPushButton(QStringLiteral("替换"), this);
        m_replace->setObjectName(QStringLiteral("finderTransferReplace"));
        buttons->addWidget(m_keep);
        buttons->addWidget(m_stop);
        buttons->addWidget(m_replace);
        layout->addLayout(buttons);
        m_altDown = QGuiApplication::queryKeyboardModifiers().testFlag(Qt::AltModifier);
        updateKeepButton();
        qApp->installEventFilter(this);
    }

    CollisionChoice resolve(MacDialog &progress)
    {
        QEventLoop waiting;
        CollisionChoice result = CollisionChoice::Stop;
        bool resolved = false;
        auto choose = [&](CollisionChoice choice) {
            if (resolved)
                return;
            result = choice;
            resolved = true;
            waiting.quit();
        };
        connect(m_keep, &QPushButton::clicked, &waiting, [this, choose] {
            choose(m_altDown ? CollisionChoice::Skip : CollisionChoice::KeepBoth);
        });
        connect(m_replace, &QPushButton::clicked, &waiting, [choose] {
            choose(CollisionChoice::Replace);
        });
        connect(m_stop, &QPushButton::clicked, &progress, &QDialog::reject);
        connect(&progress, &QDialog::rejected, &waiting, [choose] { choose(CollisionChoice::Stop); });
        if (auto *owner = progress.windowHandle() ? progress.windowHandle()->transientParent() : nullptr) {
            connect(owner, &QWindow::visibleChanged, &waiting, [&progress](bool visible) {
                if (!visible) progress.reject();
            });
            connect(owner, &QObject::destroyed, &waiting, [&progress] { progress.reject(); });
        }
        show();
        progress.adjustSize();
        if (!progress.isVisible() && !resolved)
            progress.show();
        if (!resolved) {
            m_stop->setDefault(true);
            m_stop->setFocus();
        }
        if (!resolved)
            waiting.exec(QEventLoop::DialogExec);
        return result;
    }

    bool applyAll() const { return m_applyAll->isChecked(); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            const auto *key = static_cast<const QKeyEvent *>(event);
            if (key->key() == Qt::Key_Alt && !key->isAutoRepeat()) {
                m_altDown = event->type() == QEvent::KeyPress;
                updateKeepButton();
            }
        } else if ((event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate)
                   && watched == window()) {
            m_altDown = event->type() == QEvent::WindowActivate
                        && QGuiApplication::queryKeyboardModifiers().testFlag(Qt::AltModifier);
            updateKeepButton();
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    void updateKeepButton()
    {
        m_keep->setText(m_altDown ? QStringLiteral("跳过") : QStringLiteral("保留两者"));
    }

    QCheckBox *m_applyAll = nullptr;
    QPushButton *m_keep = nullptr;
    QPushButton *m_stop = nullptr;
    QPushButton *m_replace = nullptr;
    bool m_altDown = false;
};

QString availableConflictName(const TransferItem &item, const QDir &destination,
                              const QSet<QString> &reserved)
{
    const auto dot = QFileInfo(item.path).isDir() ? -1 : item.name.indexOf(QLatin1Char('.'), 1);
    const QString extension = dot < 0 ? QString{} : item.name.mid(dot);
    const QString base = item.name.chopped(extension.size());
    for (int number = 2; number <= 4096; ++number) {
        const QString candidate = base + QLatin1Char(' ') + QString::number(number) + extension;
        if (!reserved.contains(candidate.toCaseFolded()) && !pathExists(destination.filePath(candidate)))
            return candidate;
    }
    return {};
}

QImage bitmapImage(HBITMAP bitmap) {
    BITMAP info{};
    if (!bitmap || !GetObject(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0)
        return {};
    QImage result(info.bmWidth, info.bmHeight, QImage::Format_ARGB32);
    if (result.isNull()) return {};
    BITMAPINFO description{};
    description.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    description.bmiHeader.biWidth = info.bmWidth;
    description.bmiHeader.biHeight = -info.bmHeight;
    description.bmiHeader.biPlanes = 1;
    description.bmiHeader.biBitCount = 32;
    description.bmiHeader.biCompression = BI_RGB;
    HDC device = GetDC(nullptr);
    const bool read = device && GetDIBits(device, bitmap, 0, UINT(info.bmHeight), result.bits(),
                                         &description, DIB_RGB_COLORS);
    if (device) ReleaseDC(nullptr, device);
    if (!read) return {};
    bool alpha = false;
    for (int y = 0; y < result.height() && !alpha; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(result.constScanLine(y));
        for (int x = 0; x < result.width(); ++x) if (qAlpha(row[x])) { alpha = true; break; }
    }
    if (!alpha) {
        for (int y = 0; y < result.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(result.scanLine(y));
            for (int x = 0; x < result.width(); ++x) row[x] |= 0xff000000;
        }
    }
    // Shell bitmaps carrying alpha already contain premultiplied RGB values.
    return result.reinterpretAsFormat(QImage::Format_ARGB32_Premultiplied) ? result : QImage{};
}
}
ShellFileOperations::TransferResult ShellFileOperations::transfer(
    const QStringList& values, const QString& target, Qt::DropAction action, WId owner, Naming naming,
    const TransferObserver &observer) {
    TransferResult result;
    if ((action != Qt::CopyAction && action != Qt::MoveAction) || values.isEmpty()
        || values.size() > 4096 || !IsWindow(reinterpret_cast<HWND>(owner))) {
        result.error = QStringLiteral("无效的文件拖放请求。"); return result;
    }
    const QFileInfo destinationInfo(target);
    if (!destinationInfo.exists() || !destinationInfo.isDir()) {
        result.error = QStringLiteral("目标文件夹不可用。"); return result;
    }
    QStringList paths;
    for (const auto& value : values) {
        const QFileInfo info(value);
        if (value.contains(QChar::Null) || !info.exists()) {
            result.error = QStringLiteral("源项目已不存在。"); return result;
        }
        if (action == Qt::MoveAction && info.absolutePath().compare(
            destinationInfo.absoluteFilePath(), Qt::CaseInsensitive) == 0) {
            result.error = QStringLiteral("项目已位于目标文件夹。"); return result;
        }
        const QString source = QDir::cleanPath(info.absoluteFilePath());
        const QString destination = QDir::cleanPath(destinationInfo.absoluteFilePath());
        if (info.isDir() && (destination.compare(source, Qt::CaseInsensitive) == 0
            || destination.startsWith(source.endsWith('/')?source:source+'/', Qt::CaseInsensitive))) {
            result.error = QStringLiteral("不能将文件夹放入其自身。"); return result;
        }
        if (!paths.contains(source, Qt::CaseInsensitive)) paths.append(source);
    }
    const QDir destination(destinationInfo.absoluteFilePath());
    QList<TransferItem> items;
    QSet<QString> reserved;
    for (const auto &path : paths) {
        const auto name = destinationName(QFileInfo(path), destination, naming, reserved);
        if (name.isEmpty() || reserved.contains(name.toCaseFolded())) {
            result.error = QStringLiteral("传输中有多个同名项目，请分别操作。");
            return result;
        }
        const QFileInfo existing(destination.filePath(name));
        const bool collision = existing.exists() || existing.isSymLink();
        if (collision && naming == Naming::FinderDuplicate) {
            result.error = QStringLiteral("目标位置出现了同名项目。请重新开始操作。");
            return result;
        }
        reserved.insert(name.toCaseFolded());
        items.append({path, name, collision, collision ? fileIdentity(existing.absoluteFilePath()) : std::nullopt});
    }

    MacDialog progress;
    progress.setWindowTitle(action == Qt::CopyAction ? QStringLiteral("正在拷贝") : QStringLiteral("正在移动"));
    attachDialog(progress, owner);
    auto *bodyLayout = new QVBoxLayout(progress.body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    QList<TransferItem> planned;
    planned.reserve(items.size());
    auto pendingConflicts = std::count_if(items.cbegin(), items.cend(),
                                          [](const TransferItem &item) { return item.replace; });
    CollisionChoice applyToRemaining = CollisionChoice::Stop;
    for (auto &item : items) {
        if (item.replace) {
            CollisionChoice choice = applyToRemaining;
            if (choice == CollisionChoice::Stop) {
                TransferConflictView conflict(progress.body(), item, pendingConflicts > 1, action);
                progress.setObjectName(QStringLiteral("finderTransferConflict"));
                bodyLayout->addWidget(&conflict);
                choice = conflict.resolve(progress);
                if (choice == CollisionChoice::Stop || !IsWindow(reinterpret_cast<HWND>(owner))) {
                    result.cancelled = true;
                    return result;
                }
                if (conflict.applyAll())
                    applyToRemaining = choice;
            }
            --pendingConflicts;
            if (choice == CollisionChoice::Skip) {
                result.skippedPaths.append(item.path);
                continue;
            }
            if (choice == CollisionChoice::KeepBoth) {
                item.name = availableConflictName(item, destination, reserved);
                if (item.name.isEmpty()) {
                    result.error = QStringLiteral("无法为保留的项目生成可用名称。");
                    return result;
                }
                item.replace = false;
                reserved.insert(item.name.toCaseFolded());
            }
        }
        planned.append(item);
    }

    if (planned.isEmpty()) {
        result.completed = true;
        return result;
    }

    progress.setObjectName(QStringLiteral("finderTransferProgress"));
    const bool finderTransfer = observer || naming == Naming::FinderDuplicate;
    const bool resumedFromConflict = progress.isVisible();
    if (finderTransfer) {
        // Qt applies a new modality when the window is shown.
        if (resumedFromConflict)
            progress.hide();
        progress.setWindowModality(Qt::NonModal);
    }
    auto *transferView = new QWidget(progress.body());
    bodyLayout->addWidget(transferView);
    auto *layout = new QVBoxLayout(transferView);
    const QString targetName = destination.dirName().isEmpty()
        ? QDir::toNativeSeparators(destination.absolutePath()) : destination.dirName();
    const QString sourceName = planned.size() == 1 ? QStringLiteral("“%1”").arg(planned.first().name)
                                                   : QStringLiteral("%1 个项目").arg(planned.size());
    const auto message = action == Qt::CopyAction ? QStringLiteral("正在将%1拷贝到“%2”…")
                                                   : QStringLiteral("正在将%1移动到“%2”…");
    auto *label = new QLabel(message.arg(sourceName, targetName), transferView);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    layout->addWidget(label);

    auto *controls = new QHBoxLayout;
    auto *bar = new QProgressBar(transferView);
    bar->setRange(0, 100);
    bar->setValue(0);
    bar->setTextVisible(false);
    bar->setAccessibleName(progress.windowTitle());
    controls->addWidget(bar, 1);
    auto *stop = new QPushButton(QStringLiteral("停止"), transferView);
    stop->setObjectName(QStringLiteral("finderTransferProgressStop"));
    controls->addWidget(stop);
    layout->addLayout(controls);
    QObject::connect(stop, &QPushButton::clicked, &progress, &QDialog::reject);
    auto state = std::make_shared<TransferState>();
    FinderTransferWindow finderWindow{progress, *state};
    if (finderTransfer)
        finderTransferWindows.append(&finderWindow);
    const auto unregisterWindow = qScopeGuard([&] {
        if (finderTransfer)
            finderTransferWindows.removeOne(&finderWindow);
    });
    QObject::connect(&progress, &QDialog::rejected, &progress, [state] { state->stopped.store(true); });
    QFutureWatcher<TransferResult> watcher;
    QEventLoop waiting;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &waiting, &QEventLoop::quit);
    QTimer update;
    update.setInterval(qRound(ShellAppearance::number("finder.transfer.refreshMs")));
    QObject::connect(&update, &QTimer::timeout, &progress, [&] {
        if (!IsWindow(reinterpret_cast<HWND>(owner)))
            state->stopped.store(true);
        const int position = state->itemProgress.load();
        const int index = position / 101;
        const int percent = position % 101;
        bar->setValue((100 * index + percent) / int(planned.size()));
        if (observer && observer(planned.at(index).path, destination.filePath(planned.at(index).name), percent)) {
            state->stopped.store(true);
            stop->setEnabled(false);
        }
    });
    QTimer showDelay;
    showDelay.setSingleShot(true);
    QObject::connect(&showDelay, &QTimer::timeout, &progress, [&] {
        if (!watcher.isFinished() && !state->stopped.load() && !progress.isVisible())
            progress.show();
    });
    watcher.setFuture(QtConcurrent::run([planned, target = destination.absolutePath(), action, state] {
        return performTransfer(planned, target, action, *state);
    }));
    update.start();
    if (resumedFromConflict && !watcher.isFinished()) {
        progress.adjustSize();
        progress.show();
    } else if (!resumedFromConflict) {
        showDelay.start(qRound(ShellAppearance::number("finder.transfer.showDelayMs")));
    }
    if (!watcher.isFinished())
        waiting.exec(QEventLoop::DialogExec);
    auto completed = watcher.result();
    completed.skippedPaths = std::move(result.skippedPaths);
    return completed;
}

bool ShellFileOperations::hasFinderTransferWindow()
{
    return latestFinderTransferWindow() != nullptr;
}

bool ShellFileOperations::showFinderTransferWindow()
{
    auto *transfer = latestFinderTransferWindow();
    if (!transfer)
        return false;
    auto &dialog = transfer->dialog;
    if (dialog.isMinimized())
        dialog.showNormal();
    else
        dialog.show();
    dialog.raise();
    dialog.activateWindow();
    return true;
}

std::optional<qint64> ShellFileOperations::recycleBinCount() {
    SHQUERYRBINFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(SHQueryRecycleBinW(nullptr, &info)))
        return std::nullopt;
    return info.i64NumItems;
}

QImage ShellFileOperations::fileImage(const QString& path, int pixels, bool thumbnail) {
    if (pixels < 1 || pixels > 1024) return {};
    Apartment apartment;
    if (!apartment.valid()) return {};
    ComPtr<IShellItemImageFactory> factory;
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    if (FAILED(SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return {};
    HBITMAP bitmap = nullptr;
    HRESULT status = thumbnail ? factory->GetImage(SIZE{pixels, pixels},
        SIIGBF(SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK), &bitmap) : E_FAIL;
    if (FAILED(status)) status = factory->GetImage(SIZE{pixels, pixels}, SIIGBF(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK), &bitmap);
    QImage result = SUCCEEDED(status) ? bitmapImage(bitmap) : QImage{};
    if (bitmap) DeleteObject(bitmap);
    return result;
}

bool ShellFileOperations::validDropSources(const QMimeData* mime) {
    if (!mime||!mime->hasUrls()||mime->urls().isEmpty()||mime->urls().size()>4096) return false;
    for (const auto& url:mime->urls()) if (!url.isLocalFile()||url.toLocalFile().contains(QChar::Null)) return false;
    return true;
}
Qt::DropAction ShellFileOperations::preferredTransferAction(const QStringList& paths,const QString& destination) {
    if (paths.isEmpty()) return Qt::CopyAction;
    const QStorageInfo target(destination);
    if (!target.isValid()||!target.isReady()) return Qt::CopyAction;
    for (const auto& path:paths) {
        const QStorageInfo source(QFileInfo(path).absolutePath());
        if (!source.isValid()||!source.isReady()||source.rootPath().compare(target.rootPath(),Qt::CaseInsensitive)!=0) return Qt::CopyAction;
    }
    return Qt::MoveAction;
}
Qt::DropAction ShellFileOperations::dropAction(const QDropEvent* event,const QString& destination) {
    if (!event||!validDropSources(event->mimeData())||event->modifiers().testFlag(Qt::AltModifier)) return Qt::IgnoreAction;
    const bool explicitAction=event->modifiers().testFlag(Qt::ControlModifier)||event->modifiers().testFlag(Qt::ShiftModifier);
    QStringList paths; for (const auto& url:event->mimeData()->urls()) paths.append(url.toLocalFile());
    Qt::DropAction action=event->modifiers().testFlag(Qt::ControlModifier)?Qt::CopyAction
        :event->modifiers().testFlag(Qt::ShiftModifier)?Qt::MoveAction:preferredTransferAction(paths,destination);
    if (event->possibleActions().testFlag(action)) return action;
    if (!explicitAction) {
        if (event->possibleActions().testFlag(Qt::CopyAction)) return Qt::CopyAction;
        if (event->possibleActions().testFlag(Qt::MoveAction)) return Qt::MoveAction;
    }
    return Qt::IgnoreAction;
}
