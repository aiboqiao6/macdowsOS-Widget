#include "FinderHost.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QStringConverter>
#include <QUrl>
#include <QXmlStreamReader>
#include <QtConcurrentRun>

#include <Windows.h>
#include <msopc.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
constexpr qsizetype maxTextBytes = 256 * 1024;
constexpr qint64 maxWorkbookBytes = 64 * 1024 * 1024;
constexpr qsizetype maxXmlBytes = 4 * 1024 * 1024;
constexpr int maxRows = 60;
constexpr int maxColumns = 12;
constexpr int maxCellCharacters = 512;

struct ComApartment {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

ComPtr<IOpcPart> partForRelationship(IOpcPartSet *parts, IOpcRelationship *relationship)
{
    ComPtr<IOpcPart> part;
    ComPtr<IOpcUri> source;
    ComPtr<IUri> target;
    ComPtr<IOpcPartUri> name;
    OPC_URI_TARGET_MODE mode;
    if (relationship && SUCCEEDED(relationship->GetTargetMode(&mode)) && mode == OPC_URI_TARGET_MODE_INTERNAL
        && SUCCEEDED(relationship->GetSourceUri(&source)) && SUCCEEDED(relationship->GetTargetUri(&target))
        && SUCCEEDED(source->CombinePartUri(target.Get(), &name)))
        parts->GetPart(name.Get(), &part);
    return part;
}

ComPtr<IOpcPart> partForType(IOpcPartSet *parts, IOpcRelationshipSet *relationships, const wchar_t *type)
{
    ComPtr<IOpcRelationshipEnumerator> entries;
    BOOL next = FALSE;
    ComPtr<IOpcRelationship> relationship;
    if (SUCCEEDED(relationships->GetEnumeratorForType(type, &entries))
        && SUCCEEDED(entries->MoveNext(&next)) && next && SUCCEEDED(entries->GetCurrent(&relationship)))
        return partForRelationship(parts, relationship.Get());
    return {};
}

QByteArray partContents(IOpcPart *part)
{
    ComPtr<IStream> stream;
    if (!part || FAILED(part->GetContentStream(&stream)))
        return {};
    QByteArray data;
    char buffer[8192];
    ULONG count = 0;
    do {
        if (FAILED(stream->Read(buffer, sizeof(buffer), &count)) || data.size() + count > maxXmlBytes)
            return {};
        data.append(buffer, count);
    } while (count);
    return data;
}

QString stringElement(QXmlStreamReader &xml)
{
    QString result;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"t")
            result += xml.readElementText();
        else if (xml.name() == u"r") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"t")
                    result += xml.readElementText();
                else
                    xml.skipCurrentElement();
            }
        } else {
            xml.skipCurrentElement();
        }
        result.truncate(maxCellCharacters);
    }
    return result;
}

QStringList sharedStrings(const QByteArray &contents)
{
    QXmlStreamReader xml(contents);
    QStringList strings;
    if (!xml.readNextStartElement() || xml.name() != u"sst")
        return {};
    while (xml.readNextStartElement()) {
        if (xml.name() == u"si")
            strings.append(stringElement(xml));
        else
            xml.skipCurrentElement();
    }
    return strings;
}

int cellColumn(QStringView reference)
{
    int column = 0;
    for (const QChar character : reference) {
        const int letter = character.unicode() - 'A';
        if (letter < 0 || letter > 25)
            break;
        column = column * 26 + letter + 1;
        if (column > maxColumns)
            return maxColumns;
    }
    return column - 1;
}

QString cellValue(QXmlStreamReader &xml, const QStringList &strings)
{
    const auto type = xml.attributes().value(u"t").toString();
    QString value;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"v")
            value = xml.readElementText();
        else if (xml.name() == u"is")
            value = stringElement(xml);
        else
            xml.skipCurrentElement();
    }
    if (type == QStringLiteral("s")) {
        bool valid = false;
        const int index = value.toInt(&valid);
        return valid ? strings.value(index) : QString{};
    }
    if (type == QStringLiteral("b"))
        return value == QStringLiteral("1") ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
    return value;
}

QVariantMap sheetPreview(const QByteArray &contents, const QStringList &strings, const QString &name)
{
    QXmlStreamReader xml(contents);
    QList<QList<QString>> rows;
    int columns = 0;
    bool clipped = false;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != u"sheetData")
            continue;
        int nextRow = 1;
        while (xml.readNextStartElement()) {
            if (xml.name() != u"row") {
                xml.skipCurrentElement();
                continue;
            }
            const int explicitRow = xml.attributes().value(u"r").toInt();
            const int row = explicitRow > 0 ? explicitRow : nextRow;
            if (row > maxRows) {
                clipped = true;
                xml.skipCurrentElement();
                continue;
            }
            if (rows.size() < row)
                rows.resize(row);
            auto &cells = rows[row - 1];
            int nextColumn = 0;
            while (xml.readNextStartElement()) {
                if (xml.name() != u"c") {
                    xml.skipCurrentElement();
                    continue;
                }
                const int explicitColumn = cellColumn(xml.attributes().value(u"r"));
                const int column = explicitColumn >= 0 ? explicitColumn : nextColumn;
                nextColumn = column + 1;
                if (column >= maxColumns) {
                    clipped = true;
                    xml.skipCurrentElement();
                    continue;
                }
                const QString value = cellValue(xml, strings);
                if (value.isEmpty())
                    continue;
                if (cells.size() <= column)
                    cells.resize(column + 1);
                clipped |= value.size() > maxCellCharacters;
                cells[column] = value.left(maxCellCharacters);
                columns = qMax(columns, column + 1);
            }
            nextRow = row + 1;
        }
    }
    if (xml.hasError())
        return {};
    QString html;
    if (columns == 0) {
        columns = 1;
        rows = {{QObject::tr("工作表为空")}};
    }
    for (const auto &cells : rows) {
        html += QStringLiteral("<tr>");
        for (int column = 0; column < columns; ++column) {
            auto value = cells.value(column).toHtmlEscaped();
            value.replace(u'\n', QStringLiteral("<br>"));
            html += QStringLiteral("<td>") + (value.isEmpty() ? QStringLiteral("&nbsp;") : value) + QStringLiteral("</td>");
        }
        html += QStringLiteral("</tr>");
    }
    return {{QStringLiteral("format"), QStringLiteral("sheet")},
            {QStringLiteral("body"), html},
            {QStringLiteral("sheet"), name}, {QStringLiteral("clipped"), clipped}};
}

QVariantMap workbookPreview(const QString &path)
{
    ComApartment apartment;
    if (FAILED(apartment.result))
        return {};
    ComPtr<IOpcFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IOpcPackage> package;
    ComPtr<IOpcPartSet> parts;
    ComPtr<IOpcRelationshipSet> relationships;
    if (FAILED(CoCreateInstance(__uuidof(OpcFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
        || FAILED(factory->CreateStreamOnFile(QDir::toNativeSeparators(path).toStdWString().c_str(), OPC_STREAM_IO_READ, nullptr, FILE_ATTRIBUTE_NORMAL, &stream))
        || FAILED(factory->ReadPackageFromStream(stream.Get(), OPC_CACHE_ON_ACCESS, &package))
        || FAILED(package->GetPartSet(&parts)) || FAILED(package->GetRelationshipSet(&relationships)))
        return {};

    auto workbook = partForType(parts.Get(), relationships.Get(), L"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument");
    if (!workbook)
        workbook = partForType(parts.Get(), relationships.Get(), L"http://purl.oclc.org/ooxml/officeDocument/relationships/officeDocument");
    if (!workbook || FAILED(workbook->GetRelationshipSet(relationships.ReleaseAndGetAddressOf())))
        return {};
    auto shared = partForType(parts.Get(), relationships.Get(), L"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings");
    if (!shared)
        shared = partForType(parts.Get(), relationships.Get(), L"http://purl.oclc.org/ooxml/officeDocument/relationships/sharedStrings");
    const QStringList strings = sharedStrings(partContents(shared.Get()));
    QXmlStreamReader xml(partContents(workbook.Get()));
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != u"sheet")
            continue;
        const auto attributes = xml.attributes();
        QString relationshipId;
        for (const auto &attribute : attributes)
            if (attribute.name() == u"id")
                relationshipId = attribute.value().toString();
        ComPtr<IOpcRelationship> relationship;
        if (relationshipId.isEmpty() || FAILED(relationships->GetRelationship(relationshipId.toStdWString().c_str(), &relationship)))
            continue;
        const auto worksheet = partForRelationship(parts.Get(), relationship.Get());
        LPWSTR contentType = nullptr;
        if (!worksheet || FAILED(worksheet->GetContentType(&contentType)))
            continue;
        const bool isWorksheet = QString::fromWCharArray(contentType).endsWith(QStringLiteral(".worksheet+xml"));
        CoTaskMemFree(contentType);
        if (isWorksheet)
            return sheetPreview(partContents(worksheet.Get()), strings, attributes.value(u"name").toString());
    }
    return {};
}

QVariantMap readDocument(const QUrl &url)
{
    if (!url.isLocalFile())
        return {};
    const QString path = url.toLocalFile();
    const QFileInfo info(path);
    if (!info.isFile())
        return {};
    if (info.suffix().compare(QStringLiteral("xlsx"), Qt::CaseInsensitive) == 0)
        return info.size() <= maxWorkbookBytes ? workbookPreview(path) : QVariantMap{};

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QByteArray bytes = file.read(maxTextBytes + 1);
    const bool clipped = bytes.size() > maxTextBytes;
    bytes.truncate(qMin(bytes.size(), maxTextBytes));
    if (file.error() != QFileDevice::NoError)
        return {};
    const auto encoding = QStringConverter::encodingForData(bytes).value_or(QStringConverter::Utf8);
    if (encoding == QStringConverter::Utf8 && bytes.contains('\0'))
        return {};
    QStringDecoder decoder(encoding);
    const QString body = decoder(bytes);
    if (decoder.hasError())
        return {};
    return {{QStringLiteral("format"), QStringLiteral("text")}, {QStringLiteral("body"), body},
            {QStringLiteral("clipped"), clipped}};
}
}

void FinderHost::requestDocument(const QUrl &url, QObject *receiver, int revision)
{
    if (!receiver)
        return;
    auto *watcher = new QFutureWatcher<QVariantMap>(receiver);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, receiver, [receiver, watcher, revision] {
        const QVariant result(watcher->result());
        watcher->deleteLater();
        QMetaObject::invokeMethod(receiver, "acceptDocument", Q_ARG(QVariant, QVariant(revision)), Q_ARG(QVariant, result));
    });
    watcher->setFuture(QtConcurrent::run([url] { return readDocument(url); }));
}
