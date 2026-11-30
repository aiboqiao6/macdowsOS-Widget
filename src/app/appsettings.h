#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QVariant>
#include <QHash>

// 偏好设置与组件布局共存于 widgets.json；同步时只合并修改过的键，避免相互覆盖。
class AppSettings final
{
public:
    AppSettings()
    {
        bool fileExists = false;
        m_root = readSnapshot(m_path, fileExists);
        if (!fileExists)
            return; // A read cannot create the first-run marker.

        const QJsonObject saved = m_root.value(QStringLiteral("settings")).toObject();
        const QJsonObject appearance = saved.value(QStringLiteral("appearance")).toObject();
        m_removeLegacyMaterial = appearance.contains(QStringLiteral("systemBlur"))
            || appearance.contains(QStringLiteral("blurStrength"))
            || appearance.contains(QStringLiteral("opacity"));
        m_removeLegacyBackend = saved.value(QStringLiteral("performance"))
                                    .toObject().contains(QStringLiteral("renderBackend"));
        QSettings legacy;
        for (auto it = defaults().cbegin(); it != defaults().cend(); ++it) {
            if (hasKey(saved, it.key()))
                continue;
            QVariant migrated = legacy.contains(it.key()) ? legacy.value(it.key()) : it.value();
            if (it.key() == QStringLiteral("appearance/scale")
                && !legacy.contains(it.key()) && m_root.contains(QStringLiteral("scale")))
                migrated = m_root.value(QStringLiteral("scale")).toDouble(1.0);
#ifdef Q_OS_WIN
            if (it.key() == QStringLiteral("startup/enabled")) {
                QSettings runKey(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                                 QSettings::NativeFormat);
                migrated = runKey.contains(QStringLiteral("macdowsOS Desktop"))
                           || runKey.contains(QStringLiteral("macdowsOS Widget"))
                           || runKey.contains(QStringLiteral("macdowsOSBattery"));
            }
#endif
            m_migrations.insert(it.key(), migrated);
        }
    }

    ~AppSettings()
    {
        if (hasLocalChanges())
            sync();
    }
    AppSettings(const AppSettings&) = delete;
    AppSettings& operator=(const AppSettings&) = delete;

    static QString filePath()
    {
        return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
            .filePath(QStringLiteral("widgets.json"));
    }

    QVariant value(const QString& key, const QVariant& fallback = {}) const
    {
        if (isRetiredMaterialKey(key))
            return fallback;
        if (m_updates.contains(key))
            return m_updates.value(key);
        bool pending = false;
        const QVariant staged = pendingValue(m_path, key, &pending);
        if (pending)
            return staged;
        if (m_migrations.contains(key))
            return m_migrations.value(key);
        const QJsonObject saved = m_root.value(QStringLiteral("settings")).toObject();
        const QJsonValue result = findValue(saved, key);
        if (!result.isUndefined())
            return result.toVariant();
        return defaults().value(key, fallback);
    }

    bool contains(const QString& key) const
    {
        if (isRetiredMaterialKey(key))
            return false;
        bool pending = false;
        pendingValue(m_path, key, &pending);
        return pending || m_updates.contains(key) || m_migrations.contains(key)
               || hasKey(m_root.value(QStringLiteral("settings")).toObject(), key);
    }

    void setValue(const QString& key, const QVariant& value)
    {
        if (isRetiredMaterialKey(key))
            return;
        if (!m_migrations.contains(key) && contains(key) && this->value(key) == value)
            return;
        m_migrations.remove(key);
        m_updates.insert(key, value);
    }

    void ensureDefaults()
    {
        for (auto it = defaults().cbegin(); it != defaults().cend(); ++it)
            if (!contains(it.key()))
                m_migrations.insert(it.key(), it.value());
    }

    bool sync();
    static bool flushPendingWrites();
    // Query queued explicit writes without opening the configuration file.
    static bool hasPendingUpdate(const QString& key);

private:
    friend class WidgetRegression;
    struct Storage;
    static Storage& storage();
    static QJsonObject readSnapshot(const QString& path, bool& fileExists);
    static QVariant pendingValue(const QString& path, const QString& key, bool* found);
    static bool flushPath(const QString& path, quint64 generation = 0, QJsonObject* saved = nullptr);
    static void scheduleRetry(const QString& path, quint64 generation, int delay);
    static void discardPendingWrites();
    bool hasLocalChanges() const
    {
        return !m_updates.isEmpty() || !m_migrations.isEmpty()
               || m_removeLegacyMaterial || m_removeLegacyBackend;
    }
    static bool isRetiredMaterialKey(const QString& key)
    {
        return key == QStringLiteral("appearance/systemBlur")
            || key == QStringLiteral("appearance/blurStrength")
            || key == QStringLiteral("appearance/opacity");
    }

    static const QHash<QString, QVariant>& defaults()
    {
        static const QHash<QString, QVariant> values = {
            {QStringLiteral("appearance/scale"), 1.0},
            {QStringLiteral("appearance/darkMode"), false},
            {QStringLiteral("appearance/liveBackdrop"), true},
            {QStringLiteral("appearance/fontSmoothing"), 4},
            {QStringLiteral("appearance/imageAntialiasing"), true},
            {QStringLiteral("interaction/mouseThrough"), false},
            {QStringLiteral("interaction/lowPowerRefresh"), false},
            {QStringLiteral("performance/renderScale"), 0.60},
            {QStringLiteral("weather/location"), QStringLiteral("北京")},
            {QStringLiteral("weather/cityId"), QStringLiteral("101010100")},
            {QStringLiteral("startup/enabled"), false}
        };
        return values;
    }

    static QJsonValue findValue(const QJsonObject& object, const QString& key)
    {
        const int slash = key.indexOf(QLatin1Char('/'));
        if (slash < 0)
            return object.value(key);
        return findValue(object.value(key.left(slash)).toObject(), key.mid(slash + 1));
    }

    static bool hasKey(const QJsonObject& object, const QString& key)
    {
        return !findValue(object, key).isUndefined();
    }

    static void putValue(QJsonObject& object, const QString& key, const QJsonValue& value)
    {
        const int slash = key.indexOf(QLatin1Char('/'));
        if (slash < 0) {
            object.insert(key, value);
            return;
        }
        const QString group = key.left(slash);
        QJsonObject nested = object.value(group).toObject();
        putValue(nested, key.mid(slash + 1), value);
        object.insert(group, nested);
    }

    const QString m_path = filePath();
    QJsonObject m_root;
    QHash<QString, QVariant> m_updates;
    QHash<QString, QVariant> m_migrations;
    bool m_removeLegacyMaterial = false;
    bool m_removeLegacyBackend = false;
};
