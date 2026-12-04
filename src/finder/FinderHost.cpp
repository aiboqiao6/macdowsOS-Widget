#include "FinderHost.h"
#include "WindowManager.h"
#include "WindowsIntegration.h"
#include "FileIconProvider.h"
#include "FileLocations.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QScreen>
#include <QApplication>
#include <QStyleHints>
#include "shell/shellappearance.h"
#include "shell/shellfileoperations.h"
#include "shell/shellpreferences.h"
#include "ui/liquidglassmenu.h"
#include "ui/macdialog.h"
#include <QAction>
#include <QFutureWatcher>
#include <QProgressBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <qt_windows.h>
#include <shellapi.h>

FinderHost::FinderHost(QObject *parent) : QObject(parent),
    m_engine(new QQmlApplicationEngine(this)), m_windows(new WindowManager(m_engine, this)) {
    m_engine->rootContext()->setContextProperty(QStringLiteral("FinderAppearance"), this);
    connect(ShellPreferences::instance(), &ShellPreferences::changed, this, [this](const QString &) { emit appearanceChanged(); });
    connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] { emit appearanceChanged(); });
    m_engine->rootContext()->setContextProperty(QStringLiteral("WindowManager"), m_windows);
    m_engine->rootContext()->setContextProperty(QStringLiteral("WindowsIntegration"), WindowsIntegration::instance());
    m_engine->addImageProvider(QStringLiteral("file-icons"), new FileIconProvider);
    m_engine->addImageProvider(QStringLiteral("finder-glyphs"), new FinderGlyphProvider);
}
FinderHost::~FinderHost() {
    delete m_menu;
    // Windows and their native glass surfaces must go away before QML's engine.
    delete m_windows;
    delete m_engine;
}
bool FinderHost::open(const QString &path, bool reuse) {
    return reuse && path.isEmpty() && m_windows->activateExisting() ? true : m_windows->openWindow(path);
}

void FinderHost::search(const QString &query, bool inCloud)
{
    const QString folder = inCloud ? FileLocations::iCloudDriveFolder() : QString{};
    if ((inCloud && folder.isEmpty()) || !m_windows->search(query, folder))
        showOperationError(nullptr, inCloud ? tr("无法搜索 iCloud 云盘。") : tr("无法在访达中搜索。"));
}

void FinderHost::revealFile(const QString &path)
{
    if (!m_windows->revealFile(path))
        showOperationError(nullptr, tr("无法在访达中显示“%1”。").arg(path));
}

ExplorerWindowActivation FinderHost::prepareExplorerWindow(const ExplorerWindowState &state) {
    return m_windows->prepareExplorerWindow(state);
}

QRect FinderHost::availableScreenArea(QQuickWindow *owner) const {
    auto *screen = owner ? owner->screen() : QGuiApplication::primaryScreen();
    return screen ? screen->availableGeometry() : QRect{};
}

bool FinderHost::dark() const { return ShellPreferences::instance()->dark(); }
double FinderHost::metric(const QString &key) const { return ShellAppearance::number(key.toUtf8().constData()); }
QColor FinderHost::color(const QString &key) const { return ShellAppearance::color(key.toUtf8().constData(), dark()); }


QVariantMap FinderHost::palette() const {
    QVariantMap result;
    const auto suffix = dark() ? QStringLiteral(".dark") : QStringLiteral(".light");
    const auto &values = ShellAppearance::values();
    for (auto it = values.begin(); it != values.end(); ++it)
        if (it.key().endsWith(suffix)) result.insert(it.key().chopped(suffix.size()), QColor(it.value().toString()));
    return result;
}

void FinderHost::prepareOperationWindow(MacDialog *dialog, QWindow *owner)
{
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setDarkAppearance(dark());
    connect(this, &QObject::destroyed, dialog, &QDialog::reject);
    if (!owner)
        return;

    dialog->setWindowModality(Qt::WindowModal);
    dialog->winId();
    dialog->windowHandle()->setTransientParent(owner);
    dialog->windowHandle()->setScreen(owner->screen());
    dialog->move(owner->geometry().center() - dialog->rect().center());
    connect(owner, &QObject::destroyed, dialog, &QDialog::reject);
    connect(owner, &QWindow::visibleChanged, dialog, [dialog](bool visible) {
        if (!visible)
            dialog->reject();
    });
}

void FinderHost::showOperationError(QWindow *owner, const QString &message)
{
    if ((owner && !owner->isVisible()) || message.isEmpty())
        return;

    auto *dialog = new MacMessageDialog(nullptr, tr("文件操作"), message, tr("好"), false, {},
                                        MacMessageDialog::Symbol::Application,
                                        MacMessageDialog::Buttons::Acknowledge);
    prepareOperationWindow(dialog, owner);
    dialog->show();
}

bool FinderHost::preferFolderTabs() const
{
    return ShellPreferences::instance()->value(QStringLiteral("finder/preferFolderTabs"), true).toBool();
}

bool FinderHost::canEmptyTrash() const
{
    return !m_emptyTrashPending && ShellFileOperations::recycleBinCount().value_or(0) > 0;
}

void FinderHost::emptyTrash(QWindow *owner, bool skipConfirmation)
{
    if (m_emptyTrashPending || (owner && !owner->isVisible()))
        return;
    const auto count = ShellFileOperations::recycleBinCount();
    if (!count) {
        showOperationError(owner, tr("无法读取废纸篓。"));
        return;
    }
    if (*count == 0)
        return;

    m_emptyTrashPending = true;
    const QPointer<QWindow> origin(owner);
    const bool hasOrigin = owner != nullptr;
    auto start = [this, origin, hasOrigin] {
        auto *progress = new MacDialog;
        progress->setObjectName(QStringLiteral("finderEmptyTrashProgress"));
        progress->setWindowTitle(tr("正在清倒废纸篓…"));
        auto *layout = new QVBoxLayout(progress->body());
        auto *bar = new QProgressBar(progress->body());
        bar->setRange(0, 0);
        bar->setTextVisible(false);
        bar->setAccessibleName(progress->windowTitle());
        layout->addWidget(bar);
        progress->adjustSize();
        prepareOperationWindow(progress, origin);
        progress->setWindowModality(Qt::NonModal);
        const QPointer<MacDialog> progressWindow(progress);

        auto *watcher = new QFutureWatcher<HRESULT>(this);
        connect(watcher, &QFutureWatcher<HRESULT>::finished, this, [this, origin, hasOrigin, watcher, progressWindow] {
            if (progressWindow)
                progressWindow->close();
            const HRESULT result = watcher->result();
            watcher->deleteLater();
            m_emptyTrashPending = false;
            emit trashChanged();
            if (FAILED(result) && (!hasOrigin || (origin && origin->isVisible())))
                showOperationError(origin, tr("无法清倒废纸篓中的部分或全部项目。"));
        });
        watcher->setFuture(QtConcurrent::run([] {
            const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            if (FAILED(apartment))
                return apartment;
            const HRESULT result = SHEmptyRecycleBinW(nullptr, nullptr,
                SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
            CoUninitialize();
            return result;
        }));
        const int delay = qRound(metric(QStringLiteral("finder.transfer.showDelayMs")));
        QTimer::singleShot(delay, progress, [progress, state = QPointer<QFutureWatcher<HRESULT>>(watcher)] {
            if (state && !state->isFinished())
                progress->show();
        });
    };

    if (skipConfirmation) {
        start();
        return;
    }

    auto *dialog = new MacMessageDialog(nullptr, tr("确定要永久抹掉废纸篓中的项目吗？"),
                                        tr("此操作无法撤销。"), tr("清倒废纸篓"), true, {},
                                        MacMessageDialog::Symbol::Trash);
    prepareOperationWindow(dialog, owner);
    connect(dialog, &QDialog::finished, this, [this, origin, hasOrigin, start](int choice) {
        if (choice != QDialog::Accepted || (hasOrigin && (!origin || !origin->isVisible()))) {
            m_emptyTrashPending = false;
            return;
        }
        start();
    }, Qt::SingleShotConnection);
    dialog->show();
}

void FinderHost::resolveRecentFolder(const QString &path, QObject *receiver, int revision)
{
    if (!receiver)
        return;

    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this,
            [watcher, receiver = QPointer<QObject>(receiver), revision] {
        const QString target = watcher->result();
        watcher->deleteLater();
        if (receiver)
            QMetaObject::invokeMethod(receiver, "acceptRecentFolder", Q_ARG(QVariant, QVariant(revision)),
                                      Q_ARG(QVariant, QVariant(target)));
    });
    watcher->setFuture(QtConcurrent::run([path] { return FileLocations::normalizeFolder(path); }));
}

void FinderHost::openMenu(QQuickItem *anchor, const QVariantList &entries, QObject *receiver) {
    auto *owner = anchor ? anchor->window() : nullptr;
    if (!receiver || !owner || !owner->isVisible() || entries.isEmpty()
        || QApplication::activePopupWidget())
        return;

    auto font = QApplication::font();
    font.setPixelSize(qMax(1, qRound(metric(QStringLiteral("finder.menuFont")))));
    if (!m_menu)
        m_menu = new LiquidGlassMenu(font);
    m_menu->clear();
    m_menu->setFont(font);
    m_menu->setHostWindow(owner);
    m_menu->setMinimumWidth(qRound(metric(QStringLiteral("finder.menuWidth"))));
    const QPointer<QObject> recipient(receiver);
    const QPointer<QQuickItem> origin(anchor);
    for (qsizetype i = 0; i < entries.size(); ++i) {
        const auto entry = entries.at(i).toMap();
        if (!entry.value(QStringLiteral("visible"), true).toBool())
            continue;
        if (entry.value(QStringLiteral("separator")).toBool()) {
            m_menu->addSeparator();
            continue;
        }
        auto *action = m_menu->addAction(entry.value(QStringLiteral("text")).toString());
        action->setEnabled(entry.value(QStringLiteral("enabled")).toBool());
        action->setCheckable(entry.value(QStringLiteral("checkable")).toBool());
        action->setChecked(entry.value(QStringLiteral("checked")).toBool());
        action->setData(int(i));
        connect(action, &QAction::triggered, receiver, [recipient, origin, i] {
            // Defer QML until the popup closes; never nest QML in QMenu::exec.
            if (!recipient)
                return;
            QTimer::singleShot(0, recipient, [recipient, origin, i] {
                if (recipient && origin && origin->window() && origin->window()->isVisible())
                    QMetaObject::invokeMethod(recipient, "activate", Q_ARG(QVariant, int(i)));
            });
        });
    }

    const auto offset = metric(QStringLiteral("finder.menuAnchorGap"));
    const auto position = anchor->mapToGlobal(QPointF(0, anchor->height() + offset)).toPoint();
    const QRect toggleAnchor(anchor->mapToGlobal(QPointF()).toPoint(), anchor->size().toSize());
    m_menu->popup(position, toggleAnchor);
}
