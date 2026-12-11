#include "searchquery.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QStringDecoder>
#include <QThread>
#include <QTimeZone>
#include <QVarLengthArray>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <propkey.h>
#include <shobjidl.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Search.h>
#include <winrt/Windows.Storage.h>
#endif

namespace DesktopSearch {
namespace {
QString fold(QStringView input)
{
    const QString decomposed = input.toString().toCaseFolded().normalized(QString::NormalizationForm_D);
    QString result;
    result.reserve(decomposed.size());
    for (QChar ch : decomposed) {
        if (ch.category() != QChar::Mark_NonSpacing && ch.category() != QChar::Mark_Enclosing)
            result += ch;
    }
    return result.normalized(QString::NormalizationForm_C);
}

QRegularExpression termPattern(const QString &value, bool phrase)
{
    static const QRegularExpression firstWordCharacter(QStringLiteral(R"(^[\p{L}\p{M}\p{N}])"));
    static const QRegularExpression lastWordCharacter(QStringLiteral(R"([\p{L}\p{M}\p{N}]$)"));
    QString pattern = QRegularExpression::escape(value);
    if (value.contains(firstWordCharacter))
        pattern.prepend(QStringLiteral(R"((?<![\p{L}\p{M}\p{N}]))"));
    if (phrase && value.contains(lastWordCharacter))
        pattern.append(QStringLiteral(R"((?![\p{L}\p{M}\p{N}]))"));
    return QRegularExpression(pattern);
}

bool applicationKind(QStringView kind)
{
    return kind == u"app" || kind == u"application" || kind == u"applications";
}

bool folderKind(QStringView kind)
{
    return kind == u"folder" || kind == u"folders";
}

const QStringList &kindExtensions(QStringView kind)
{
    static const QStringList application = QStringLiteral(".app .exe").split(u' ');
    static const QStringList audio = QStringLiteral(".flac .m4a .mp3 .wav").split(u' ');
    static const QStringList document = QStringLiteral(".csv .docx .md .pages .rtf .txt").split(u' ');
    static const QStringList image = QStringLiteral(".gif .heic .jpg .png .svg").split(u' ');
    static const QStringList movie = QStringLiteral(".mov .mp4 .webm").split(u' ');
    static const QStringList presentation = QStringLiteral(".key .pptx").split(u' ');
    static const QStringList spreadsheet = QStringLiteral(".numbers .xlsx").split(u' ');
    static const QStringList text = QStringLiteral(".csv .md .pages .rtf .sh .txt").split(u' ');
    static const QStringList pdf{QStringLiteral(".pdf")};
    static const QStringList png{QStringLiteral(".png")};
    static const QStringList zip{QStringLiteral(".zip")};
    static const QStringList video{QStringLiteral(".webm")};
    static const QStringList unknown;
    if (applicationKind(kind))
        return application;
    if (kind == u"audio" || kind == u"music")
        return audio;
    if (kind == u"document" || kind == u"documents")
        return document;
    if (kind == u"image" || kind == u"images")
        return image;
    if (kind == u"movie" || kind == u"movies")
        return movie;
    if (kind == u"pdf")
        return pdf;
    if (kind == u"png")
        return png;
    if (kind == u"zip")
        return zip;
    if (kind == u"presentation")
        return presentation;
    if (kind == u"spreadsheet")
        return spreadsheet;
    if (kind == u"text")
        return text;
    if (kind == u"video")
        return video;
    return unknown;
}

QDate calendarDate(QStringView value)
{
    static const QRegularExpression pattern(QStringLiteral(R"(\A([0-9]{4})([-/])([0-9]{1,2})\2([0-9]{1,2})\z)"));
    const auto match = pattern.matchView(value);
    if (!match.hasMatch())
        return {};
    return QDate(match.capturedView(1).toInt(), match.capturedView(3).toInt(),
                 match.capturedView(4).toInt());
}

bool canInspectLocally(const QFileInfo &file)
{
    if (!file.isFile() || file.isSymLink())
        return false;
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(file.absoluteFilePath());
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES
        || (attributes & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)))
        return false;
#endif
    return true;
}

bool readTags(const QFileInfo &file, QStringList &tags)
{
#ifdef Q_OS_WIN
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE)
        return false;
    const auto uninitialize = qScopeGuard([apartment] {
        if (SUCCEEDED(apartment))
            CoUninitialize();
    });
    const auto path = QDir::toNativeSeparators(file.absoluteFilePath()).toStdWString();
    winrt::com_ptr<IPropertyStore> properties;
    if (FAILED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT,
                                                 __uuidof(IPropertyStore), properties.put_void())))
        return false;
    PROPVARIANT keywords{};
    if (FAILED(properties->GetValue(PKEY_Keywords, &keywords)))
        return false;
    const auto clear = qScopeGuard([&] { PropVariantClear(&keywords); });
    if (keywords.vt == (VT_VECTOR | VT_LPWSTR)) {
        for (ULONG i = 0; i < keywords.calpwstr.cElems; ++i)
            tags.append(fold(QString::fromWCharArray(keywords.calpwstr.pElems[i])).simplified());
        return true;
    }
    return keywords.vt == VT_EMPTY || keywords.vt == VT_NULL;
#else
    Q_UNUSED(file);
    Q_UNUSED(tags);
    return true;
#endif
}

QString indexValue(QString value)
{
    value.replace(u'"', QStringLiteral("\"\""));
    return u'"' + value + u'"';
}
} // namespace

Query::Query(QStringView text, Syntax syntax)
{
    text = text.trimmed();
    m_empty = text.isEmpty();
    if (m_empty)
        return;

    if (syntax == Syntax::ApplicationName) {
        static const QRegularExpression words(QStringLiteral(R"([\p{L}\p{M}\p{N}]+)"));
        m_rankName = fold(text).simplified();
        auto matches = words.globalMatch(m_rankName);
        while (matches.hasNext()) {
            const QString word = matches.next().captured();
            const bool conjunction = !m_expression.isEmpty();
            m_expression.append({Operation::Term, Field::Name, word, termPattern(word, false)});
            if (conjunction)
                m_expression.append({Operation::And});
        }
        if (m_expression.isEmpty()) {
            const QRegularExpression literal(QRegularExpression::escape(m_rankName));
            m_expression.append({Operation::Term, Field::Name, m_rankName, literal});
        }
        m_valid = true;
        return;
    }

    QList<Operation> operators;
    QStringList rankWords;
    bool expectOperand = true;
    const auto pushOperator = [&](Operation operation) {
        while (!operators.isEmpty() && operators.constLast() != Operation::Open
               && operators.constLast() >= operation)
            m_expression.append({operators.takeLast()});
        operators.append(operation);
    };
    const auto startOperand = [&] {
        if (!expectOperand)
            pushOperator(Operation::And);
        expectOperand = true;
    };
    const auto delimiter = [](QChar ch) {
        return ch.isSpace() || ch == u'(' || ch == u')' || ch == u'"';
    };

    qsizetype position = 0;
    while (position < text.size()) {
        const QChar ch = text.at(position);
        if (ch.isSpace()) {
            ++position;
            continue;
        }
        if (ch == u'(') {
            startOperand();
            operators.append(Operation::Open);
            ++position;
            continue;
        }
        if (ch == u')') {
            if (expectOperand)
                return;
            while (!operators.isEmpty() && operators.constLast() != Operation::Open)
                m_expression.append({operators.takeLast()});
            if (operators.isEmpty())
                return;
            operators.removeLast();
            ++position;
            continue;
        }
        if ((ch == u'-' || ch == u'+') && position + 1 < text.size()
            && !text.at(position + 1).isSpace()) {
            startOperand();
            if (ch == u'-') {
                operators.append(Operation::Not);
                m_negation = true;
            }
            ++position;
            continue;
        }

        const qsizetype start = position;
        while (position < text.size() && !delimiter(text.at(position)) && text.at(position) != u':')
            ++position;
        const QStringView head = text.sliced(start, position - start);
        const bool colon = position < text.size() && text.at(position) == u':';
        Field field = Field::Any;
        if (colon) {
            const QString qualifier = head.toString().toCaseFolded();
            if (qualifier == u"name")
                field = Field::Name;
            else if (qualifier == u"content")
                field = Field::Content;
            else if (qualifier == u"tag")
                field = Field::Tag;
            else if (qualifier == u"kind")
                field = Field::Kind;
            else if (qualifier == u"created")
                field = Field::Created;
            else if (qualifier == u"modified")
                field = Field::Modified;
            if (field != Field::Any)
                ++position;
        }

        QStringView value;
        bool phrase = false;
        if ((position == start || field != Field::Any)
            && position < text.size() && text.at(position) == u'"') {
            const qsizetype first = ++position;
            const qsizetype end = text.indexOf(u'"', first);
            phrase = end >= 0 || syntax == Syntax::Metadata;
            if (phrase) {
                position = end >= 0 ? end : text.size();
                value = text.sliced(first, position - first);
                if (end >= 0)
                    ++position;
            }
        }
        if (!phrase) {
            const qsizetype first = field == Field::Any && !head.isEmpty() ? start : position;
            while (position < text.size() && !delimiter(text.at(position)))
                ++position;
            value = text.sliced(first, position - first);
        }

        if (field == Field::Any && !phrase) {
            if (value == u"NOT") {
                startOperand();
                operators.append(Operation::Not);
                m_negation = true;
                continue;
            }
            if (value == u"AND" || value == u"OR") {
                if (expectOperand)
                    return;
                pushOperator(value == u"AND" ? Operation::And : Operation::Or);
                expectOperand = true;
                continue;
            }
        }
        if (phrase && field == Field::Any)
            field = Field::Name;

        QString normalized = fold(value).simplified();
        if (normalized.isEmpty())
            return;
        if (field == Field::Name || field == Field::Any)
            rankWords.append(normalized);
        m_searchesBody |= field == Field::Any || field == Field::Content;
        m_searchesTags |= field == Field::Any || field == Field::Tag;
        m_explicitTags |= field == Field::Tag;
        const bool isDate = field == Field::Created || field == Field::Modified;
        m_searchesDates |= isDate;
        Token token{Operation::Term, field, normalized, {}, phrase};
        if (isDate) {
            const QDate day = calendarDate(value);
            token.dateStart = day.startOfDay().toUTC();
            token.dateEnd = day.addDays(1).startOfDay().toUTC();
        } else if (field != Field::Kind) {
            token.pattern = termPattern(normalized, phrase);
        }
        startOperand();
        m_expression.append(std::move(token));
        expectOperand = false;
    }

    if (expectOperand)
        return;
    while (!operators.isEmpty()) {
        const auto operation = operators.takeLast();
        if (operation == Operation::Open)
            return;
        m_expression.append({operation});
    }
    m_valid = true;
    if (!m_negation)
        m_rankName = rankWords.join(u' ');
}

QStringView Query::File::suffix() const
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return folder || application || dot < 0 ? QStringView{} : QStringView(name).sliced(dot);
}

Query::Match Query::evaluate(const File &file) const
{
    if (m_empty)
        return Match::Yes;
    if (!m_valid)
        return Match::No;

    QVarLengthArray<Match, 16> stack;
    for (const auto &token : m_expression) {
        switch (token.operation) {
        case Operation::Not:
            if (stack.last() != Match::Unknown)
                stack.last() = stack.last() == Match::Yes ? Match::No : Match::Yes;
            continue;
        case Operation::And:
        case Operation::Or: {
            const auto right = stack.last();
            stack.removeLast();
            auto &left = stack.last();
            left = token.operation == Operation::And ? std::min(left, right) : std::max(left, right);
            continue;
        }
        case Operation::Open:
            Q_UNREACHABLE();
        case Operation::Term:
            break;
        }

        if (token.field == Field::Created || token.field == Field::Modified) {
            if (!token.dateStart.isValid() || !token.dateEnd.isValid()) {
                stack.append(Match::No);
            } else if (!file.info) {
                stack.append(Match::Unknown);
            } else {
                const QDateTime time = token.field == Field::Created
                    ? file.info->birthTime(QTimeZone::UTC) : file.info->lastModified(QTimeZone::UTC);
                // The observed calendar-day predicate includes both local midnight endpoints.
                stack.append(time.isValid() && time >= token.dateStart && time <= token.dateEnd
                    ? Match::Yes : Match::No);
            }
            continue;
        }
        if (token.field == Field::Kind) {
            if (file.application || file.folder) {
                const bool application = file.application || file.name.endsWith(QStringLiteral(".app"));
                const bool matches = application ? applicationKind(token.value) : folderKind(token.value);
                stack.append(matches ? Match::Yes : Match::No);
                continue;
            }
            const auto &extensions = kindExtensions(token.value);
            const auto suffix = file.suffix();
            const bool matches = std::any_of(extensions.cbegin(), extensions.cend(), [suffix](const QString &extension) {
                return suffix == extension;
            });
            stack.append(matches ? Match::Yes : Match::No);
            continue;
        }
        if (token.field == Field::Any || token.field == Field::Name) {
            const bool inName = token.pattern.match(file.name).hasMatch();
            if (inName || token.field == Field::Name) {
                stack.append(inName ? Match::Yes : Match::No);
                continue;
            }
        }
        if (token.field == Field::Any || token.field == Field::Content) {
            const bool inBody = !file.body.isEmpty() && token.pattern.match(file.body).hasMatch();
            if (inBody || token.field == Field::Content) {
                stack.append(inBody ? Match::Yes : file.completeBody ? Match::No : Match::Unknown);
                continue;
            }
        }
        const bool inTags = std::any_of(file.tags.cbegin(), file.tags.cend(), [&token](const QString &tag) {
            return token.pattern.match(tag).hasMatch();
        });
        const bool knownAbsent = file.knownTags && (token.field == Field::Tag || file.completeBody);
        stack.append(inTags ? Match::Yes : knownAbsent ? Match::No : Match::Unknown);
    }
    return stack.first();
}

NameMatch Query::matchName(QStringView name, bool folder) const
{
    return m_empty ? WordPrefix : rankName({fold(name).simplified(), folder});
}

NameMatch Query::matchFileName(const QFileInfo &info) const
{
    if (m_empty)
        return WordPrefix;
    File file{fold(info.fileName()).simplified(), info.isDir()};
    file.info = &info;
    return rankName(file);
}

NameMatch Query::matchApplicationName(QStringView name) const
{
    return m_empty ? WordPrefix : rankName({fold(name).simplified(), false, true});
}

NameMatch Query::rankName(const File &file) const
{
    if (evaluate(file) != Match::Yes)
        return NoMatch;
    if (m_rankName.isEmpty())
        return WordPrefix;
    const auto suffix = file.suffix();
    const auto stem = QStringView(file.name).first(file.name.size() - suffix.size());
    if (file.name == m_rankName || stem == m_rankName)
        return Exact;
    return file.name.startsWith(m_rankName) ? NamePrefix : WordPrefix;
}

bool Query::matchesLocalFile(const QFileInfo &info) const
{
    if (!needsMetadata())
        return false;
    File file{fold(info.fileName()).simplified(), info.isDir()};
    file.info = &info;
    const Match nameMatch = evaluate(file);
    if (nameMatch != Match::Unknown)
        return nameMatch == Match::Yes;
    if (!canInspectLocally(info))
        return false;

    static const QSet<QString> textExtensions{
        QStringLiteral("txt"), QStringLiteral("md"), QStringLiteral("markdown"), QStringLiteral("csv"),
        QStringLiteral("tsv"), QStringLiteral("log"), QStringLiteral("json"), QStringLiteral("xml"),
        QStringLiteral("ini"), QStringLiteral("yaml"), QStringLiteral("yml"), QStringLiteral("tex")
    };
    if (m_searchesBody && textExtensions.contains(info.suffix().toLower())) {
        QFile source(info.absoluteFilePath());
        if (source.open(QIODevice::ReadOnly)) {
            const QByteArray data = source.read(256 * 1024);
            const auto encoding = QStringConverter::encodingForData(data);
            if (encoding || !data.contains('\0')) {
                QStringDecoder decoder(encoding.value_or(QStringConverter::Utf8));
                const QString decoded = decoder(data);
                file.body = fold(decoded).simplified();
                file.completeBody = source.atEnd() && !decoder.hasError();
            }
        }
    }
    const Match bodyMatch = evaluate(file);
    if (bodyMatch != Match::Unknown || (!m_explicitTags && !m_negation))
        return bodyMatch == Match::Yes;
    file.knownTags = readTags(info, file.tags);
    return evaluate(file) == Match::Yes;
}

bool Query::acceptsIndexedFile(const QFileInfo &info) const
{
    // Recheck file properties after the Windows word breaker and index lookup.
    File file{fold(info.fileName()).simplified()};
    file.info = &info;
    return evaluate(file) != Match::No;
}

QString Query::indexFilter() const
{
    if (!needsMetadata())
        return {};
    static const QRegularExpression indexWords(QStringLiteral(R"(\A[\p{L}\p{M}\p{N}]+(?: [\p{L}\p{M}\p{N}]+)*\z)"));
    // AQS resolves an inclusive second to an exclusive bound one second later.
    // Keep the index filter a superset under NOT by using an exclusive upper bound
    // for date ranges inside an odd number of negations. QFileInfo checks the exact date.
    QVarLengthArray<bool, 16> negatedTerms;
    if (m_searchesDates && m_negation) {
        negatedTerms.resize(m_expression.size());
        QVarLengthArray<bool, 16> pending;
        pending.append(false);
        for (qsizetype index = m_expression.size(); index-- > 0;) {
            const auto operation = m_expression.at(index).operation;
            if (operation == Operation::Not) {
                pending.last() = !pending.last();
            } else if (operation == Operation::And || operation == Operation::Or) {
                pending.append(pending.last());
            } else {
                negatedTerms[index] = pending.last();
                pending.removeLast();
            }
        }
    }

    QStringList stack;
    for (qsizetype index = 0; index < m_expression.size(); ++index) {
        const auto &token = m_expression.at(index);
        if (token.operation == Operation::Not) {
            stack.last() = QStringLiteral("(NOT %1)").arg(stack.constLast());
            continue;
        }
        if (token.operation == Operation::And || token.operation == Operation::Or) {
            const QString right = stack.takeLast();
            const QString left = stack.takeLast();
            const QString operation = token.operation == Operation::And ? QStringLiteral(" AND ") : QStringLiteral(" OR ");
            stack.append(u'(' + left + operation + right + u')');
            continue;
        }

        if (token.field == Field::Created || token.field == Field::Modified) {
            if (!token.dateStart.isValid() || !token.dateEnd.isValid())
                return {};
            const QString property = token.field == Field::Created
                ? QStringLiteral("System.DateCreated") : QStringLiteral("System.DateModified");
            const auto upperComparison = !negatedTerms.isEmpty() && negatedTerms.at(index)
                ? QStringLiteral("<") : QStringLiteral("<=");
            stack.append(QStringLiteral("(%1:>=%2 AND %1:%3%4)").arg(property,
                token.dateStart.toString(Qt::ISODate), upperComparison, token.dateEnd.toString(Qt::ISODate)));
            continue;
        }
        if (token.field == Field::Kind) {
            if (folderKind(token.value)) {
                stack.append(QStringLiteral("System.Kind:=\"folder\""));
                continue;
            }
            QStringList alternatives;
            for (const auto &extension : kindExtensions(token.value))
                alternatives.append(QStringLiteral("System.FileExtension:=") + indexValue(extension));
            if (alternatives.isEmpty())
                return {};
            stack.append(u'(' + alternatives.join(QStringLiteral(" OR ")) + u')');
            continue;
        }
        // The Windows word breaker drops punctuation that the Mac matches literally.
        if (token.field != Field::Name && !indexWords.match(token.value).hasMatch())
            return {};
        const QString value = indexValue(token.value);
        const QString wordOperator = token.phrase ? QStringLiteral(":$=") : QStringLiteral(":$<");
        const QString name = QStringLiteral("System.FileName:~=") + value;
        const QString body = QStringLiteral("System.Search.Contents") + wordOperator + value;
        const QString tags = QStringLiteral("System.Keywords") + wordOperator + value;
        switch (token.field) {
        case Field::Any:
            if (m_expression.size() == 1) {
                stack.append(u'(' + body + QStringLiteral(" OR ") + tags + u')');
            } else {
                const QString indexedName = QStringLiteral("System.FileName") + wordOperator + value;
                stack.append(u'(' + indexedName + QStringLiteral(" OR ") + body
                             + QStringLiteral(" OR ") + tags + u')');
            }
            break;
        case Field::Name:
            stack.append(name);
            break;
        case Field::Content:
            stack.append(body);
            break;
        case Field::Tag:
            stack.append(tags);
            break;
        case Field::Kind:
        case Field::Created:
        case Field::Modified:
            Q_UNREACHABLE();
        }
    }
    return stack.constFirst();
}

QString pathKey(const QString &path)
{
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    return clean.toCaseFolded();
#else
    return clean;
#endif
}

QStringList indexedContentPaths(const QStringList &roots, const Query &query, bool recursive,
                                qsizetype limit, const std::atomic_bool &cancelled)
{
    QStringList matches;
#ifdef Q_OS_WIN
    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Storage;
    using namespace winrt::Windows::Storage::Search;
    if (roots.isEmpty() || limit <= 0 || cancelled.load(std::memory_order_relaxed))
        return matches;
    const QString predicate = query.indexFilter();
    if (predicate.isEmpty())
        return matches;
    const winrt::hstring filter(predicate.toStdWString());
    QElapsedTimer elapsed;
    elapsed.start();
    const auto stopped = [&] {
        return cancelled.load(std::memory_order_relaxed) || elapsed.elapsed() >= 1400;
    };
    const auto wait = [&stopped](const auto &operation) {
        while (!stopped()) {
            const auto status = operation.Status();
            if (status != AsyncStatus::Started)
                return status == AsyncStatus::Completed;
            QThread::msleep(20);
        }
        operation.Cancel();
        return false;
    };
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        const auto uninitialize = qScopeGuard([] { winrt::uninit_apartment(); });
        QueryOptions options;
        options.IndexerOption(IndexerOption::OnlyUseIndexer);
        options.FolderDepth(recursive ? FolderDepth::Deep : FolderDepth::Shallow);
        options.ApplicationSearchFilter(filter);
        QSet<QString> seen;
        for (const auto &root : roots) {
            if (stopped() || matches.size() >= limit)
                break;
            try {
                const QFileInfo info(root.trimmed());
                if (!info.isDir())
                    continue;
                const auto native = QDir::toNativeSeparators(info.absoluteFilePath());
                const auto request = StorageFolder::GetFolderFromPathAsync(winrt::hstring(native.toStdWString()));
                if (!wait(request))
                    continue;
                const auto results = request.GetResults().CreateFileQueryWithOptions(options);
                for (uint32_t offset = 0; !stopped() && matches.size() < limit; ) {
                    const auto page = results.GetFilesAsync(offset, 128);
                    if (!wait(page))
                        break;
                    const auto files = page.GetResults();
                    if (!files.Size())
                        break;
                    offset += files.Size();
                    for (const auto &file : files) {
                        const QString path = QDir::fromNativeSeparators(
                            QString::fromStdWString(std::wstring(file.Path())));
                        if (path.isEmpty() || !query.acceptsIndexedFile(QFileInfo(path)))
                            continue;
                        const QString key = pathKey(path);
                        if (seen.contains(key))
                            continue;
                        seen.insert(key);
                        matches.append(path);
                        if (matches.size() == limit)
                            break;
                    }
                }
            } catch (const winrt::hresult_error &) {
                // Unindexed or inaccessible locations can still use the local file provider.
            }
        }
    } catch (const winrt::hresult_error &) {
    }
#else
    Q_UNUSED(roots);
    Q_UNUSED(query);
    Q_UNUSED(recursive);
    Q_UNUSED(limit);
    Q_UNUSED(cancelled);
#endif
    return matches;
}
} // namespace DesktopSearch
