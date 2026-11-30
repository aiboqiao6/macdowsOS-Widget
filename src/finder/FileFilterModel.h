#pragma once

#include <QSortFilterProxyModel>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <memory>

class QStandardItemModel;
struct FinderSearchState;

// Preserve the directory model's roles for filtering and background search.
class FileFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int searchKind READ searchKind WRITE setSearchKind NOTIFY searchKindChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(int grouping READ grouping WRITE setGrouping NOTIFY groupingChanged)
    Q_PROPERTY(quint64 groupingRevision READ groupingRevision NOTIFY groupsChanged)
    Q_PROPERTY(bool computer READ computer WRITE setComputer NOTIFY computerChanged)
    Q_PROPERTY(bool recent READ recent WRITE setRecent NOTIFY recentChanged)
    Q_PROPERTY(bool searchComputer READ searchComputer WRITE setSearchComputer NOTIFY searchComputerChanged)
    Q_PROPERTY(bool recursiveSearch READ recursiveSearch WRITE setRecursiveSearch NOTIFY recursiveSearchChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchStateChanged)
    Q_PROPERTY(bool searchIncomplete READ searchIncomplete NOTIFY searchStateChanged)
    Q_PROPERTY(QString searchMessage READ searchMessage NOTIFY searchStateChanged)
public:
    explicit FileFilterModel(QObject *parent = nullptr);
    ~FileFilterModel() override;
    void setSourceModel(QAbstractItemModel *model) override;
    int count() const { return rowCount(); }
    static bool validSearchKind(int kind) { return kind >= -1 && kind <= 7; }
    int searchKind() const { return m_searchKind; }
    void setSearchKind(int kind);
    QString searchText() const { return m_searchText; }
    void setSearchText(const QString &text);
    QHash<int, QByteArray> roleNames() const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    int grouping() const { return m_grouping; }
    void setGrouping(int grouping);
    quint64 groupingRevision() const { return m_groupingRevision; }
    Q_INVOKABLE QVariantList groupGridRows(int columns) const;
    bool computer() const { return m_computer; }
    void setComputer(bool computer);
    bool recent() const { return m_recent; }
    void setRecent(bool recent);
    bool searchComputer() const { return m_searchComputer; }
    void setSearchComputer(bool computer);
    bool recursiveSearch() const { return m_recursiveSearch; }
    void setRecursiveSearch(bool recursive);
    bool searching() const { return m_searching; }
    bool searchIncomplete() const { return m_incomplete; }
    QString searchMessage() const { return m_message; }
    Q_INVOKABLE QVariant get(int row, const QString &role) const;
    Q_INVOKABLE bool isFolder(int row) const;
    Q_INVOKABLE void refresh();
signals:
    void countChanged();
    void searchTextChanged();
    void searchKindChanged();
    void recentChanged();
    void computerChanged();
    void groupingChanged();
    void groupsChanged();
    void searchComputerChanged();
    void recursiveSearchChanged();
    void searchStateChanged();
protected:
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;
private slots:
    void scheduleSearch();
    void applySearchSort();
private:
    QPair<int, QString> groupFor(const QModelIndex &source) const;
    void scheduleCalendarRefresh();
    bool requiresBackgroundSearch() const;
    void startSearch();
    void cancelSearch();
    void resumeAfterReset();
    QPointer<QAbstractItemModel> m_directoryModel;
    QStandardItemModel *m_results;
    QTimer m_debounce;
    QTimer m_calendar;
    int m_grouping = 0;
    quint64 m_groupingRevision = 0;
    static constexpr int GroupRole = Qt::UserRole + 4096;
    static constexpr int OpenedRole = GroupRole + 1;
    std::shared_ptr<FinderSearchState> m_search;
    QString m_searchText;
    int m_searchKind = -1;
    QString m_message;
    bool m_directoryResetting = false;
    bool m_searchDeferred = false;
    bool m_proxyResetting = false;
    bool m_sortDeferred = false;
    bool m_computer = false;
    bool m_recent = false;
    bool m_searchComputer = false;
    bool m_recursiveSearch = true;
    bool m_searching = false;
    bool m_incomplete = false;
};
