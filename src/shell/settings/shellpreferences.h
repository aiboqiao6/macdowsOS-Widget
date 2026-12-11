#pragma once
#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariant>

struct ShellSetting {
    enum Kind { Toggle, Choice, Slider, Action, Text, Percent };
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
    enum class MenuAnimation { Fade, Scale, None };
    static constexpr auto menuAnimationKey = "shell/windows/menuAnimation";
    static constexpr auto editorScaleKey = "appearance/widgetEditorScale";
    static constexpr auto controlGalleryScaleKey = "shell/controls/galleryScale";
    static constexpr auto overviewScaleKey = "shell/overview/scale";
    static constexpr auto stageScaleKey = "shell/stage/scale";
    static constexpr auto settingsScaleKey = "appearance/settingsScale";
    static constexpr auto libraryScaleKey = "appearance/libraryScale";
    static constexpr auto menuBarScaleKey = "shell/bar/scale";
    static constexpr auto controlCenterScaleKey = "shell/controls/scale";
    static constexpr auto spotlightScaleKey = "shell/search/windowScale";
    static constexpr auto launchpadScaleKey = "shell/search/launchpadScale";
    static constexpr auto notificationCenterScaleKey = "shell/notifications/centerScale";
    static constexpr auto notificationBannerScaleKey = "shell/notifications/bannerScale";
    MenuAnimation menuAnimation() const;
    qreal scale(const QString &key) const;

    static ShellPreferences *instance();
    static const QList<ShellSetting> &schema();
    QVariant value(const QString &key, const QVariant &fallback = {}) const;
    bool setValue(const QString &key, const QVariant &value);
    void reload();
    QColor accent() const;
    bool dark() const;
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
