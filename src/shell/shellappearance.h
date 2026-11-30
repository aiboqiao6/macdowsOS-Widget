#pragma once
#include <QColor>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QJsonArray>
#include <QStandardPaths>
#include <cmath>
#include <limits>

// Immutable per-process snapshot. Painting never reads files. Qt coordinates are
// logical pixels; motion parameters retain their declared millisecond/ratio units.
namespace ShellAppearance {
inline const QJsonObject &values() {
    static const QJsonObject snapshot = [] {
        QFile bundled(QStringLiteral(":/desktop/theme.json"));
        if (!bundled.open(QIODevice::ReadOnly)) qFatal("Missing desktop theme resource");
        QJsonParseError error;
        auto document = QJsonDocument::fromJson(bundled.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            qFatal("Invalid bundled desktop theme");
        auto theme = document.object();
        const auto defaults = theme;
        QString path = qEnvironmentVariable("MACDOWSOS_SHELL_THEME");
        if (path.isEmpty()) path = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
            + QStringLiteral("/shell-theme.json");
        QFile custom(path);
        if (!custom.exists()) return theme;
        if (!custom.open(QIODevice::ReadOnly)) {
            qWarning("Cannot read desktop theme override");
            return theme;
        }
        const auto requested = QJsonDocument::fromJson(custom.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !requested.isObject()) {
            qWarning("Invalid desktop theme override; keeping bundled values");
            return theme;
        }
        const auto overrides = requested.object();
        for (auto it = overrides.begin(); it != overrides.end(); ++it) {
            if (!theme.contains(it.key()) || it.key() == QStringLiteral("schemaVersion")
                || it.key() == QStringLiteral("metricBounds")
                || it.key() == QStringLiteral("metricRelations")) continue;
            const auto original = theme.value(it.key());
            bool valid = false;
            if (original.isDouble() && it.value().isDouble()) {
                const double n = it.value().toDouble();
                const auto limits = theme.value(QStringLiteral("metricBounds")).toObject().value(it.key()).toArray();
                valid = std::isfinite(n);
                if (limits.size() == 2)
                    valid = valid && n >= limits[0].toDouble() && n <= limits[1].toDouble();
                else {
                    valid = valid && n > 0 && n <= 100000;
                    if (it.key().endsWith(QStringLiteral("Ms")) || it.key().endsWith(QStringLiteral("Hz")))
                        valid = valid && n >= 1;
                }
            } else if (original.isString() && it.value().isString()) {
                valid = QColor(it.value().toString()).isValid();
            }
            if (valid) theme.insert(it.key(), it.value());
            else qWarning("Invalid desktop theme field: %s", qPrintable(it.key()));
        }
        // Validate related metrics as a group. Field-wise bounds alone cannot
        // prevent an inverted clamp range or columns wider than the viewport.
        const auto relations = defaults.value(QStringLiteral("metricRelations")).toArray();
        QSet<QString> reported;
        bool restored;
        do {
            restored = false;
            for (const auto& value : relations) {
                const auto relation = value.toObject();
                const auto keys = relation.value(QStringLiteral("keys")).toArray();
                const auto kind = relation.value(QStringLiteral("kind")).toString();
                bool valid = true;
                double previous = -std::numeric_limits<double>::infinity();
                double sum = 0;
                for (const auto& key : keys) {
                    const double number = theme.value(key.toString()).toDouble();
                    if (kind == QStringLiteral("ordered")) valid = valid && number >= previous;
                    previous = number;
                    sum += number;
                }
                if (kind == QStringLiteral("sumAtMost"))
                    valid = sum <= relation.value(QStringLiteral("maximum")).toDouble();
                const auto maximumKey = relation.value(QStringLiteral("maximumKey")).toString();
                if (kind == QStringLiteral("sumAtMostField"))
                    valid = sum <= theme.value(maximumKey).toDouble();
                if (!valid) {
                    const auto restore = [&](const QString& key) {
                        if (theme.value(key) != defaults.value(key)) {
                            theme.insert(key, defaults.value(key));
                            restored = true;
                        }
                    };
                    for (const auto& key : keys) restore(key.toString());
                    if (!maximumKey.isEmpty()) restore(maximumKey);
                    const auto name = relation.value(QStringLiteral("name")).toString();
                    if (!reported.contains(name)) {
                        reported.insert(name);
                        qWarning("Invalid desktop metric relationship: %s; restoring group defaults", qPrintable(name));
                    }
                }
            }
            // A restored field can invalidate an earlier overlapping group. Each
            // iteration only restores defaults, so the finite field set converges.
        } while (restored);
        return theme;
    }();
    return snapshot;
}
inline qreal number(const char *name) {
    const auto value = values().value(QString::fromLatin1(name));
    if (!value.isDouble()) qFatal("Unknown desktop metric: %s", name);
    return value.toDouble();
}
// Source ink colors are transformed by CardInk for the selected surface.
inline QColor sourceColor(const char *name) {
    const QColor result(values().value(QString::fromLatin1(name)).toString());
    if (!result.isValid()) qFatal("Unknown desktop source color: %s", name);
    return result;
}
inline QColor color(const char *name, bool dark) {
    const auto value = values().value(QString::fromLatin1(name) + (dark ? ".dark" : ".light"));
    const QColor result(value.toString());
    if (!result.isValid()) qFatal("Unknown desktop color: %s", name);
    return result;
}
}

