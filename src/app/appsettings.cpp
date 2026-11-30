#include "appsettings.h"

#include <QCoreApplication>
#include <QMutex>
#include <QTimer>
#include <QThread>
#include <utility>

struct AppSettings::Storage
{
    struct Pending
    {
        QJsonObject fallback;
        QHash<QString, QVariant> updates, migrations;
        bool removeLegacyMaterial = false, removeLegacyBackend = false;
        bool scheduled = false, reported = false;
        int delay = 50;
        quint64 generation = 0;
    };
    QMutex mutex;
    QHash<QString, Pending> pending;
    quint64 nextGeneration = 0;
};

AppSettings::Storage &AppSettings::storage()
{
    // Queued retries may outlive other process statics during QApplication teardown.
    static auto *value = new Storage;
    return *value;
}

QJsonObject AppSettings::readSnapshot(const QString &path, bool &fileExists)
{
    QByteArray bytes;
    {
        // On Windows an open QFile reader can prevent QSaveFile from replacing the file.
        auto &state = storage();
        QMutexLocker lock(&state.mutex);
        QFile file(path);
        fileExists = file.exists();
        if (!file.open(QIODevice::ReadOnly)) {
            if (fileExists)
                qWarning("Cannot read settings: %s", qPrintable(file.errorString()));
            return {};
        }
        bytes = file.readAll();
    }
    const auto document = QJsonDocument::fromJson(bytes);
    if (!document.isObject())
        qWarning("Settings snapshot is not a JSON object: %s", qPrintable(path));
    return document.object();
}

QVariant AppSettings::pendingValue(const QString &path, const QString &key, bool *found)
{
    auto &state = storage();
    QMutexLocker lock(&state.mutex);
    const auto file = state.pending.constFind(path);
    *found = file != state.pending.cend() && file->updates.contains(key);
    return *found ? file->updates.value(key) : QVariant{};
}

bool AppSettings::hasPendingUpdate(const QString &key)
{
    auto &state = storage();
    QMutexLocker lock(&state.mutex);
    const auto file = state.pending.constFind(filePath());
    return file != state.pending.cend() && file->updates.contains(key);
}

bool AppSettings::sync()
{
    auto &state = storage();
    {
        QMutexLocker lock(&state.mutex);
        if (!hasLocalChanges() && !state.pending.contains(m_path))
            return true;
        auto entry = state.pending.find(m_path);
        if (entry == state.pending.end())
        {
            Storage::Pending pending;
            pending.fallback = m_root;
            pending.generation = ++state.nextGeneration;
            entry = state.pending.insert(m_path, std::move(pending));
        }
        for (auto it = m_migrations.cbegin(); it != m_migrations.cend(); ++it)
            if (!entry->migrations.contains(it.key()))
                entry->migrations.insert(it.key(), it.value());
        for (auto it = m_updates.cbegin(); it != m_updates.cend(); ++it)
            entry->updates.insert(it.key(), it.value());
        entry->removeLegacyMaterial |= m_removeLegacyMaterial;
        entry->removeLegacyBackend |= m_removeLegacyBackend;

        QJsonObject saved = m_root.value(QStringLiteral("settings")).toObject();
        for (auto it = m_migrations.cbegin(); it != m_migrations.cend(); ++it)
            if (!hasKey(saved, it.key()))
                putValue(saved, it.key(), QJsonValue::fromVariant(it.value()));
        for (auto it = m_updates.cbegin(); it != m_updates.cend(); ++it)
            putValue(saved, it.key(), QJsonValue::fromVariant(it.value()));
        m_root.insert(QStringLiteral("settings"), saved);
        // A retry owns these changes now. A stale reader's destructor must not
        // submit an older explicit value again after a newer UI choice.
        m_updates.clear();
        m_migrations.clear();
        m_removeLegacyMaterial = m_removeLegacyBackend = false;
    }
    QJsonObject saved;
    const bool committed = flushPath(m_path, 0, &saved);
    if (committed && !saved.isEmpty())
        m_root = saved;
    return committed;
}

bool AppSettings::flushPath(const QString &path, quint64 generation, QJsonObject *savedRoot)
{
    auto &state = storage();
    quint64 retryGeneration = 0;
    int retryDelay = 0;
    bool committed = false;
    {
        QMutexLocker lock(&state.mutex);
        auto entry = state.pending.find(path);
        if (entry == state.pending.end() || (generation && entry->generation != generation))
            return true;
        auto &pending = entry.value();
        const auto report = [&](const char *message, const QString &reason)
        {
            if (!pending.reported)
            {
                pending.reported = true;
                qWarning("%s: %ls", message, qUtf16Printable(reason));
            }
            return false;
        };
        const auto write = [&](bool *retryRename)
        {
            if (!QDir().mkpath(QFileInfo(path).absolutePath()))
                return report("Cannot open settings transaction", path);
            QJsonObject root = pending.fallback;
            QFile current(path);
            if (current.exists())
            {
                if (!current.open(QIODevice::ReadOnly))
                    return report("Cannot read settings transaction", current.errorString());
                QJsonParseError error;
                const auto document = QJsonDocument::fromJson(current.readAll(), &error);
                current.close();
                if (!document.isObject())
                    return report("Cannot read settings transaction", error.errorString());
                root = document.object();
            }
            QJsonObject saved = root.value(QStringLiteral("settings")).toObject();
            for (auto it = pending.migrations.cbegin(); it != pending.migrations.cend(); ++it)
                if (!hasKey(saved, it.key()))
                    putValue(saved, it.key(), QJsonValue::fromVariant(it.value()));
            for (auto it = pending.updates.cbegin(); it != pending.updates.cend(); ++it)
                putValue(saved, it.key(), QJsonValue::fromVariant(it.value()));
            if (pending.removeLegacyMaterial)
            {
                auto appearance = saved.value(QStringLiteral("appearance")).toObject();
                appearance.remove(QStringLiteral("systemBlur"));
                appearance.remove(QStringLiteral("blurStrength"));
                appearance.remove(QStringLiteral("opacity"));
                saved.insert(QStringLiteral("appearance"), appearance);
            }
            if (pending.removeLegacyBackend)
            {
                auto performance = saved.value(QStringLiteral("performance")).toObject();
                performance.remove(QStringLiteral("renderBackend"));
                saved.insert(QStringLiteral("performance"), performance);
            }
            root.insert(QStringLiteral("settings"), saved);
            if (!root.contains(QStringLiteral("version")))
                root.insert(QStringLiteral("version"), 4);
            if (!root.contains(QStringLiteral("widgets")))
                root.insert(QStringLiteral("widgets"), QJsonArray{});
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                return report("Cannot open settings transaction", file.errorString());
            const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
            if (file.write(bytes) != bytes.size())
            {
                file.cancelWriting();
                return report("Cannot write settings transaction", file.errorString());
            }
            if (!file.commit())
            {
                if (retryRename && file.error() == QFileDevice::RenameError)
                {
                    *retryRename = true;
                    return false;
                }
                return report("Cannot commit settings transaction", file.errorString());
            }
            if (savedRoot)
                *savedRoot = root;
            return true;
        };
        bool retryRename = false;
#ifdef Q_OS_WIN
        committed = write(generation ? nullptr : &retryRename);
#else
        committed = write(nullptr);
#endif
        if (retryRename)
        {
            // A short-lived sharing conflict can clear before the next UI frame.
            // A persistent lock falls through to the existing deferred retry.
            QThread::msleep(12);
            committed = write(nullptr);
        }
        if (committed)
        {
            state.pending.erase(entry);
        }
        else if (!pending.scheduled && QCoreApplication::instance() &&
                 !QCoreApplication::closingDown())
        {
            pending.scheduled = true;
            retryGeneration = pending.generation;
            retryDelay = pending.delay;
            pending.delay = qMin(2000, pending.delay * 2);
        }
    }
    if (retryDelay)
        scheduleRetry(path, retryGeneration, retryDelay);
    return committed;
}

void AppSettings::scheduleRetry(const QString &path, quint64 generation, int delay)
{
    QTimer::singleShot(delay, QCoreApplication::instance(),
                       [path, generation]
                       {
                           auto &state = storage();
                           {
                               QMutexLocker lock(&state.mutex);
                               auto entry = state.pending.find(path);
                               if (entry == state.pending.end() || entry->generation != generation)
                                   return;
                               entry->scheduled = false;
                           }
                           flushPath(path, generation);
                       });
}

bool AppSettings::flushPendingWrites()
{
    auto &state = storage();
    QStringList paths;
    {
        QMutexLocker lock(&state.mutex);
        paths = state.pending.keys();
    }
    bool committed = true;
    for (const auto &path : paths)
        committed = flushPath(path) && committed;
    return committed;
}

void AppSettings::discardPendingWrites()
{
    auto &state = storage();
    QMutexLocker lock(&state.mutex);
    state.pending.clear();
}
