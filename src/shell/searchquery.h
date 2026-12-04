#pragma once

#include <QDateTime>
#include <QList>
#include <QRegularExpression>
#include <QStringList>
#include <QStringView>
#include <atomic>

class QFileInfo;

namespace DesktopSearch {

enum NameMatch { NoMatch = -1, Exact, NamePrefix, WordPrefix, Contents };

class Query {
public:
    enum class Syntax { Spotlight, Metadata, ApplicationName };

    explicit Query(QStringView text, Syntax syntax);
    bool isEmpty() const { return m_empty; }
    bool needsMetadata() const { return m_valid && (m_searchesBody || m_searchesTags || m_searchesDates); }
    NameMatch matchName(QStringView name, bool folder = false) const;
    NameMatch matchFileName(const QFileInfo &info) const;
    NameMatch matchApplicationName(QStringView name) const;
    bool matchesLocalFile(const QFileInfo &info) const;
    bool acceptsIndexedFile(const QFileInfo &info) const;
    QString indexFilter() const;

private:
    enum class Operation { Term, Open, Or, And, Not };
    enum class Field { Any, Name, Content, Tag, Kind, Created, Modified };
    enum class Match { No, Unknown, Yes };

    struct Token {
        Operation operation;
        Field field = Field::Any;
        QString value;
        QRegularExpression pattern;
        bool phrase = false;
        QDateTime dateStart, dateEnd;
    };
    struct File {
        QString name;
        bool folder = false;
        bool application = false;
        QString body;
        bool completeBody = false;
        QStringList tags;
        bool knownTags = false;
        const QFileInfo *info = nullptr;
        QStringView suffix() const;
    };

    Match evaluate(const File &file) const;
    NameMatch rankName(const File &file) const;

    QList<Token> m_expression;
    QString m_rankName;
    bool m_empty = false;
    bool m_valid = false;
    bool m_searchesBody = false;
    bool m_searchesTags = false;
    bool m_searchesDates = false;
    bool m_explicitTags = false;
    bool m_negation = false;
};

QString pathKey(const QString &path);
QStringList indexedContentPaths(const QStringList &roots, const Query &query, bool recursive,
                                qsizetype limit, const std::atomic_bool &cancelled);

} // namespace DesktopSearch
