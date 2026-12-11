#include "macfiledialog.h"
#include "ui/settings/textcontrols.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

namespace {
class FinderModel final : public QFileSystemModel {
  public:
    using QFileSystemModel::QFileSystemModel;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < 4)
            return QStringList{QStringLiteral("名称"), QStringLiteral("大小"),
                               QStringLiteral("种类"), QStringLiteral("修改日期")}
                .at(section);
        return QFileSystemModel::headerData(section, orientation, role);
    }
};
bool validWindowsLeaf(const QString &name) {
    static const QRegularExpression invalid(QStringLiteral("[\\/<>:\"|?*\\x00-\\x1f]"));
    static const QRegularExpression reserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\..*)?$"),
        QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && name != "." && name != ".." && !name.endsWith('.') &&
           !name.endsWith(' ') && !name.contains(QChar(0x5c)) && !name.contains(invalid) &&
           !reserved.match(name).hasMatch();
}
class FinderIcons final : public QFileIconProvider {
  public:
    FinderIcons() {
        QPixmap page(32, 32);
        page.fill(Qt::transparent);
        QPainter p(&page);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#a6b4c5"), 1));
        p.setBrush(QColor("#f2f6fb"));
        p.drawRoundedRect(QRectF(6, 2, 21, 28), 3, 3);
        p.setPen(QPen(QColor("#a3bad5"), 2));
        for (int y : {12, 17, 22})
            p.drawLine(11, y, 22, y);
        document = QIcon(page);
    }
    QIcon icon(const QFileInfo &info) const override {
        return info.isDir()
                   ? QIcon(info.isRoot() ? ":/desktop/computer.png" : ":/desktop/folder.png")
                   : document;
    }
    QIcon icon(IconType type) const override {
        return type == Folder                      ? QIcon(":/desktop/folder.png")
               : type == Drive || type == Computer ? QIcon(":/desktop/computer.png")
                                                   : document;
    }

  private:
    QIcon document;
};
} // namespace

MacFileDialog::MacFileDialog(QWidget *parent, const QString &title, Mode mode,
                             const QString &initial, const QString &filter)
    : MacDialog(parent), m_mode(mode), m_icons(std::make_unique<FinderIcons>()) {
    setObjectName(QStringLiteral("macFileDialog"));
    setWindowTitle(title);
    setResizable(true);
    setWindowModality(parent ? Qt::WindowModal : Qt::ApplicationModal);
    setMinimumSize(640, 440);
    resize(820, 550);
    auto *root = new QVBoxLayout(body());
    root->setContentsMargins(16, 14, 16, 17);
    root->setSpacing(12);
    auto *navigation = new QHBoxLayout;
    m_back = new QPushButton(QStringLiteral("‹"), body());
    m_back->setAccessibleName(QStringLiteral("后退"));
    m_back->setObjectName("macFileBack");
    m_forward = new QPushButton(QStringLiteral("›"), body());
    m_forward->setAccessibleName(QStringLiteral("前进"));
    m_forward->setObjectName("macFileForward");
    auto *up = new QPushButton(QStringLiteral("↑"), body());
    up->setAccessibleName(QStringLiteral("上级文件夹"));
    for (auto *control : {m_back, m_forward, up}) {
        control->setAutoDefault(false);
        control->setFixedWidth(34);
        navigation->addWidget(control);
    }
    m_location = new AppText::LineEdit(body());
    m_location->setObjectName("macFileLocation");
    m_location->setAccessibleName(QStringLiteral("文件夹位置"));
    navigation->addWidget(m_location, 1);
    m_search = new AppText::LineEdit(body());
    m_search->setObjectName("macFileSearch");
    m_search->setPlaceholderText(QStringLiteral("筛选此文件夹"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(180);
    navigation->addWidget(m_search);
    root->addLayout(navigation);
    auto *content = new QHBoxLayout;
    auto *sidebar = new QListWidget(body());
    sidebar->setObjectName("macPickerSidebar");
    sidebar->setFixedWidth(150);
    sidebar->setIconSize(QSize(24, 24));
    const auto place = [sidebar](const QString &name, const QString &path, const QString &icon) {
        if (path.isEmpty() || !QFileInfo(path).isDir())
            return;
        auto *item = new QListWidgetItem(QIcon(icon), name, sidebar);
        item->setData(Qt::UserRole, path);
        item->setSizeHint(QSize(130, 37));
    };
    place(QStringLiteral("个人文件夹"), QDir::homePath(), ":/desktop/finder.png");
    place(QStringLiteral("桌面"), QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
          ":/desktop/computer.png");
    place(QStringLiteral("文稿"),
          QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
          ":/desktop/folder.png");
    place(QStringLiteral("下载"),
          QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
          ":/desktop/downloads.png");
    for (const auto &drive : QDir::drives())
        place(drive.absoluteFilePath(), drive.absoluteFilePath(), ":/desktop/computer.png");
    content->addWidget(sidebar);
    m_model = new FinderModel(this);
    m_model->setIconProvider(m_icons.get());
    m_model->setReadOnly(true);
    const QDir::Filters entries = mode == Directory ? QDir::Filters(QDir::Dirs) : QDir::AllDirs | QDir::Files;
    const auto filters = entries | QDir::NoDotAndDotDot;
    m_model->setFilter(filters);
    m_model->setNameFilterDisables(false);
    m_files = new QTreeView(body());
    m_files->setObjectName("macFileList");
    m_files->setModel(m_model);
    m_files->setRootIsDecorated(false);
    m_files->setItemsExpandable(false);
    m_files->setIndentation(0);
    m_files->setAlternatingRowColors(false);
    m_files->setSelectionMode(QAbstractItemView::SingleSelection);
    m_files->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_files->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_files->setUniformRowHeights(true);
    m_files->setSortingEnabled(true);
    m_files->sortByColumn(0, Qt::AscendingOrder);
    m_files->header()->setSectionsMovable(false);
    m_files->header()->setStretchLastSection(false);
    m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 4; ++i)
        m_files->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    m_files->setColumnHidden(2, true);
    content->addWidget(m_files, 1);
    root->addLayout(content, 1);
    if (mode != Directory) {
        auto *nameRow = new QHBoxLayout;
        nameRow->addWidget(new AppText::Label(
            mode == Save ? QStringLiteral("存储为") : QStringLiteral("文件名"), body()));
        m_name = new AppText::LineEdit(body());
        m_name->setObjectName("macFileName");
        m_name->setAccessibleName(QStringLiteral("文件名"));
        nameRow->addWidget(m_name, 1);
        m_filter = new MacComboBox(body());
        m_filter->setObjectName("macFileType");
        m_filter->addItems(filter.isEmpty() ? QStringList{QStringLiteral("所有文件 (*)")}
                                            : filter.split(QStringLiteral(";;"), Qt::SkipEmptyParts));
        nameRow->addWidget(m_filter);
        root->addLayout(nameRow);
    }
    m_status = new AppText::Label(body());
    m_status->setObjectName("macFileStatus");
    m_status->setProperty("secondary", true);
    m_status->setWordWrap(true);
    root->addWidget(m_status);
    auto *footer = new QHBoxLayout;
    auto *folder = new QPushButton(QStringLiteral("新建文件夹"), body());
    folder->setAutoDefault(false);
    folder->setObjectName("macFileNewFolder");
    footer->addWidget(folder);
    auto *hidden = new QCheckBox(mode == Directory ? QStringLiteral("隐藏项目") : QStringLiteral("隐藏文件"), body());
    hidden->setObjectName("macFileHidden");
    footer->addWidget(hidden);
    footer->addStretch();
    auto *cancel = new QPushButton(QStringLiteral("取消"), body());
    cancel->setAutoDefault(false);
    footer->addWidget(cancel);
    const auto buttonTitle = mode == Directory ? QStringLiteral("选取")
        : mode == Save ? QStringLiteral("存储") : QStringLiteral("打开");
    auto *choose = new QPushButton(buttonTitle, body());
    choose->setObjectName("macFileChoose");
    choose->setProperty("primary", true);
    choose->setDefault(true);
    footer->addWidget(choose);
    root->addLayout(footer);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(choose, &QPushButton::clicked, this, &MacFileDialog::accept);
    connect(folder, &QPushButton::clicked, this, &MacFileDialog::newFolder);
    m_location->installEventFilter(this);
    if (m_name)
        m_name->installEventFilter(this);
    connect(sidebar, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { navigate(item->data(Qt::UserRole).toString()); });
    connect(m_back, &QPushButton::clicked, this, [this] {
        if (m_historyIndex <= 0)
            return;
        navigate(m_history[--m_historyIndex], false);
    });
    connect(m_forward, &QPushButton::clicked, this, [this] {
        if (m_historyIndex + 1 >= m_history.size())
            return;
        navigate(m_history[++m_historyIndex], false);
    });
    connect(up, &QPushButton::clicked, this,
            [this] { navigate(QDir(m_directory).absoluteFilePath("..")); });
    connect(m_search, &QLineEdit::textChanged, this, [this] { updateFilter(); });
    if (m_filter)
        connect(m_filter, &QComboBox::currentIndexChanged, this, [this] { updateFilter(); });
    connect(hidden, &QCheckBox::toggled, this, [this, filters](bool show) {
        m_model->setFilter(filters | (show ? QDir::Hidden | QDir::System : QDir::Filters()));
    });
    if (m_name)
        connect(m_files->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
                [this](const QModelIndex &index) {
                    if (!m_model->isDir(index))
                        m_name->setText(m_model->fileName(index));
                });
    connect(m_files, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (m_model->isDir(index))
            navigate(m_model->filePath(index));
        else if (m_name) {
            m_name->setText(m_model->fileName(index));
            accept();
        }
    });
    const auto shortcut = [this](const QKeySequence &key, auto callback) {
        auto *action = new QShortcut(key, this);
        connect(action, &QShortcut::activated, this, callback);
    };
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_L), [this] {
        m_location->setFocus();
        m_location->selectAll();
    });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Left), [this] { m_back->click(); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Right), [this] { m_forward->click(); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Up), [up] { up->click(); });
    const QFileInfo info(initial);
    const bool directory = !initial.isEmpty() && info.isDir();
    const QString initialDirectory =
        initial.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
        : directory       ? info.absoluteFilePath()
                          : info.absolutePath();
    navigate(QFileInfo(initialDirectory).isDir() ? initialDirectory : QDir::homePath());
    if (m_name && !initial.isEmpty() && !directory)
        m_name->setText(info.fileName());
    updateFilter();
    if (mode == Save) {
        m_name->setFocus();
        m_name->selectAll();
    } else
        m_files->setFocus();
}

MacFileDialog::~MacFileDialog() {
    // QFileSystemModel may still be draining its worker; release it before its icon provider.
    delete m_files;
    delete m_model;
}
void MacFileDialog::showError(const QString &error) { m_status->setText(error); }
void MacFileDialog::navigate(const QString &requested, bool remember) {
    const QString path =
        QDir::cleanPath(QFileInfo(QDir::fromNativeSeparators(requested)).absoluteFilePath());
    const QFileInfo info(path);
    if (!info.isDir() || !info.isReadable()) {
        showError(QStringLiteral("无法打开此文件夹，请检查路径或访问权限。"));
        m_location->setText(QDir::toNativeSeparators(m_directory));
        updateHistory();
        return;
    }
    m_directory = path;
    m_location->setText(QDir::toNativeSeparators(path));
    m_files->setRootIndex(m_model->setRootPath(path));
    m_files->clearSelection();
    if (m_mode == Open)
        m_name->clear();
    m_status->clear();
    if (remember && (m_historyIndex < 0 || m_history.value(m_historyIndex) != path)) {
        m_history = m_history.mid(0, m_historyIndex + 1);
        m_history.append(path);
        m_historyIndex = m_history.size() - 1;
    }
    updateHistory();
}
void MacFileDialog::updateHistory() {
    m_back->setEnabled(m_historyIndex > 0);
    m_forward->setEnabled(m_historyIndex + 1 < m_history.size());
}
void MacFileDialog::updateFilter() {
    const QString text = m_filter ? m_filter->currentText() : QString();
    const int left = text.lastIndexOf('('), right = text.lastIndexOf(')');
    QStringList patterns =
        (left >= 0 && right > left ? text.mid(left + 1, right - left - 1) : QStringLiteral("*"))
            .split(QRegularExpression(QStringLiteral("[;\\s]+")), Qt::SkipEmptyParts);
    m_defaultSuffix.clear();
    for (const auto &pattern : patterns)
        if (pattern.startsWith("*.") && !pattern.mid(2).contains(QRegularExpression("[*?]"))) {
            m_defaultSuffix = pattern.mid(2);
            break;
        }
    const QString search = m_search->text().trimmed();
    // Both the extension and folder-local search are handled by the asynchronous model.
    if (!search.isEmpty()) {
        const QString safe = QString(search).replace('*', "").replace('?', "");
        for (auto &pattern : patterns)
            pattern = pattern == "*" || pattern == "*.*" ? "*" + safe + "*" : "*" + safe + pattern;
    }
    m_model->setNameFilters(patterns);
}
bool MacFileDialog::eventFilter(QObject *object, QEvent *event) {
    if ((object == m_location || object == m_name) && event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            if (object == m_location)
                navigate(m_location->text());
            else
                accept();
            return true;
        }
    }
    return MacDialog::eventFilter(object, event);
}
void MacFileDialog::accept() {
    if (m_mode == Directory) {
        const auto selected = m_files->selectionModel()->selectedRows();
        const QString path = selected.isEmpty() ? m_directory : m_model->filePath(selected.first());
        const QFileInfo info(path);
        if (!info.isDir() || !info.isReadable()) {
            showError(QStringLiteral("无法打开此文件夹，请检查路径或访问权限。"));
            return;
        }
        m_selected = info.absoluteFilePath();
        QDialog::accept();
        return;
    }

    const QString name = m_name->text().trimmed();
    if (name.isEmpty()) {
        showError(QStringLiteral("请选择或输入一个文件名。"));
        return;
    }
    QString path =
        QDir::cleanPath(QFileInfo(QDir(m_directory).absoluteFilePath(name)).absoluteFilePath());
    QFileInfo info(path);
    if (info.isDir()) {
        navigate(path);
        return;
    }
    if (m_mode == Open) {
        if (!info.isFile() || !info.isReadable()) {
            showError(QStringLiteral("无法读取所选文件，请检查名称或访问权限。"));
            return;
        }
    } else {
        if (info.suffix().isEmpty() && !m_defaultSuffix.isEmpty()) {
            path += "." + m_defaultSuffix;
            info.setFile(path);
        }
        if (!validWindowsLeaf(info.fileName())) {
            showError(QStringLiteral("文件名包含无效字符。"));
            return;
        }
        if (!QFileInfo(info.absolutePath()).isDir()) {
            showError(QStringLiteral("目标文件夹不存在。"));
            return;
        }
        if (info.exists() &&
            !MacMessageDialog::confirm(
                this, QStringLiteral("替换现有文件？"),
                QStringLiteral("“%1”已经存在，替换将覆盖它的内容。").arg(info.fileName()),
                QStringLiteral("替换"), true))
            return;
    }
    m_selected = path;
    QDialog::accept();
}
void MacFileDialog::newFolder() {
    MacDialog dialog(this);
    dialog.setObjectName("macNewFolderDialog");
    dialog.setWindowTitle(QStringLiteral("新建文件夹"));
    auto *layout = new QVBoxLayout(dialog.body());
    layout->setContentsMargins(24, 22, 24, 22);
    auto *name = new AppText::LineEdit(QStringLiteral("未命名文件夹"), dialog.body());
    name->setObjectName("macFolderName");
    name->selectAll();
    layout->addWidget(name);
    auto *error = new AppText::Label(dialog.body());
    error->setWordWrap(true);
    error->setProperty("secondary", true);
    layout->addWidget(error);
    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, dialog.body());
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("创建"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&, name, error] {
        const QString leaf = name->text().trimmed();
        if (!validWindowsLeaf(leaf)) {
            error->setText(QStringLiteral("请输入有效的文件夹名称。"));
            return;
        }
        if (!QDir(m_directory).mkdir(leaf)) {
            error->setText(QStringLiteral("无法创建，文件夹可能已存在或没有写入权限。"));
            return;
        }
        dialog.accept();
        navigate(QDir(m_directory).absoluteFilePath(leaf));
    });
    dialog.resize(390, dialog.sizeHint().height());
    dialog.exec();
}
QString MacFileDialog::getOpenFileName(QWidget *parent, const QString &title,
                                       const QString &initial, const QString &filter) {
    MacFileDialog dialog(parent, title, Open, initial, filter);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFile() : QString();
}
QString MacFileDialog::getSaveFileName(QWidget *parent, const QString &title,
                                       const QString &initial, const QString &filter) {
    MacFileDialog dialog(parent, title, Save, initial, filter);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFile() : QString();
}
