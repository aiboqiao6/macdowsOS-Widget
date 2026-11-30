#pragma once
#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariant>

struct ShellSetting {
    enum Kind { Toggle, Choice, Slider, Action, Text, FolderChoice };
    QString key, label, page, group;
    Kind kind = Toggle;
    QVariant initial;
    QStringList choices;
    int minimum = 0, maximum = 100;
    QString description;
};

class ShellPreferences final : public QObject {
    Q_OBJECT
  public:
    static ShellPreferences *instance();
    static const QList<ShellSetting> &schema();
    QVariant value(const QString &key, const QVariant &fallback = {}) const;
    bool setValue(const QString &key, const QVariant &value);
    void reload();
    QColor accent() const;
    bool dark() const;
    bool motion() const;
    void restoreGroup(const QString &prefix);
  signals:
    void changed(const QString &key);
    void reloaded();
    void saveFailed(const QString &reason);

  private:
    explicit ShellPreferences(QObject *parent);
    QHash<QString, QVariant> m_values;
    QFileSystemWatcher m_files;
    QTimer m_debounce;
};
