#include "rendering/svgglyph.h"

#include <QBuffer>
#include <QCache>
#include <QCryptographicHash>
#include <QHash>
#include <QImageReader>
#include <QLineF>
#include <QMap>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPixmap>
#include <QRegularExpression>
#include <QSet>
#include <QtSvg/QSvgRenderer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtEndian>
#include <QtNetwork/private/qdecompresshelper_p.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace SvgGlyph {
namespace {
constexpr qsizetype maxDocumentBytes = 1024 * 1024;
constexpr auto svgNamespace = "http://www.w3.org/2000/svg";
constexpr auto xlinkNamespace = "http://www.w3.org/1999/xlink";

quint16 word(QByteArrayView bytes, qsizetype at)
{
    return qFromBigEndian<quint16>(bytes.data() + at);
}

quint32 longWord(QByteArrayView bytes, qsizetype at)
{
    return qFromBigEndian<quint32>(bytes.data() + at);
}

FontGlyphImage::Status documentForGlyph(QByteArrayView table, quint32 glyph, QByteArrayView& document)
{
    if (table.size() < 10 || word(table, 0) != 0 || longWord(table, 6))
        return FontGlyphImage::Unsupported;
    const qsizetype index = longWord(table, 2);
    if (index < 10 || index > table.size() - 2)
        return FontGlyphImage::Unsupported;
    const auto list = table.sliced(index);
    const qsizetype count = word(list, 0);
    const qsizetype indexEnd = 2 + count * 12;
    if (indexEnd > list.size())
        return FontGlyphImage::Unsupported;

    qsizetype lo = 0;
    qsizetype hi = count;
    while (lo < hi) {
        const auto mid = lo + (hi - lo) / 2;
        if (word(list, 2 + mid * 12 + 2) < glyph)
            lo = mid + 1;
        else
            hi = mid;
    }
    const auto record = 2 + lo * 12;
    if (lo == count || word(list, record) > glyph)
        return FontGlyphImage::Missing;
    const qsizetype start = longWord(list, record + 4);
    const qsizetype length = longWord(list, record + 8);
    if (start < indexEnd || start > list.size() || !length || length > maxDocumentBytes
        || length > list.size() - start)
        return FontGlyphImage::Unsupported;
    document = list.sliced(start, length);
    return FontGlyphImage::Rendered;
}

QByteArray decodedDocument(QByteArrayView bytes)
{
    if (!bytes.startsWith(QByteArrayView("\x1f\x8b", 2)))
        return QByteArray::fromRawData(bytes.data(), bytes.size());
    if (bytes.size() < 18 || bytes[2] != '\x08')
        return {};
    const auto size = qFromLittleEndian<quint32>(bytes.data() + bytes.size() - 4);
    if (!size || size > maxDocumentBytes)
        return {};

    QDecompressHelper gzip;
    if (!gzip.setEncoding("gzip"))
        return {};
    gzip.feed(QByteArray::fromRawData(bytes.data(), bytes.size()));
    QByteArray output(size + 1, Qt::Uninitialized);
    qsizetype consumed = 0;
    while (gzip.hasData() && consumed < output.size()) {
        const auto next = gzip.read(output.data() + consumed, output.size() - consumed);
        if (next <= 0)
            break;
        consumed += next;
    }
    if (!gzip.isValid() || consumed != size)
        return {};
    output.resize(size);
    return output;
}

QColor paletteColor(QByteArrayView palette, qsizetype index)
{
    if (palette.size() < 14 || !word(palette, 4) || index >= word(palette, 2))
        return {};
    const auto record = word(palette, 12) + index;
    const qsizetype at = qsizetype(longWord(palette, 8)) + 4 * record;
    if (record >= word(palette, 6) || at > palette.size() - 4)
        return {};
    return QColor(quint8(palette[at + 2]), quint8(palette[at + 1]),
                  quint8(palette[at]), quint8(palette[at + 3]));
}

bool sanitizedPaint(QString& value, QByteArrayView palette, QColor* paintColor = nullptr)
{
    static const QRegularExpression variable(
        QStringLiteral(R"(var\(\s*--color([0-9]+)\s*(?:,\s*([^()]+|(?:rgb|rgba)\([^()]+\)))?\s*\))"),
        QRegularExpression::CaseInsensitiveOption);
    QString replaced;
    qsizetype start = 0;
    auto matches = variable.globalMatch(value);
    while (matches.hasNext()) {
        const auto match = matches.next();
        bool valid = false;
        const auto slot = match.capturedView(1).toUShort(&valid);
        const auto color = valid ? paletteColor(palette, slot) : QColor();
        QString fallback = match.captured(2).trimmed();
        if (fallback.isEmpty())
            fallback = QStringLiteral("black");
        replaced += value.sliced(start, match.capturedStart() - start);
        if (color.isValid() && color.alpha() != 255) {
            if (!paintColor || start || match.capturedLength() != value.trimmed().size())
                return false;
            *paintColor = color;
        }
        replaced += color.isValid() ? color.name() : fallback;
        start = match.capturedEnd();
    }
    if (start)
        value = replaced + value.sliced(start);
    if (value.contains(u'\\') || value.contains(u'@') || value.contains(QStringLiteral("/*"))
        || value.contains(QStringLiteral("var("), Qt::CaseInsensitive))
        return false;
    static const QRegularExpression localUrl(QStringLiteral(R"(url\(\s*#[\w.:-]+\s*\))"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (value.contains(QStringLiteral("clip-path"), Qt::CaseInsensitive)
        || value.contains(QStringLiteral("mask:"), Qt::CaseInsensitive))
        return false;
    QString remainder = value;
    remainder.remove(localUrl);
    return !remainder.contains(QStringLiteral("url"), Qt::CaseInsensitive);
}

QByteArray imageSignature(const QImage& pixels)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const int size[] = {pixels.width(), pixels.height()};
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(size), sizeof(size)));
    for (int y = 0; y < pixels.height(); ++y)
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(pixels.constScanLine(y)), pixels.width() * 4));
    return hash.result();
}

QImage embeddedImage(QStringView value, qint64 remainingPixels)
{
    const bool png = value.startsWith(u"data:image/png;base64,");
    if (!png && !value.startsWith(u"data:image/jpeg;base64,"))
        return {};
    const QByteArray bytes = QByteArray::fromBase64(value.sliced(png ? 22 : 23).toLatin1());
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, png ? "png" : "jpeg");
    const QSize size = reader.size();
    const qint64 pixels = qint64(size.width()) * size.height();
    if (size.isEmpty() || size.width() > 2048 || size.height() > 2048
        || pixels > 1024 * 1024 || pixels > remainingPixels)
        return {};
    const auto image = reader.read();
    if (image.size() != size)
        return {};
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

struct ClipDefinition {
    QByteArray xml;
    bool objectBounds = false;
};

struct MaskDefinition {
    QRectF region;
    bool objectRegion = true;
    bool objectContent = false;
    bool luminance = true;
};

std::optional<MaskDefinition> readMask(const QXmlStreamAttributes& attributes)
{
    MaskDefinition result;
    const auto units = attributes.value(u"maskUnits");
    const auto content = attributes.value(u"maskContentUnits");
    const auto type = attributes.value(u"mask-type");
    if ((!units.isEmpty() && units != u"objectBoundingBox" && units != u"userSpaceOnUse")
        || (!content.isEmpty() && content != u"objectBoundingBox" && content != u"userSpaceOnUse")
        || (!type.isEmpty() && type != u"alpha" && type != u"luminance"))
        return std::nullopt;
    result.objectRegion = units != u"userSpaceOnUse";
    result.objectContent = content == u"objectBoundingBox";
    result.luminance = type != u"alpha";

    const auto length = [&](QStringView key, qreal initial) -> std::optional<qreal> {
        auto value = attributes.value(key).trimmed();
        if (value.isEmpty())
            return result.objectRegion ? std::optional<qreal>(initial) : std::nullopt;
        const bool percentage = value.endsWith(u'%');
        if (percentage && !result.objectRegion)
            return std::nullopt;
        if (percentage)
            value.chop(1);
        bool ok = false;
        const qreal number = value.toDouble(&ok);
        return ok && std::isfinite(number) && qAbs(number) <= (1 << 20)
            ? std::optional<qreal>(percentage ? number / 100 : number) : std::nullopt;
    };
    const auto x = length(u"x", -.1);
    const auto y = length(u"y", -.1);
    const auto width = length(u"width", 1.2);
    const auto height = length(u"height", 1.2);
    if (!x || !y || !width || !height || *width < 0 || *height < 0)
        return std::nullopt;
    result.region = QRectF(*x, *y, *width, *height);
    return result;
}

struct Document {
    QByteArray xml;
    QTransform viewport;
    QString element;
    bool styled = false;
    QHash<QString, QImage> images;
    QMap<QString, ClipDefinition> clips;
    QStringList clipReferences;
    QMap<QString, MaskDefinition> masks;
    QStringList maskReferences;
};

QTransform fitViewBox(const QRectF& source, const QRectF& target, QStringView align, bool slice)
{
    qreal sx = target.width() / source.width();
    qreal sy = target.height() / source.height();
    qreal x = target.x();
    qreal y = target.y();
    if (align != u"none") {
        sx = sy = slice ? qMax(sx, sy) : qMin(sx, sy);
        const qreal spareX = target.width() - sx * source.width();
        const qreal spareY = target.height() - sy * source.height();
        if (!align.startsWith(u"xMin"))
            x += align.startsWith(u"xMax") ? spareX : spareX / 2;
        if (!align.endsWith(u"YMin"))
            y += align.endsWith(u"YMax") ? spareY : spareY / 2;
    }
    return QTransform(sx, 0, 0, sy, x - sx * source.x(), y - sy * source.y());
}

bool readViewport(const QXmlStreamAttributes& root, qreal em, QTransform& transform)
{
    const auto dimension = [em](QStringView value) {
        if (value.isEmpty())
            return em;
        const bool percent = value.endsWith(u'%');
        const bool pixels = value.endsWith(u"px");
        bool ok = false;
        const qreal number = value.first(value.size() - (percent ? 1 : pixels ? 2 : 0)).toDouble(&ok);
        return ok && std::isfinite(number) && number > 0 ? (percent ? em * number / 100 : number) : qreal(0);
    };
    const qreal width = dimension(root.value(u"width"));
    const qreal height = dimension(root.value(u"height"));
    if (width <= 0 || height <= 0)
        return false;
    const auto box = root.value(u"viewBox");
    if (box.isEmpty()) {
        transform.scale(width / em, height / em);
        return true;
    }

    static const QRegularExpression separators(QStringLiteral("[,\\s]+"));
    const auto values = box.toString().trimmed().split(separators);
    if (values.size() != 4)
        return false;
    qreal coordinates[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        coordinates[i] = values[i].toDouble(&ok);
        if (!ok || !std::isfinite(coordinates[i]) || qAbs(coordinates[i]) > (1 << 24))
            return false;
    }
    if (coordinates[2] <= 0 || coordinates[3] <= 0)
        return false;
    auto aspect = root.value(u"preserveAspectRatio").toString().trimmed().split(separators);
    if (aspect.value(0) == QStringLiteral("defer"))
        aspect.removeFirst();
    transform = fitViewBox(QRectF(coordinates[0], coordinates[1], coordinates[2], coordinates[3]),
                           QRectF(0, 0, width, height), aspect.value(0), aspect.value(1) == QStringLiteral("slice"));
    return true;
}

ClipDefinition readClipPath(QXmlStreamReader& reader, int& count)
{
    const auto units = reader.attributes().value(u"clipPathUnits");
    const bool objectBounds = units == u"objectBoundingBox";
    if (!units.isEmpty() && units != u"userSpaceOnUse" && !objectBounds)
        return {};
    QByteArray xml;
    QXmlStreamWriter writer(&xml);
    writer.writeStartElement(QStringLiteral("svg"));
    writer.writeDefaultNamespace(QLatin1StringView(svgNamespace));
    writer.writeAttribute(QStringLiteral("fill"), QStringLiteral("white"));
    writer.writeStartElement(QStringLiteral("g"));

    static const QSet<QString> shapes{QStringLiteral("g"), QStringLiteral("path"), QStringLiteral("rect"),
        QStringLiteral("circle"), QStringLiteral("ellipse"), QStringLiteral("line"),
        QStringLiteral("polygon"), QStringLiteral("polyline")};
    static const QSet<QString> geometry{QStringLiteral("d"), QStringLiteral("points"), QStringLiteral("x"),
        QStringLiteral("y"), QStringLiteral("width"), QStringLiteral("height"), QStringLiteral("x1"),
        QStringLiteral("y1"), QStringLiteral("x2"), QStringLiteral("y2"), QStringLiteral("cx"),
        QStringLiteral("cy"), QStringLiteral("r"), QStringLiteral("rx"), QStringLiteral("ry")};
    const auto writeAttributes = [&](bool container) {
        for (const auto& attribute : reader.attributes()) {
            const auto field = attribute.name();
            if (!attribute.namespaceUri().isEmpty())
                return false;
            if (field == u"clip-rule") {
                if (attribute.value() != u"evenodd" && attribute.value() != u"nonzero")
                    return false;
                writer.writeAttribute(QStringLiteral("fill-rule"), attribute.value().toString());
            } else if (field == u"transform" || field == u"visibility" || field == u"display") {
                writer.writeAttribute(field.toString(), attribute.value().toString());
            } else if (!container && geometry.contains(field.toString())) {
                const auto value = attribute.value().trimmed();
                if (objectBounds && field != u"d" && field != u"points" && value.endsWith(u'%')) {
                    bool ok = false;
                    const qreal percentage = value.chopped(1).toDouble(&ok);
                    if (!ok || !std::isfinite(percentage))
                        return false;
                    writer.writeAttribute(field.toString(), QString::number(percentage / 100, 'g', 17));
                } else {
                    writer.writeAttribute(field.toString(), value.toString());
                }
            } else if (field == u"clip-path" || field == u"style" || field == u"class") {
                return false;
            }
        }
        return true;
    };
    if (!writeAttributes(true))
        return {};
    int depth = 1;
    while (!reader.atEnd()) {
        switch (reader.readNext()) {
        case QXmlStreamReader::StartElement: {
            const auto name = reader.name().toString();
            if (++count > 4096 || ++depth > 32 || !shapes.contains(name)
                || (!reader.namespaceUri().isEmpty() && reader.namespaceUri() != QLatin1StringView(svgNamespace)))
                return {};
            writer.writeStartElement(name);
            if (!writeAttributes(name == QStringLiteral("g")))
                return {};
            break;
        }
        case QXmlStreamReader::EndElement:
            writer.writeEndElement();
            if (--depth == 0) {
                writer.writeEndElement();
                return writer.hasError() ? ClipDefinition{} : ClipDefinition{std::move(xml), objectBounds};
            }
            break;
        case QXmlStreamReader::DTD:
        case QXmlStreamReader::EntityReference:
            return {};
        default:
            break;
        }
    }
    return {};
}

Document prepare(const QByteArray& bytes, const QString& id, qreal em, const QColor& foreground,
                 QByteArrayView palette)
{
    static const QSet<QString> allowed{
        QStringLiteral("circle"), QStringLiteral("defs"),
        QStringLiteral("ellipse"), QStringLiteral("g"), QStringLiteral("image"), QStringLiteral("line"),
        QStringLiteral("linearGradient"), QStringLiteral("path"), QStringLiteral("polygon"),
        QStringLiteral("polyline"), QStringLiteral("radialGradient"), QStringLiteral("rect"),
        QStringLiteral("stop"), QStringLiteral("style"), QStringLiteral("use")
    };
    static const QSet<QString> ignored{
        QStringLiteral("a"), QStringLiteral("animate"), QStringLiteral("animateColor"),
        QStringLiteral("animateMotion"), QStringLiteral("animateTransform"), QStringLiteral("desc"),
        QStringLiteral("foreignObject"), QStringLiteral("font"), QStringLiteral("metadata"),
        QStringLiteral("script"), QStringLiteral("set"), QStringLiteral("switch"),
        QStringLiteral("text"), QStringLiteral("title"), QStringLiteral("view")
    };
    QXmlStreamReader reader(bytes);
    Document result;
    QXmlStreamWriter writer(&result.xml);
    QSet<QString> ids;
    QSet<QString> linkTargets;
    QStringList elements;
    bool rootIsGlyph = false;
    bool rootClosed = false;
    bool transformedRoot = false;
    int count = 0;
    int skipped = 0;
    qint64 imagePixels = 4 * 1024 * 1024;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        switch (token) {
        case QXmlStreamReader::StartElement: {
            const auto name = reader.name().toString();
            if (++count > 4096 || elements.size() + skipped >= 48)
                return {};
            if (skipped || ignored.contains(name)) {
                if (elements.isEmpty())
                    return {};
                ++skipped;
                break;
            }
            const bool root = elements.isEmpty();
            const auto attributes = reader.attributes();
            const auto elementId = attributes.value(u"id").toString();
            if (!root && name == QStringLiteral("clipPath")
                && (elements.size() == 1 || (elements.size() == 2 && elements.back() == QStringLiteral("defs")))) {
                if (elementId.isEmpty() || ids.contains(elementId) || elementId == id
                    || (!reader.namespaceUri().isEmpty() && reader.namespaceUri() != QLatin1StringView(svgNamespace)))
                    return {};
                auto clip = readClipPath(reader, count);
                if (clip.xml.isEmpty())
                    return {};
                ids.insert(elementId);
                result.clips.insert(elementId, std::move(clip));
                break;
            }
            const bool maskDefinition = name == QStringLiteral("mask") && elements.size() == 2
                && elements.back() == QStringLiteral("defs");
            if ((reader.namespaceUri() != QLatin1StringView(svgNamespace) && !reader.namespaceUri().isEmpty())
                || (root ? (name != QStringLiteral("svg") || rootClosed) : !maskDefinition && !allowed.contains(name)))
                return {};
            result.styled |= name == QStringLiteral("style");
            if (!elementId.isEmpty() && ids.contains(elementId))
                return {};
            if (!elementId.isEmpty())
                ids.insert(elementId);
            if (maskDefinition) {
                const auto mask = readMask(attributes);
                if (!mask || elementId.isEmpty() || elementId == id || attributes.hasAttribute(u"style")
                    || attributes.hasAttribute(u"transform"))
                    return {};
                result.masks.insert(elementId, *mask);
            }
            if (root) {
                if (!readViewport(attributes, em, result.viewport))
                    return {};
                rootIsGlyph = elementId == id;
                transformedRoot = attributes.hasAttribute(u"transform") || attributes.hasAttribute(u"style");
                writer.writeStartElement(QStringLiteral("svg"));
                writer.writeDefaultNamespace(QLatin1StringView(svgNamespace));
                writer.writeNamespace(QLatin1StringView(xlinkNamespace), QStringLiteral("xlink"));
                if (!attributes.hasAttribute(u"color")) {
                    writer.writeAttribute(QStringLiteral("color"), foreground.name());
                    if (foreground.alpha() != 255 && !attributes.hasAttribute(u"color-opacity"))
                        writer.writeAttribute(QStringLiteral("color-opacity"), QString::number(foreground.alphaF()));
                }
            } else {
                // QtSvg resolves the mask's children as a hidden, addressable group.
                writer.writeStartElement(maskDefinition ? QStringLiteral("g") : name);
            }
            QMap<QString, qreal> paletteOpacity;
            for (const auto& attribute : attributes) {
                const auto field = attribute.name();
                QString value = attribute.value().toString();
                if (field.startsWith(u"on", Qt::CaseInsensitive) || (root && (field == u"overflow" || field == u"clip")))
                    continue;
                if (maskDefinition && (field == u"x" || field == u"y" || field == u"width"
                    || field == u"height" || field == u"maskUnits" || field == u"maskContentUnits"
                    || field == u"mask-type"))
                    continue;
                if (field == u"clip-path" || field == u"mask") {
                    if (value.trimmed() == QStringLiteral("none"))
                        continue;
                    static const QRegularExpression localClip(QStringLiteral(R"(^url\(\s*#([\w.:-]+)\s*\)$)"));
                    const auto reference = localClip.match(value.trimmed());
                    if (!attribute.namespaceUri().isEmpty() || !reference.hasMatch() || transformedRoot
                        || (!root && (elements.size() != 1 || elementId != id
                                     || attributes.hasAttribute(u"transform") || attributes.hasAttribute(u"style"))))
                        return {};
                    auto& references = field == u"mask" ? result.maskReferences : result.clipReferences;
                    references.append(reference.captured(1));
                    continue;
                }
                if (field == u"clip")
                    return {};
                if (root && (field == u"viewBox" || field == u"preserveAspectRatio" || field == u"width"
                    || field == u"height" || field == u"x" || field == u"y"))
                    continue;
                if (field == u"href") {
                    if (name == QStringLiteral("image")) {
                        auto image = result.images.constFind(value);
                        if (image == result.images.cend()) {
                            auto decoded = embeddedImage(value, imagePixels);
                            if (decoded.isNull())
                                return {};
                            image = result.images.insert(value, std::move(decoded));
                        }
                        imagePixels -= qint64(image->width()) * image->height();
                        if (imagePixels < 0)
                            return {};
                    } else {
                        if (!value.startsWith(u'#'))
                            return {};
                        linkTargets.insert(value.sliced(1));
                    }
                    writer.writeAttribute(QStringLiteral("xlink:href"), value);
                } else {
                    const bool isColor = field == u"fill" || field == u"stroke" || field == u"color"
                        || field == u"stop-color";
                    QColor paintColor;
                    if (!attribute.namespaceUri().isEmpty()
                        || !sanitizedPaint(value, palette, isColor ? &paintColor : nullptr))
                        return {};
                    if (paintColor.isValid()) {
                        const auto opacityKey = field == u"stop-color" ? QStringLiteral("stop-opacity")
                            : field.toString() + QStringLiteral("-opacity");
                        paletteOpacity.insert(opacityKey, paintColor.alphaF());
                    }
                    if (field != u"fill-opacity" && field != u"stroke-opacity" && field != u"stop-opacity"
                        && field != u"color-opacity")
                        writer.writeAttribute(field.toString(), value);
                }
            }
            static const QStringList opacityAttributes{QStringLiteral("fill-opacity"), QStringLiteral("stroke-opacity"),
                                                        QStringLiteral("stop-opacity"), QStringLiteral("color-opacity")};
            for (const auto& key : opacityAttributes) {
                const auto value = attributes.value(key);
                const auto alpha = paletteOpacity.constFind(key);
                if (alpha != paletteOpacity.cend()) {
                    bool ok = false;
                    const qreal opacity = value.toDouble(&ok);
                    if (!ok && !value.isEmpty())
                        return {};
                    writer.writeAttribute(key, QString::number(*alpha * (ok ? qBound(0., opacity, 1.) : 1.)));
                } else if (attributes.hasAttribute(key)) {
                    writer.writeAttribute(key, value.toString());
                }
            }
            if (root && !rootIsGlyph)
                writer.writeStartElement(QStringLiteral("defs"));
            elements.append(name);
            break;
        }
        case QXmlStreamReader::EndElement:
            if (skipped) {
                --skipped;
            } else if (!elements.isEmpty()) {
                elements.removeLast();
                if (elements.isEmpty()) {
                    rootClosed = true;
                    if (!ids.contains(id))
                        return {};
                    if (!rootIsGlyph) {
                        writer.writeEndElement();
                        result.element = QStringLiteral("macdows-font-glyph");
                        while (ids.contains(result.element))
                            result.element += u'_';
                        writer.writeStartElement(QStringLiteral("use"));
                        writer.writeAttribute(QStringLiteral("id"), result.element);
                        writer.writeAttribute(QStringLiteral("xlink:href"), QStringLiteral("#") + id);
                        writer.writeEndElement();
                    }
                }
                writer.writeEndElement();
            }
            break;
        case QXmlStreamReader::Characters:
            if (!skipped && !elements.isEmpty() && elements.back() == QStringLiteral("style")) {
                QString css = reader.text().toString();
                if (!sanitizedPaint(css, palette))
                    return {};
                writer.writeCharacters(css);
            }
            break;
        case QXmlStreamReader::DTD:
        case QXmlStreamReader::EntityReference:
            return {};
        default:
            break;
        }
    }
    if (!rootClosed || reader.hasError() || writer.hasError())
        return {};
    for (const auto& reference : std::as_const(result.clipReferences)) {
        if (result.styled || !result.clips.contains(reference))
            return {};
    }
    for (auto mask = result.masks.cbegin(); mask != result.masks.cend(); ++mask) {
        if (linkTargets.contains(mask.key()))
            return {};
    }
    for (const auto& reference : std::as_const(result.maskReferences)) {
        if (result.styled || !result.masks.contains(reference))
            return {};
    }
    return result;
}

int scaleChannel(int value, int alpha)
{
    const int product = value * alpha;
    return (product + (product >> 8) + 128) >> 8;
}

QRgb scalePixel(QRgb pixel, int alpha)
{
    return qRgba(scaleChannel(qRed(pixel), alpha), scaleChannel(qGreen(pixel), alpha),
                 scaleChannel(qBlue(pixel), alpha), scaleChannel(qAlpha(pixel), alpha));
}

QRgb sourceOver(QRgb source, QRgb target, int coverage)
{
    if (coverage == 255 && qAlpha(source) == 255)
        return source;
    const int alpha = scaleChannel(qAlpha(source), coverage);
    if (!alpha)
        return target;
    const int remaining = 255 - alpha;
    return qRgba(scaleChannel(qRed(source), coverage) + scaleChannel(qRed(target), remaining),
                 scaleChannel(qGreen(source), coverage) + scaleChannel(qGreen(target), remaining),
                 scaleChannel(qBlue(source), coverage) + scaleChannel(qBlue(target), remaining),
                 alpha + scaleChannel(qAlpha(target), remaining));
}

class Gradient
{
public:
    Gradient(const QGradient& gradient, const QTransform& inverse)
        : m_inverse(inverse), m_stops(gradient.stops()), m_spread(gradient.spread()),
          m_premultiplied(gradient.interpolationMode() == QGradient::ColorInterpolation)
    {
        if (gradient.type() == QGradient::LinearGradient) {
            const auto& linear = static_cast<const QLinearGradient&>(gradient);
            m_origin = linear.start();
            const auto axis = linear.finalStop() - m_origin;
            const qreal lengthSquared = QPointF::dotProduct(axis, axis);
            if (lengthSquared)
                m_axis = axis / lengthSquared;
        } else {
            const auto& radial = static_cast<const QRadialGradient&>(gradient);
            m_radial = true;
            m_origin = radial.focalPoint();
            m_axis = radial.center() - m_origin;
            m_startRadius = radial.focalRadius();
            m_radiusChange = radial.centerRadius() - m_startRadius;
            m_quadratic = QPointF::dotProduct(m_axis, m_axis) - m_radiusChange * m_radiusChange;
        }
    }

    QRgb at(const QPointF& device) const;

private:
    std::optional<qreal> parameter(const QPointF& point) const;

    QTransform m_inverse;
    QGradientStops m_stops;
    QGradient::Spread m_spread;
    bool m_premultiplied;
    bool m_radial = false;
    QPointF m_origin, m_axis;
    qreal m_startRadius = 0, m_radiusChange = 0, m_quadratic = 0;
};

std::optional<qreal> Gradient::parameter(const QPointF& point) const
{
    const qreal projection = QPointF::dotProduct(point, m_axis);
    if (!m_radial)
        return projection;
    const qreal linear = -2 * (projection + m_startRadius * m_radiusChange);
    const qreal constant = QPointF::dotProduct(point, point) - m_startRadius * m_startRadius;
    if (m_quadratic == 0) {
        if (linear == 0)
            return constant == 0 ? std::optional<qreal>(0) : std::nullopt;
        const qreal t = -constant / linear;
        return m_startRadius + t * m_radiusChange >= 0 ? std::optional<qreal>(t) : std::nullopt;
    }
    const qreal discriminant = linear * linear - 4 * m_quadratic * constant;
    if (discriminant < 0)
        return {};
    const qreal root = std::sqrt(discriminant);
    const qreal left = (-linear - root) / (2 * m_quadratic);
    const qreal right = (-linear + root) / (2 * m_quadratic);
    const qreal outer = qMax(left, right);
    if (m_startRadius + outer * m_radiusChange >= 0)
        return outer;
    const qreal inner = qMin(left, right);
    return m_startRadius + inner * m_radiusChange >= 0 ? std::optional<qreal>(inner) : std::nullopt;
}

QRgb Gradient::at(const QPointF& device) const
{
    const auto t = parameter(m_inverse.map(device) - m_origin);
    if (!t || !std::isfinite(*t) || m_stops.isEmpty())
        return 0;
    qreal position = *t;
    if (m_spread == QGradient::RepeatSpread)
        position -= std::floor(position);
    else if (m_spread == QGradient::ReflectSpread)
        position = 1 - std::abs(std::fmod(std::abs(position), 2.) - 1);

    const auto right = std::upper_bound(m_stops.cbegin(), m_stops.cend(), position,
                                       [](qreal value, const QGradientStop& stop) { return value < stop.first; });
    if (right == m_stops.cbegin())
        return qPremultiply(right->second.rgba());
    if (right == m_stops.cend())
        return qPremultiply(m_stops.back().second.rgba());
    const auto left = right - 1;
    const qreal weight = (position - left->first) / (right->first - left->first);
    const QRgb a = m_premultiplied ? qPremultiply(left->second.rgba()) : left->second.rgba();
    const QRgb b = m_premultiplied ? qPremultiply(right->second.rgba()) : right->second.rgba();
    const auto mix = [weight](int x, int y) { return qRound(x + weight * (y - x)); };
    const auto mixed = qRgba(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)),
                             mix(qBlue(a), qBlue(b)), mix(qAlpha(a), qAlpha(b)));
    return m_premultiplied ? mixed : qPremultiply(mixed);
}

// Consume vector geometry and paint parameters without using QPainter rasterization.
class VectorEngine final : public QPaintEngine
{
public:
    VectorEngine(QImage& target, ScanOutline scan, bool aliased, const QSet<QByteArray>& images,
                 QPainterPath* clipGeometry, const QPainterPath* clip, QRectF* objectBounds)
        : QPaintEngine(AllFeatures), m_target(target), m_scan(scan), m_images(images),
          m_clipGeometry(clipGeometry), m_clip(clip), m_objectBounds(objectBounds), m_aliased(aliased) {}

    bool begin(QPaintDevice*) override { return true; }
    bool end() override;
    bool clippedGeometry() const { return m_clippedGeometry; }
    Type type() const override { return User; }
    bool succeeded() const { return m_succeeded; }
    void updateState(const QPaintEngineState& state) override;
    void drawPath(const QPainterPath& path) override;
    void drawRects(const QRectF* rects, int count) override;
    void drawEllipse(const QRectF& rect) override;
    void drawPolygon(const QPointF* points, int count, PolygonDrawMode mode) override;
    void drawPixmap(const QRectF& target, const QPixmap& pixmap, const QRectF& source) override;
    void drawImage(const QRectF& target, const QImage& image, const QRectF& source,
                   Qt::ImageConversionFlags) override;
    void drawTextItem(const QPointF&, const QTextItem&) override { m_succeeded = false; }
    void paintImage(const QRectF& target, const QImage& pixels, const QRectF& source,
                    const QTransform& transform, qreal opacity, bool smooth);

private:
    void paint(const QPainterPath& path, const QBrush& brush, const QTransform& transform);

    void drawVector(const QPainterPath& path, const QBrush& brush, const QTransform& transform,
                    qreal opacity, const QPainterPath* clip);
    void flushVector(const QPainterPath* clip = nullptr);

    struct PendingVector {
        QPainterPath path;
        QBrush brush;
        QTransform transform;
        qreal opacity;
    };
    std::optional<PendingVector> m_pending;
    QImage& m_target;
    ScanOutline m_scan;
    const QSet<QByteArray>& m_images;
    QPainterPath* m_clipGeometry;
    const QPainterPath* m_clip;
    QRectF* m_objectBounds;
    bool m_multipleOperations = false;
    bool m_clippedGeometry = false;
    QCache<qint64, QImage> m_decoded{4 * 1024 * 1024};
    QTransform m_transform;
    QBrush m_brush;
    QPen m_pen;
    qreal m_opacity = 1;
    qsizetype m_elements = 32768;
    qint64 m_pixels = 8 * 1024 * 1024;
    bool m_aliased;
    bool m_smoothImages = false;
    bool m_supportedState = true;
    bool m_succeeded = true;
};

void VectorEngine::flushVector(const QPainterPath* clip)
{
    if (!m_pending)
        return;
    const auto pending = std::exchange(m_pending, std::nullopt);
    if (m_succeeded)
        drawVector(pending->path, pending->brush, pending->transform, pending->opacity, clip);
}

bool VectorEngine::end()
{
    m_clippedGeometry = m_pending.has_value() && !m_multipleOperations;
    flushVector(m_clippedGeometry ? m_clip : nullptr);
    return m_succeeded;
}

void VectorEngine::updateState(const QPaintEngineState& state)
{
    m_transform = state.transform();
    m_brush = state.brush();
    m_pen = state.pen();
    m_opacity = state.opacity();
    m_smoothImages = state.renderHints().testFlag(QPainter::SmoothPixmapTransform);
    m_supportedState = (!state.painter() || !state.painter()->hasClipping())
        && state.compositionMode() == QPainter::CompositionMode_SourceOver && m_transform.isAffine();
}

bool boundedDashes(const QPainterPath& path, const QPen& pen, qsizetype remaining)
{
    if (pen.style() == Qt::SolidLine)
        return true;
    const auto pattern = pen.dashPattern();
    qreal period = 0;
    for (const qreal dash : pattern) {
        if (!std::isfinite(dash) || dash < 0)
            return false;
        period += dash;
    }
    period *= pen.widthF() > 0 ? pen.widthF() : 1;
    if (!(period > 0) || !std::isfinite(period))
        return false;

    qreal length = 0;
    QPointF previous;
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto element = path.elementAt(i);
        const QPointF point(element.x, element.y);
        if (!element.isMoveTo())
            length += QLineF(previous, point).length();
        previous = point;
    }
    // The control polygon bounds the length of the curve before dashing.
    const qreal segments = (length / period + path.elementCount()) * pattern.size();
    return segments <= remaining;
}

std::optional<QPainterPath> strokeOutline(const QPainterPath& path, const QPen& pen, qsizetype remaining)
{
    if (!boundedDashes(path, pen, remaining))
        return {};
    auto outline = QPainterPathStroker(pen).createStroke(path);
    if (outline.elementCount() > remaining)
        return {};
    return outline;
}

void VectorEngine::drawPath(const QPainterPath& path)
{
    if (!m_succeeded || m_opacity <= 0 || path.isEmpty())
        return;
    m_elements -= path.elementCount();
    if (!m_supportedState || m_elements < 0) {
        m_succeeded = false;
        return;
    }

    if (m_objectBounds) {
        *m_objectBounds |= m_transform.map(path).boundingRect();
        return;
    }
    paint(path, m_brush, m_transform);
    if (m_succeeded && m_pen.style() != Qt::NoPen && m_pen.brush().style() != Qt::NoBrush) {
        const bool cosmetic = m_pen.isCosmetic();
        const auto centerline = cosmetic ? m_transform.map(path) : path;
        const auto outline = strokeOutline(centerline, m_pen, m_elements);
        if (!outline) {
            m_succeeded = false;
            return;
        }
        m_elements -= outline->elementCount();
        paint(*outline, m_pen.brush(), cosmetic ? QTransform() : m_transform);
    }
}

void VectorEngine::drawRects(const QRectF* rects, int count)
{
    for (int i = 0; i < count && m_succeeded; ++i) {
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        path.addRect(rects[i]);
        drawPath(path);
    }
}

void VectorEngine::drawEllipse(const QRectF& rect)
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addEllipse(rect);
    drawPath(path);
}

void VectorEngine::drawPolygon(const QPointF* points, int count, PolygonDrawMode mode)
{
    if (!count || !m_succeeded)
        return;
    if (count > m_elements) {
        m_succeeded = false;
        return;
    }
    QPainterPath path;
    path.setFillRule(mode == OddEvenMode ? Qt::OddEvenFill : Qt::WindingFill);
    path.moveTo(points[0]);
    for (int i = 1; i < count; ++i)
        path.lineTo(points[i]);
    if (mode != PolylineMode) {
        path.closeSubpath();
        drawPath(path);
    } else {
        const QBrush previous = std::exchange(m_brush, Qt::NoBrush);
        drawPath(path);
        m_brush = previous;
    }
}

QRgb sampleImage(const QImage& image, const QPointF& point, bool smooth)
{
    if (!smooth) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(qFloor(point.y())));
        return row[qFloor(point.x())];
    }

    const qreal x = qBound(0., point.x() - .5, qreal(image.width() - 1));
    const qreal y = qBound(0., point.y() - .5, qreal(image.height() - 1));
    const int left = qFloor(x);
    const int top = qFloor(y);
    const int right = qMin(left + 1, image.width() - 1);
    const int bottom = qMin(top + 1, image.height() - 1);
    const auto* first = reinterpret_cast<const QRgb*>(image.constScanLine(top));
    const auto* second = reinterpret_cast<const QRgb*>(image.constScanLine(bottom));
    const qreal u = x - left;
    const qreal v = y - top;
    const auto mix = [u, v](int a, int b, int c, int d) {
        return qRound((a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v);
    };
    const QRgb a = first[left], b = first[right], c = second[left], d = second[right];
    return qRgba(mix(qRed(a), qRed(b), qRed(c), qRed(d)),
                 mix(qGreen(a), qGreen(b), qGreen(c), qGreen(d)),
                 mix(qBlue(a), qBlue(b), qBlue(c), qBlue(d)),
                 mix(qAlpha(a), qAlpha(b), qAlpha(c), qAlpha(d)));
}

void VectorEngine::drawPixmap(const QRectF& target, const QPixmap& pixmap, const QRectF& source)
{
    drawImage(target, pixmap.toImage(), source, Qt::AutoColor);
}

void VectorEngine::drawImage(const QRectF& target, const QImage& image, const QRectF& source,
                             Qt::ImageConversionFlags)
{
    if (!m_succeeded || m_opacity <= 0 || target.isEmpty() || source.isEmpty() || image.isNull())
        return;
    if (!m_supportedState || m_images.isEmpty() || !QRectF(image.rect()).contains(source)
        || image.sizeInBytes() > 8 * 1024 * 1024) {
        m_succeeded = false;
        return;
    }

    const auto key = image.cacheKey();
    const auto* pixels = m_decoded.object(key);
    if (!pixels) {
        auto decoded = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        // QtSvg also submits flattened groups as images. Only images present in
        // the font document belong on the independent path.
        if (decoded.isNull() || !m_images.contains(imageSignature(decoded))) {
            m_succeeded = false;
            return;
        }
        const auto bytes = decoded.sizeInBytes();
        if (bytes > m_decoded.maxCost()) {
            m_succeeded = false;
            return;
        }
        auto* cached = new QImage(std::move(decoded));
        m_decoded.insert(key, cached, bytes);
        pixels = cached;
    }

    paintImage(target, *pixels, source, m_transform, m_opacity, m_smoothImages);
}

void VectorEngine::paintImage(const QRectF& target, const QImage& pixels, const QRectF& source,
                              const QTransform& transform, qreal opacity, bool smooth)
{
    if (!m_succeeded || opacity <= 0 || target.isEmpty() || source.isEmpty())
        return;
    const auto mapped = transform.mapRect(target);
    if (!std::isfinite(mapped.left()) || !std::isfinite(mapped.top())
        || !std::isfinite(mapped.right()) || !std::isfinite(mapped.bottom())) {
        m_succeeded = false;
        return;
    }
    if (m_objectBounds) {
        *m_objectBounds |= mapped;
        return;
    }
    flushVector();
    m_multipleOperations = true;
    if (!m_succeeded)
        return;

    bool invertible = false;
    const auto inverse = transform.inverted(&invertible);
    if (!invertible)
        return;
    const auto area = mapped.intersected(QRectF(m_target.rect())).toAlignedRect();
    if (area.isEmpty())
        return;
    m_pixels -= qint64(area.width()) * area.height();
    if (m_pixels < 0) {
        m_succeeded = false;
        return;
    }

    const qreal sx = source.width() / target.width();
    const qreal sy = source.height() / target.height();
    const qreal lastX = std::nextafter(qreal(pixels.width()), 0.);
    const qreal lastY = std::nextafter(qreal(pixels.height()), 0.);
    const int alpha = qRound(opacity * 255);
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto* dest = reinterpret_cast<QRgb*>(m_target.scanLine(y));
        for (int x = area.left(); x <= area.right(); ++x) {
            const auto point = inverse.map(QPointF(x + .5, y + .5));
            if (!(point.x() >= target.left() && point.x() < target.right()
                  && point.y() >= target.top() && point.y() < target.bottom()))
                continue;
            const QPointF sample(qBound(0., source.x() + (point.x() - target.x()) * sx, lastX),
                                 qBound(0., source.y() + (point.y() - target.y()) * sy, lastY));
            dest[x] = sourceOver(sampleImage(pixels, sample, smooth), dest[x], alpha);
        }
    }
}

void VectorEngine::paint(const QPainterPath& path, const QBrush& brush, const QTransform& transform)
{
    if (brush.style() == Qt::NoBrush)
        return;
    if (m_clip && !m_multipleOperations) {
        if (!m_pending && path.elementCount() <= 4096) {
            m_pending = PendingVector{path, brush, transform, m_opacity};
            return;
        }
        flushVector();
        m_multipleOperations = true;
    }
    if (m_succeeded)
        drawVector(path, brush, transform, m_opacity, nullptr);
}

void VectorEngine::drawVector(const QPainterPath& path, const QBrush& brush, const QTransform& transform,
                              qreal opacity, const QPainterPath* clip)
{
    auto devicePath = transform.map(path);
    const QRectF shape = devicePath.boundingRect();
    constexpr qreal coordinateLimit = 1 << 17; // Within the fixed-point scanner domain.
    if (!(shape.left() >= -coordinateLimit && shape.top() >= -coordinateLimit
          && shape.right() <= coordinateLimit && shape.bottom() <= coordinateLimit)) {
        m_succeeded = false;
        return;
    }
    if (m_clipGeometry) {
        // SVG clips union their child silhouettes, irrespective of each child's fill rule.
        if (m_clipGeometry->elementCount() + devicePath.elementCount() > 4096) {
            m_succeeded = false;
            return;
        }
        *m_clipGeometry = m_clipGeometry->isEmpty() ? devicePath : m_clipGeometry->united(devicePath);
        m_succeeded = m_clipGeometry->elementCount() <= 4096;
        return;
    }
    if (clip && devicePath != *clip)
        devicePath = devicePath.intersected(*clip);
    if (devicePath.elementCount() > 4096 && clip) {
        m_succeeded = false;
        return;
    }
    const QRect area = (clip ? devicePath.boundingRect() : shape).toAlignedRect().intersected(m_target.rect());
    if (area.isEmpty())
        return;
    m_pixels -= qint64(area.width()) * area.height();
    if (m_pixels < 0) {
        m_succeeded = false;
        return;
    }

    std::optional<Gradient> gradient;
    if (const auto* descriptor = brush.gradient()) {
        if (descriptor->type() != QGradient::LinearGradient && descriptor->type() != QGradient::RadialGradient) {
            m_succeeded = false;
            return;
        }
        QTransform source = brush.transform();
        if (descriptor->coordinateMode() != QGradient::LogicalMode) {
            if (descriptor->coordinateMode() == QGradient::StretchToDeviceMode) {
                m_succeeded = false;
                return;
            }
            const auto box = path.boundingRect();
            const QTransform toBox(box.width(), 0, 0, box.height(), box.x(), box.y());
            source = descriptor->coordinateMode() == QGradient::ObjectMode ? source * toBox : toBox * source;
        }
        bool invertible = false;
        const auto inverse = (source * transform).inverted(&invertible);
        if (!invertible) {
            m_succeeded = false;
            return;
        }
        gradient.emplace(*descriptor, inverse);
    } else if (brush.style() != Qt::SolidPattern) {
        m_succeeded = false;
        return;
    }

    const auto mask = m_scan(devicePath, area, m_aliased);
    if (mask.isNull()) {
        m_succeeded = false;
        return;
    }
    const int alpha = qRound(opacity * 255);
    const auto ink = qPremultiply(brush.color().rgba());
    for (int y = 0; y < area.height(); ++y) {
        auto* dest = reinterpret_cast<QRgb*>(m_target.scanLine(area.y() + y)) + area.x();
        const uchar* coverage = mask.constScanLine(y);
        for (int x = 0; x < area.width(); ++x) {
            if (!coverage[x])
                continue;
            const auto source = gradient ? gradient->at(QPointF(area.x() + x + .5, area.y() + y + .5)) : ink;
            dest[x] = sourceOver(source, dest[x], scaleChannel(coverage[x], alpha));
        }
    }
}

class VectorDevice final : public QPaintDevice
{
public:
    VectorDevice(QImage& target, ScanOutline scan, bool aliased, const QSet<QByteArray>& images,
                 QPainterPath* clipGeometry = nullptr, const QPainterPath* clip = nullptr,
                 QRectF* objectBounds = nullptr)
        : m_target(target), m_engine(target, scan, aliased, images, clipGeometry, clip, objectBounds) {}
    QPaintEngine* paintEngine() const override { return &m_engine; }
    bool succeeded() const { return m_engine.succeeded(); }
    bool clippedGeometry() const { return m_engine.clippedGeometry(); }

    void paintImage(const QRectF& target, const QImage& pixels, const QRectF& source,
                    const QTransform& transform, qreal opacity, bool smooth)
    {
        m_engine.paintImage(target, pixels, source, transform, opacity, smooth);
    }

protected:
    int metric(PaintDeviceMetric metric) const override
    {
        switch (metric) {
        case PdmWidth: return m_target.width();
        case PdmHeight: return m_target.height();
        case PdmWidthMM: return qRound(m_target.width() * 25.4 / m_target.logicalDpiX());
        case PdmHeightMM: return qRound(m_target.height() * 25.4 / m_target.logicalDpiY());
        case PdmDepth: return m_target.depth();
        case PdmNumColors: return 0;
        case PdmDpiX: case PdmPhysicalDpiX: return m_target.logicalDpiX();
        case PdmDpiY: case PdmPhysicalDpiY: return m_target.logicalDpiY();
        case PdmDevicePixelRatio: return 1;
        case PdmDevicePixelRatioScaled: return int(devicePixelRatioFScale());
        case PdmDevicePixelRatioF_EncodedA: case PdmDevicePixelRatioF_EncodedB:
            return encodeMetricF(metric, 1);
        }
        return 0;
    }

private:
    const QImage& m_target;
    mutable VectorEngine m_engine;
};


bool applyClipPath(QImage& image, const QPainterPath* clip, ScanOutline scan, bool aliased)
{
    if (!clip)
        return true;
    if (!scan)
        return false;
    const auto mask = scan(*clip, image.rect(), aliased);
    if (mask.isNull())
        return false;
    for (int y = 0; y < image.height(); ++y) {
        auto* pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
        const auto* alphas = mask.constScanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            const int alpha = alphas[x];
            if (alpha == 255)
                continue;
            pixels[x] = scalePixel(pixels[x], alpha);
        }
    }
    return true;
}

std::optional<qreal> pathNumber(QStringView text, qsizetype& at)
{
    while (at < text.size() && (text.at(at).isSpace() || text.at(at) == u','))
        ++at;
    static const QRegularExpression number(QStringLiteral(R"([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)"));
    const auto match = number.matchView(text, at, QRegularExpression::NormalMatch,
                                        QRegularExpression::AnchorAtOffsetMatchOption);
    if (!match.hasMatch())
        return {};
    bool ok = false;
    const auto value = match.capturedView().toDouble(&ok);
    if (!ok || !std::isfinite(value) || qAbs(value) > 1048576)
        return {};
    at = match.capturedEnd();
    return value;
}

std::optional<qreal> arcFlag(QStringView text, qsizetype& at)
{
    while (at < text.size() && (text.at(at).isSpace() || text.at(at) == u','))
        ++at;
    if (at >= text.size() || (text.at(at) != u'0' && text.at(at) != u'1'))
        return {};
    return text.at(at++) == u'1' ? 1 : 0;
}

bool drawArc(QPainterPath& path, QPointF end, const qreal* values, int& remaining)
{
    const auto start = path.currentPosition();
    if (start.x() == end.x() && start.y() == end.y())
        return true;
    qreal rx = qAbs(values[0]), ry = qAbs(values[1]);
    if (!rx || !ry)
        return false; // Preserve the compatibility renderer's degenerate-arc handling.
    constexpr qreal pi = 3.14159265358979323846;
    const auto rotation = values[2] * (pi / 180);
    const auto c = std::cos(rotation), s = std::sin(rotation);
    const auto half = (start - end) * .5;
    const QPointF rotated(c * half.x() + s * half.y(), c * half.y() - s * half.x());
    const auto radiusScale = std::hypot(rotated.x() / rx, rotated.y() / ry);
    if (!std::isfinite(radiusScale) || !radiusScale)
        return false;
    if (radiusScale > 1) {
        rx *= radiusScale;
        ry *= radiusScale;
    }
    if (!(rx <= 16777216 && ry <= 16777216))
        return false;
    const QPointF unit(rotated.x() / rx, rotated.y() / ry);
    const qreal normalizedRadius = qMin(radiusScale, qreal(1));
    const qreal sign = values[3] == values[4] ? -1 : 1;
    const auto centerDistance = sign * std::sqrt(qMax(qreal(0), 1 - normalizedRadius * normalizedRadius));
    const QPointF centerUnit(unit.y() / normalizedRadius * centerDistance,
                             -unit.x() / normalizedRadius * centerDistance);
    const auto startUnit = unit - centerUnit;
    const auto endUnit = -unit - centerUnit;
    const auto angle = std::atan2(startUnit.y(), startUnit.x());
    auto sweep = std::atan2(endUnit.y(), endUnit.x()) - angle;
    if (sweep < 0 && values[4])
        sweep += 2 * pi;
    else if (sweep > 0 && !values[4])
        sweep -= 2 * pi;
    // CoreGraphics advances by whole quadrants before producing the fractional tail.
    constexpr qreal quarter = pi / 2;
    constexpr qreal quarterTangent = 0.5522847498;
    constexpr qreal minimumTail = 1e-8;
    const qreal direction = sweep < 0 ? -1 : 1;
    const int quadrants = int(qAbs(sweep) / quarter);
    const qreal tail = sweep - direction * quadrants * quarter;
    const bool hasTail = qAbs(tail) > minimumTail;
    const int segments = quadrants + int(hasTail);
    if (!segments || (remaining -= segments - 1) < 0)
        return false;
    const auto scaleRotate = [&](QPointF p) {
        return QPointF(c * rx * p.x() - s * ry * p.y(), s * rx * p.x() + c * ry * p.y());
    };
    const auto center = (start + end) * .5 + scaleRotate(centerUnit);
    QPointF from(std::cos(angle), std::sin(angle));
    for (int i = 0; i < segments; ++i) {
        const bool full = i < quadrants;
        const auto to = full ? direction * QPointF(-from.y(), from.x())
                             : QPointF(std::cos(angle + sweep), std::sin(angle + sweep));
        const qreal tangent = full ? direction * quarterTangent : (4.0 / 3) * std::tan(tail / 4);
        const auto firstControl = from + tangent * QPointF(-from.y(), from.x());
        const auto lastControl = to - tangent * QPointF(-to.y(), to.x());
        path.cubicTo(center + scaleRotate(firstControl), center + scaleRotate(lastControl),
                     i + 1 == segments ? end : center + scaleRotate(to));
        from = to;
    }
    return true;
}

std::optional<QPainterPath> simplePath(QStringView text, int& remaining)
{
    QPainterPath path;
    QChar command, previous;
    QPointF control;
    qsizetype at = 0;
    while (at < text.size()) {
        while (at < text.size() && (text.at(at).isSpace() || text.at(at) == u','))
            ++at;
        if (at == text.size())
            break;
        if (text.at(at).isLetter())
            command = text.at(at++);
        if (--remaining < 0)
            return {};
        const auto kind = command.toUpper();
        if (previous.isNull() && kind != u'M')
            return {};
        if (kind == u'Z') {
            path.closeSubpath();
            command = {};
            previous = kind;
            continue;
        }
        const int count = kind == u'A' ? 7 : kind == u'C' ? 6 : kind == u'S' || kind == u'Q' ? 4
            : kind == u'H' || kind == u'V' ? 1 : kind == u'M' || kind == u'L' || kind == u'T' ? 2 : 0;
        if (!count)
            return {};
        qreal values[7];
        for (int i = 0; i < count; ++i) {
            const auto value = kind == u'A' && (i == 3 || i == 4) ? arcFlag(text, at) : pathNumber(text, at);
            if (!value)
                return {};
            values[i] = *value;
        }
        const auto origin = path.currentPosition();
        const bool relative = command.isLower();
        const QPointF offset = relative ? origin : QPointF();
        const auto point = [&](int i) { return QPointF(values[i], values[i + 1]) + offset; };
        switch (kind.unicode()) {
        case 'M':
            path.moveTo(point(0));
            command = relative ? u'l' : u'L';
            break;
        case 'L': path.lineTo(point(0)); break;
        case 'H': path.lineTo(values[0] + offset.x(), origin.y()); break;
        case 'V': path.lineTo(origin.x(), values[0] + offset.y()); break;
        case 'A':
            if (!drawArc(path, point(5), values, remaining))
                return {};
            break;
        case 'C':
            control = point(2);
            path.cubicTo(point(0), control, point(4));
            break;
        case 'S': {
            const auto reflected = previous == u'C' || previous == u'S' ? 2 * origin - control : origin;
            control = point(0);
            path.cubicTo(reflected, control, point(2));
            break;
        }
        case 'Q':
            control = point(0);
            path.quadTo(control, point(2));
            break;
        case 'T':
            control = previous == u'Q' || previous == u'T' ? 2 * origin - control : origin;
            path.quadTo(control, point(0));
            break;
        }
        previous = kind;
    }
    return path;
}

struct ShapePaint {
    QBrush brush;
    qreal opacity = 1;
};

struct ImagePaint {
    QImage pixels;
    QRectF target;
    QRectF source;
    qreal opacity = 1;
    bool smooth = false;
};

struct FilledShape {
    QPainterPath path;
    ShapePaint fill;
    QTransform transform;
    QPainterPath outline;
    ShapePaint stroke;
    std::optional<ImagePaint> image;
};

struct StrokeStyle {
    QString paint = QStringLiteral("none");
    qreal width = 1;
    qreal opacity = 1;
    qreal miterLimit = 4;
    qreal dashOffset = 0;
    QList<qreal> dashes;
    Qt::PenCapStyle cap = Qt::FlatCap;
    Qt::PenJoinStyle join = Qt::SvgMiterJoin;
};

struct FillStyle {
    QString fill = QStringLiteral("black");
    QColor color = Qt::black;
    qreal opacity = 1;
    Qt::FillRule rule = Qt::WindingFill;
    QTransform transform;
    StrokeStyle stroke;
    bool smoothImages = false;
};

qreal geometryNumber(const QXmlStreamAttributes& attrs, QStringView field)
{
    if (!attrs.hasAttribute(field))
        return 0;
    bool ok = false;
    const auto value = attrs.value(field).toDouble(&ok);
    return ok && std::isfinite(value) && qAbs(value) <= 1048576 ? value : qQNaN();
}

bool listSeparator(QStringView text, qsizetype& at)
{
    const auto start = at;
    while (at < text.size() && text.at(at).isSpace())
        ++at;
    if (at < text.size() && text.at(at) == u',') {
        ++at;
        while (at < text.size() && text.at(at).isSpace())
            ++at;
    }
    return at > start && at < text.size() && text.at(at) != u',';
}

std::optional<QPainterPath> simpleGeometry(QStringView name, const QXmlStreamAttributes& attrs,
                                           int& remaining)
{
    if (name == u"path")
        return simplePath(attrs.value(u"d"), remaining);
    QPainterPath path;
    if (name == u"polygon" || name == u"polyline") {
        const auto points = attrs.value(u"points").trimmed();
        qsizetype at = 0;
        while (at < points.size()) {
            if (--remaining < 0 || points.at(at) == u',')
                return {};
            const auto x = pathNumber(points, at);
            if (!x || !listSeparator(points, at))
                return {};
            const auto y = pathNumber(points, at);
            if (!y)
                return {};
            if (path.elementCount())
                path.lineTo(*x, *y);
            else
                path.moveTo(*x, *y);
            if (at < points.size() && !listSeparator(points, at))
                return {};
        }
        if (name == u"polygon")
            path.closeSubpath();
    } else if (name == u"line") {
        const auto x1 = geometryNumber(attrs, u"x1"), y1 = geometryNumber(attrs, u"y1");
        const auto x2 = geometryNumber(attrs, u"x2"), y2 = geometryNumber(attrs, u"y2");
        if (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2))
            return {};
        path.moveTo(x1, y1);
        path.lineTo(x2, y2);
    } else if (name == u"rect") {
        const auto x = geometryNumber(attrs, u"x"), y = geometryNumber(attrs, u"y");
        const auto w = geometryNumber(attrs, u"width"), h = geometryNumber(attrs, u"height");
        if (!std::isfinite(x) || !std::isfinite(y) || !(w >= 0 && h >= 0))
            return {};
        if (w && h)
            path.addRect(x, y, w, h);
    } else if (name == u"circle" || name == u"ellipse") {
        const auto x = geometryNumber(attrs, u"cx"), y = geometryNumber(attrs, u"cy");
        const auto rx = geometryNumber(attrs, name == u"circle" ? u"r" : u"rx");
        const auto ry = name == u"circle" ? rx : geometryNumber(attrs, u"ry");
        if (!std::isfinite(x) || !std::isfinite(y) || !(rx >= 0 && ry >= 0))
            return {};
        if (rx && ry)
            path.addEllipse(QPointF(x, y), rx, ry);
    } else {
        return {};
    }
    return path;
}

struct SvgNode {
    QString name;
    QXmlStreamAttributes attributes;
    qsizetype next = 0;
    bool referenceScope = false;
};

struct SvgTree {
    QList<SvgNode> nodes;
    QHash<QString, qsizetype> references;
    QHash<qsizetype, QBrush> gradientBrushes;
    const QHash<QString, QImage>* images = nullptr;
};

bool isGradient(QStringView name)
{
    return name == u"linearGradient" || name == u"radialGradient";
}

bool boundedTransform(const QTransform& value)
{
    constexpr qreal limit = 1 << 24;
    return qAbs(value.m11()) <= limit && qAbs(value.m12()) <= limit
        && qAbs(value.m21()) <= limit && qAbs(value.m22()) <= limit
        && qAbs(value.dx()) <= limit && qAbs(value.dy()) <= limit;
}

std::optional<QTransform> svgTransform(QStringView text)
{
    static const QRegularExpression function(QStringLiteral(R"(([A-Za-z]+)\s*\(([^()]*)\))"));
    QTransform result;
    qsizetype at = 0;
    int remaining = 64;
    while (at < text.size() && remaining-- > 0) {
        const auto match = function.matchView(text, at, QRegularExpression::NormalMatch,
                                              QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch())
            return {};
        const auto name = match.capturedView(1);
        const auto list = match.capturedView(2).trimmed();
        qreal args[6]{};
        int count = 0;
        qsizetype next = 0;
        while (next < list.size()) {
            if (count == 6 || list.at(next) == u',')
                return {};
            const auto value = pathNumber(list, next);
            if (!value)
                return {};
            args[count++] = *value;
            if (next == list.size())
                break;
            if (!listSeparator(list, next))
                return {};
        }
        QTransform op;
        if (name == u"matrix" && count == 6) {
            op = QTransform(args[0], args[1], args[2], args[3], args[4], args[5]);
        } else if (name == u"translate" && (count == 1 || count == 2)) {
            op.translate(args[0], args[1]);
        } else if (name == u"scale" && (count == 1 || count == 2)) {
            op.scale(args[0], count == 2 ? args[1] : args[0]);
        } else if (name == u"rotate" && (count == 1 || count == 3)) {
            op.translate(args[1], args[2]);
            op.rotate(args[0]);
            op.translate(-args[1], -args[2]);
        } else if ((name == u"skewX" || name == u"skewY") && count == 1) {
            constexpr qreal radians = 3.14159265358979323846 / 180;
            const auto skew = std::tan(args[0] * radians);
            op.shear(name == u"skewX" ? skew : 0, name == u"skewY" ? skew : 0);
        } else {
            return {};
        }
        result = op * result;
        if (!boundedTransform(result))
            return {};
        at = match.capturedEnd();
        if (at == text.size())
            return result;
        if (!listSeparator(text, at))
            return {};
    }
    return {};
}

qreal gradientNumber(QStringView text, qreal initial)
{
    text = text.trimmed();
    if (text.isEmpty())
        return initial;
    const bool percent = text.endsWith(u'%');
    if (percent)
        text.chop(1);
    bool ok = false;
    const qreal value = text.toDouble(&ok);
    if (!ok || !(qAbs(value) <= 1048576))
        return qQNaN();
    return percent ? value / 100 : value;
}

std::optional<QGradientStops> gradientStops(const SvgTree& tree, qsizetype index)
{
    const auto& node = tree.nodes.at(index);
    auto definitionColor = node.attributes.value(u"color");
    if (definitionColor.isEmpty())
        definitionColor = tree.nodes.constFirst().attributes.value(u"color");
    QGradientStops stops;
    constexpr qreal spacing = std::numeric_limits<float>::epsilon();
    for (auto i = index + 1; i < node.next; ++i) {
        const auto& stop = tree.nodes.at(i);
        if (QStringView(stop.name) != u"stop" || stop.next != i + 1)
            return {};
        for (const auto& attr : stop.attributes) {
            const auto name = attr.name();
            if (!attr.namespaceUri().isEmpty() || (name != u"id" && name != u"offset"
                && name != u"stop-color" && name != u"stop-opacity" && name != u"color"))
                return {};
        }
        auto paint = stop.attributes.value(u"stop-color").trimmed();
        if (paint == u"currentColor") {
            paint = stop.attributes.value(u"color").trimmed();
            if (paint.isEmpty())
                paint = definitionColor;
        }
        auto color = paint.isEmpty() ? QColor(Qt::black) : QColor::fromString(paint);
        const auto opacity = gradientNumber(stop.attributes.value(u"stop-opacity"), 1);
        const auto offset = gradientNumber(stop.attributes.value(u"offset"), 0);
        if (!color.isValid() || !std::isfinite(opacity) || !std::isfinite(offset))
            return {};
        color.setAlphaF(color.alphaF() * qBound(0., opacity, 1.));
        auto position = qBound(0., offset, 1.);
        if (!stops.isEmpty() && position <= stops.constLast().first)
            position = stops.constLast().first + spacing;
        if (position > 1) {
            // Keep distinct stop positions for QGradient and retain the edge color.
            if (stops.size() == 1 || stops.at(stops.size() - 2).first < 1 - spacing)
                stops.last().first = 1 - spacing;
            position = 1;
        }
        if (!stops.isEmpty() && position == stops.constLast().first)
            stops.last().second = color;
        else
            stops.append({position, color});
    }
    return stops;
}

std::optional<QBrush> readGradientBrush(const SvgTree& tree, qsizetype index)
{
    const QStringView name(tree.nodes.at(index).name);
    const bool radial = name == u"radialGradient";
    QSet<qsizetype> visited;
    QGradientStops stops;
    QXmlStreamAttributes resolved;
    for (;;) {
        const auto& node = tree.nodes.at(index);
        if (!isGradient(node.name) || visited.size() == 32 || visited.contains(index))
            return {};
        visited.insert(index);
        QStringView href;
        for (const auto& attr : node.attributes) {
            const auto field = attr.name();
            if (field == u"href" && attr.namespaceUri() == QLatin1StringView(xlinkNamespace)) {
                href = attr.value();
                continue;
            }
            if (!attr.namespaceUri().isEmpty())
                return {};
            if (field == u"id" || field == u"color")
                continue;
            const bool coordinate = QStringView(node.name) == u"radialGradient"
                ? field == u"cx" || field == u"cy" || field == u"r" || field == u"fx" || field == u"fy"
                : field == u"x1" || field == u"y1" || field == u"x2" || field == u"y2";
            if (!coordinate && field != u"gradientUnits" && field != u"gradientTransform" && field != u"spreadMethod")
                return {};
            if ((!coordinate || QStringView(node.name) == name) && !resolved.hasAttribute(field))
                resolved.push_back(attr);
        }
        if (stops.isEmpty() && node.next > index + 1) {
            auto local = gradientStops(tree, index);
            if (!local)
                return {};
            stops = std::move(*local);
        }
        if (href.isEmpty())
            break;
        if (!href.startsWith(u'#'))
            return {};
        const auto target = tree.references.constFind(href.sliced(1).toString());
        if (target == tree.references.cend())
            return {};
        index = *target;
    }
    if (stops.isEmpty())
        stops.append({0, Qt::transparent});
    const auto units = resolved.value(u"gradientUnits");
    if (!units.isEmpty() && units != u"objectBoundingBox" && units != u"userSpaceOnUse")
        return {};
    const auto spread = resolved.value(u"spreadMethod");
    if (!spread.isEmpty() && spread != u"pad" && spread != u"repeat" && spread != u"reflect")
        return {};
    const auto transformText = resolved.value(u"gradientTransform").trimmed();
    const auto transform = transformText.isEmpty() ? std::optional<QTransform>(QTransform())
                                                   : svgTransform(transformText);
    if (!transform)
        return {};
    const auto brush = [&](QGradient& gradient) {
        gradient.setCoordinateMode(units == u"userSpaceOnUse" ? QGradient::LogicalMode : QGradient::ObjectMode);
        gradient.setInterpolationMode(QGradient::ComponentInterpolation);
        gradient.setSpread(spread == u"repeat" ? QGradient::RepeatSpread
            : spread == u"reflect" ? QGradient::ReflectSpread : QGradient::PadSpread);
        gradient.setStops(stops);
        QBrush result(gradient);
        result.setTransform(*transform);
        return result;
    };
    const auto get = [&](QStringView field, qreal fallback) {
        return gradientNumber(resolved.value(field), fallback);
    };
    if (radial) {
        const auto cx = get(u"cx", .5), cy = get(u"cy", .5);
        const auto fx = get(u"fx", cx), fy = get(u"fy", cy), radius = get(u"r", .5);
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(fx) || !std::isfinite(fy) || !(radius > 0))
            return {};
        QRadialGradient gradient(cx, cy, radius, fx, fy, 0);
        return brush(gradient);
    }
    const auto x1 = get(u"x1", 0), y1 = get(u"y1", 0);
    const auto x2 = get(u"x2", 1), y2 = get(u"y2", 0);
    if (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2))
        return {};
    QLinearGradient gradient(x1, y1, x2, y2);
    return brush(gradient);
}

bool readStrokeStyle(QStringView field, QStringView value, StrokeStyle& stroke)
{
    if (value == u"inherit")
        return true;
    if (field == u"stroke") {
        stroke.paint = value.toString();
    } else if (field == u"stroke-linecap") {
        if (value == u"butt")
            stroke.cap = Qt::FlatCap;
        else if (value == u"round")
            stroke.cap = Qt::RoundCap;
        else if (value == u"square")
            stroke.cap = Qt::SquareCap;
        else
            return false;
    } else if (field == u"stroke-linejoin") {
        if (value == u"miter")
            stroke.join = Qt::SvgMiterJoin;
        else if (value == u"round")
            stroke.join = Qt::RoundJoin;
        else if (value == u"bevel")
            stroke.join = Qt::BevelJoin;
        else
            return false;
    } else if (field == u"stroke-dasharray") {
        stroke.dashes.clear();
        if (value == u"none")
            return true;
        if (value.isEmpty() || value.startsWith(u','))
            return false;
        qsizetype at = 0;
        while (at < value.size()) {
            const auto dash = pathNumber(value, at);
            if (!dash || *dash < 0 || stroke.dashes.size() >= 128)
                return false;
            stroke.dashes.append(*dash);
            if (at < value.size() && !listSeparator(value, at))
                return false;
        }
        if (std::all_of(stroke.dashes.cbegin(), stroke.dashes.cend(), [](qreal dash) { return qFuzzyIsNull(dash); }))
            stroke.dashes.clear();
        if (stroke.dashes.size() % 2)
            stroke.dashes.append(QList<qreal>(stroke.dashes));
    } else {
        bool ok = false;
        const auto number = value.toDouble(&ok);
        if (!ok || !(qAbs(number) <= 1048576))
            return false;
        if (field == u"stroke-width" && number >= 0)
            stroke.width = number;
        else if (field == u"stroke-opacity" && number >= 0 && number <= 1)
            stroke.opacity = number;
        else if (field == u"stroke-miterlimit" && number >= 1)
            stroke.miterLimit = number;
        else if (field == u"stroke-dashoffset")
            stroke.dashOffset = number;
        else
            return false;
    }
    return true;
}

std::optional<ShapePaint> resolveShapePaint(SvgTree& tree, QStringView paint, const QColor& currentColor,
                                             qreal opacity, bool bakeSolidOpacity)
{
    if (paint == u"none")
        return ShapePaint{};
    if (paint.startsWith(u"url(", Qt::CaseInsensitive)) {
        static const QRegularExpression gradientUrl(QStringLiteral(R"(^url\(\s*#([\w.:-]+)\s*\)$)"),
                                                     QRegularExpression::CaseInsensitiveOption);
        const auto match = gradientUrl.matchView(paint);
        if (!match.hasMatch())
            return {};
        const auto reference = tree.references.constFind(match.captured(1));
        if (reference == tree.references.cend())
            return {};
        auto brush = tree.gradientBrushes.constFind(*reference);
        if (brush == tree.gradientBrushes.cend()) {
            auto parsed = readGradientBrush(tree, *reference);
            if (!parsed)
                return {};
            brush = tree.gradientBrushes.insert(*reference, std::move(*parsed));
        }
        return ShapePaint{*brush, opacity};
    }
    auto color = paint == u"currentColor" ? currentColor : QColor::fromString(paint);
    if (!color.isValid() || color.alpha() != 255)
        return {};
    if (bakeSolidOpacity) {
        color.setAlphaF(opacity);
        opacity = 1;
    }
    return ShapePaint{QBrush(color), opacity};
}

std::optional<ImagePaint> readImage(const SvgTree& tree, const QXmlStreamAttributes& attrs, bool smooth)
{
    if (!tree.images)
        return {};
    const auto href = attrs.value(QLatin1StringView(xlinkNamespace), u"href");
    const auto pixels = tree.images->constFind(href.toString());
    if (pixels == tree.images->cend())
        return {};
    const auto x = geometryNumber(attrs, u"x"), y = geometryNumber(attrs, u"y");
    const auto width = geometryNumber(attrs, u"width"), height = geometryNumber(attrs, u"height");
    if (!std::isfinite(x) || !std::isfinite(y) || !(width >= 0 && height >= 0))
        return {};
    const auto opacity = gradientNumber(attrs.value(u"opacity"), 1);
    if (!(opacity >= 0 && opacity <= 1))
        return {};
    const QRectF viewport(x, y, width, height);
    const QRectF imageRect(pixels->rect());
    if (viewport.isEmpty())
        return ImagePaint{*pixels, viewport, imageRect, opacity, smooth};

    static const QRegularExpression aspectRatio(
        QStringLiteral(R"(^(?:defer\s+)?(none|x(?:Min|Mid|Max)Y(?:Min|Mid|Max))(?:\s+(meet|slice))?$)"));
    auto align = QStringLiteral("xMidYMid");
    bool slice = false;
    const auto aspect = attrs.value(u"preserveAspectRatio").trimmed();
    if (!aspect.isEmpty()) {
        const auto parsed = aspectRatio.matchView(aspect);
        if (!parsed.hasMatch())
            return {};
        align = parsed.captured(1);
        slice = parsed.capturedView(2) == u"slice" && align != QStringLiteral("none");
    }
    const auto mapping = fitViewBox(imageRect, viewport, align, slice);
    const auto positioned = mapping.mapRect(imageRect);
    if (!slice)
        return ImagePaint{*pixels, positioned, imageRect, opacity, smooth};
    bool invertible = false;
    const auto inverse = mapping.inverted(&invertible);
    if (!invertible)
        return {};
    const auto source = inverse.mapRect(viewport).intersected(imageRect);
    return ImagePaint{*pixels, viewport, source, opacity, smooth};
}

bool readFillStyle(const SvgNode& node, FillStyle& style)
{
    const QStringView name(node.name);
    const auto& attrs = node.attributes;
    for (const auto& attr : attrs) {
        if ((name == u"use" || name == u"image") && attr.name() == u"href"
            && attr.namespaceUri() == QLatin1StringView(xlinkNamespace))
            continue;
        if (!attr.namespaceUri().isEmpty())
            return false;
        const auto field = attr.name();
        const auto value = attr.value().trimmed();
        if (field == u"fill") {
            style.fill = value.toString();
        } else if (field == u"color") {
            style.color = QColor::fromString(value);
            if (!style.color.isValid() || style.color.alpha() != 255)
                return false;
        } else if (field == u"fill-opacity") {
            bool ok = false;
            style.opacity = value.toDouble(&ok);
            if (!ok || !(style.opacity >= 0 && style.opacity <= 1))
                return false;
        } else if (field.startsWith(u"stroke")) {
            if (!readStrokeStyle(field, value, style.stroke))
                return false;
        } else if (field == u"fill-rule") {
            if (value != u"evenodd" && value != u"nonzero")
                return false;
            style.rule = value == u"evenodd" ? Qt::OddEvenFill : Qt::WindingFill;
        } else if (field == u"image-rendering") {
            if (value == u"optimizeQuality")
                style.smoothImages = true;
            else if (value == u"auto" || value == u"optimizeSpeed")
                style.smoothImages = false;
            else if (value != u"inherit")
                return false;
        } else if (field == u"transform" && name != u"svg") {
            const auto transform = svgTransform(value);
            if (!transform)
                return false;
            style.transform = *transform * style.transform;
            if (!boundedTransform(style.transform))
                return false;
        } else if ((name == u"use" && (field == u"x" || field == u"y")) || field == u"id"
            || (name == u"path" && field == u"d")
            || ((name == u"polygon" || name == u"polyline") && field == u"points")
            || (name == u"image" && (field == u"x" || field == u"y" || field == u"width" || field == u"height"
                                     || field == u"opacity" || field == u"preserveAspectRatio"))
            || (name == u"line" && (field == u"x1" || field == u"x2" || field == u"y1" || field == u"y2"))
            || (name == u"rect" && (field == u"x" || field == u"y" || field == u"width" || field == u"height"))
            || ((name == u"circle" || name == u"ellipse") && (field == u"cx" || field == u"cy"
                 || (name == u"circle" ? field == u"r" : field == u"rx" || field == u"ry")))) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

bool appendFilledShapes(SvgTree& tree,
                       qsizetype index, FillStyle style, QList<FilledShape>& shapes,
                       int& remaining, int depth = 0)
{
    if (--remaining < 0 || depth >= 48)
        return false;
    const auto& node = tree.nodes.at(index);
    const QStringView name(node.name);
    const auto& attrs = node.attributes;
    if (name == u"defs" || isGradient(name))
        return true;
    if (!readFillStyle(node, style))
        return false;
    if (name == u"g" || (name == u"svg" && index == 0)) {
        for (auto child = index + 1; child < node.next; child = tree.nodes.at(child).next) {
            if (!appendFilledShapes(tree, child, style, shapes, remaining, depth + 1))
                return false;
        }
        return true;
    }
    if (node.next != index + 1)
        return false;
    if (name == u"use") {
        const auto href = attrs.value(QLatin1StringView(xlinkNamespace), u"href");
        if (!href.startsWith(u'#'))
            return false;
        const auto reference = tree.references.constFind(href.sliced(1).toString());
        const auto x = geometryNumber(attrs, u"x");
        const auto y = geometryNumber(attrs, u"y");
        if (reference == tree.references.cend() || isGradient(tree.nodes.at(*reference).name)
            || !std::isfinite(x) || !std::isfinite(y))
            return false;
        style.transform = QTransform::fromTranslate(x, y) * style.transform;
        if (!boundedTransform(style.transform))
            return false;
        return appendFilledShapes(tree, *reference, std::move(style), shapes, remaining, depth + 1);
    }
    if (name == u"image") {
        auto parsed = readImage(tree, attrs, style.smoothImages);
        if (!parsed)
            return false;
        if (!parsed->target.isEmpty()) {
            FilledShape shape;
            shape.transform = style.transform;
            shape.image = std::move(*parsed);
            shapes.append(std::move(shape));
        }
        return true;
    }
    auto path = simpleGeometry(name, attrs, remaining);
    if (!path)
        return false;
    if (path->isEmpty())
        return true;
    path->setFillRule(style.rule);
    const auto fill = name == u"line" ? std::optional<ShapePaint>(ShapePaint{})
        : resolveShapePaint(tree, style.fill, style.color, style.opacity, true);
    if (!fill)
        return false;
    FilledShape shape{std::move(*path), *fill, style.transform};
    if (style.stroke.paint != QStringLiteral("none") && style.stroke.width > 0 && style.stroke.opacity > 0) {
        const auto stroke = resolveShapePaint(tree, style.stroke.paint, style.color, style.stroke.opacity, false);
        if (!stroke)
            return false;
        QPen pen(stroke->brush, style.stroke.width, Qt::SolidLine, style.stroke.cap, style.stroke.join);
        pen.setMiterLimit(style.stroke.miterLimit);
        if (!style.stroke.dashes.isEmpty()) {
            auto pattern = style.stroke.dashes;
            for (auto& dash : pattern)
                dash /= style.stroke.width;
            pen.setDashPattern(pattern);
            pen.setDashOffset(style.stroke.dashOffset / style.stroke.width);
        }
        auto outline = strokeOutline(shape.path, pen, remaining);
        if (!outline)
            return false;
        remaining -= int(outline->elementCount());
        shape.outline = std::move(*outline);
        shape.stroke = *stroke;
    }
    shapes.append(std::move(shape));
    return true;
}

std::optional<SvgTree> readSvgTree(const QByteArray& document, const QHash<QString, QImage>* images = nullptr)
{
    QXmlStreamReader xml(document);
    SvgTree tree;
    tree.images = images;
    auto& nodes = tree.nodes;
    QList<qsizetype> parents;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::EndElement) {
            nodes[parents.takeLast()].next = nodes.size();
        } else if (token == QXmlStreamReader::StartElement) {
            const auto index = nodes.size();
            auto name = xml.name().toString();
            auto attrs = xml.attributes();
            // Only resolve targets whose definition has no group or style ancestor between it and the root.
            const bool parentScope = !parents.isEmpty() && nodes.at(parents.constLast()).referenceScope;
            const bool definitionScope = parentScope && name == QStringLiteral("defs") && attrs.isEmpty();
            const auto id = attrs.value(u"id");
            if (parentScope && name != QStringLiteral("defs") && !id.isEmpty())
                tree.references.insert(id.toString(), index);
            nodes.append({std::move(name), std::move(attrs), 0, index == 0 || definitionScope});
            parents.append(index);
        }
    }
    if (xml.hasError() || nodes.isEmpty())
        return {};
    return tree;
}

std::optional<QRect> glyphBounds(const QRectF& area)
{
    constexpr qreal coordinateLimit = 1 << 24;
    if (!(area.left() >= -coordinateLimit && area.top() >= -coordinateLimit
          && area.right() <= coordinateLimit && area.bottom() <= coordinateLimit))
        return {};
    const auto bounds = area.toAlignedRect().adjusted(-1, -1, 1, 1);
    if (bounds.width() > 2048 || bounds.height() > 2048 || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return {};
    return bounds;
}

void paintFilledShapes(VectorDevice& target, const QList<FilledShape>& shapes,
                      const QTransform& transform, bool aliased)
{
    QPainter painter(&target);
    painter.setRenderHint(QPainter::Antialiasing, !aliased);
    painter.setPen(Qt::NoPen);
    for (const auto& shape : shapes) {
        if (shape.image) {
            const auto& image = *shape.image;
            target.paintImage(image.target, image.pixels, image.source, shape.transform * transform,
                              image.opacity, image.smooth);
            continue;
        }
        painter.setWorldTransform(shape.transform * transform);
        if (shape.fill.brush.style() != Qt::NoBrush) {
            painter.setBrush(shape.fill.brush);
            painter.setOpacity(shape.fill.opacity);
            painter.drawPath(shape.path);
        }
        if (!shape.outline.isEmpty()) {
            painter.setBrush(shape.stroke.brush);
            painter.setOpacity(shape.stroke.opacity);
            painter.drawPath(shape.outline);
        }
    }
}

std::optional<QPainterPath> clipPaths(QImage& image, const Document& document,
                                      const QTransform& transform, const QRectF& objectBounds,
                                      bool useQtSvg)
{
    const QSet<QByteArray> noImages;
    std::optional<QPainterPath> intersection;
    for (const auto& reference : document.clipReferences) {
        const auto definition = document.clips.constFind(reference);
        if (definition->objectBounds && objectBounds.isEmpty())
            return QPainterPath{};
        const QTransform units(objectBounds.width(), 0, 0, objectBounds.height(),
                               objectBounds.x(), objectBounds.y());
        const auto device = definition->objectBounds ? units * transform : transform;

        QPainterPath geometry;
        VectorDevice clip(image, nullptr, false, noImages, &geometry);
        if (!useQtSvg) {
            auto tree = readSvgTree(definition->xml);
            QList<FilledShape> shapes;
            int remaining = 16384;
            if (!tree || !appendFilledShapes(*tree, 0, FillStyle{}, shapes, remaining))
                return {};
            paintFilledShapes(clip, shapes, device, false);
        } else {
            QSvgRenderer renderer;
            renderer.setAnimationEnabled(false);
            if (!renderer.load(definition->xml))
                return {};
            const auto design = renderer.boundsOnElement(QString());
            if (design.isEmpty())
                return QPainterPath{};
            QPainter painter(&clip);
            painter.setWorldTransform(device);
            renderer.setViewBox(design);
            renderer.render(&painter, design);
        }
        if (!clip.succeeded())
            return {};
        if (!intersection)
            intersection = std::move(geometry);
        else if (*intersection != geometry)
            *intersection = intersection->intersected(geometry);
        if (intersection->isEmpty())
            return QPainterPath{};
        if (intersection->elementCount() > 4096)
            return {};
    }
    return intersection;
}

template<class PaintMask>
bool applyMasks(QImage& image, const Document& document, const QRectF& objectBounds,
                const QTransform& transform, ScanOutline scan, bool aliased,
                const QSet<QByteArray>& signatures, PaintMask paintMask)
{
    QImage mask;
    for (const auto& reference : document.maskReferences) {
        if (!scan)
            return false;
        const auto& definition = *document.masks.constFind(reference);
        if (definition.region.isEmpty()
            || ((definition.objectRegion || definition.objectContent) && objectBounds.isEmpty())) {
            image.fill(Qt::transparent);
            return true;
        }

        const QTransform units(objectBounds.width(), 0, 0, objectBounds.height(),
                               objectBounds.x(), objectBounds.y());
        QPainterPath rectangle;
        rectangle.setFillRule(Qt::WindingFill);
        rectangle.addRect(definition.region);
        const auto region = (definition.objectRegion ? units * transform : transform).map(rectangle);
        const auto box = region.boundingRect();
        constexpr qreal limit = 1 << 17;
        if (!(box.left() >= -limit && box.top() >= -limit && box.right() <= limit && box.bottom() <= limit))
            return false;
        const auto coverage = scan(region, image.rect(), aliased);
        if (coverage.isNull())
            return false;

        if (mask.isNull()) {
            mask = QImage(image.size(), QImage::Format_ARGB32_Premultiplied);
            if (mask.isNull())
                return false;
        }
        mask.fill(Qt::transparent);
        VectorDevice target(mask, scan, aliased, signatures);
        if (!paintMask(target, reference, definition.objectContent ? units * transform : transform)
            || !target.succeeded())
            return false;

        for (int y = 0; y < image.height(); ++y) {
            const auto* values = reinterpret_cast<const QRgb*>(mask.constScanLine(y));
            const auto* regionCoverage = coverage.constScanLine(y);
            auto* pixels = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (!pixels[x])
                    continue;
                const QRgb value = values[x];
                // 26B131's vImage color matrix uses 54, 182 and 18 with divisor 255.
                // The channels are already premultiplied by source alpha.
                const int opacity = definition.luminance
                    ? (54 * qRed(value) + 182 * qGreen(value) + 18 * qBlue(value) + 127) / 255
                    : qAlpha(value);
                pixels[x] = scalePixel(pixels[x], scaleChannel(opacity, regionCoverage[x]));
            }
        }
    }
    return true;
}

bool needsObjectBounds(const Document& document)
{
    return std::any_of(document.clipReferences.cbegin(), document.clipReferences.cend(),
        [&](const QString& reference) { return document.clips.constFind(reference)->objectBounds; })
        || std::any_of(document.maskReferences.cbegin(), document.maskReferences.cend(), [&](const QString& reference) {
            const auto mask = document.masks.constFind(reference);
            return mask->objectRegion || mask->objectContent;
        });
}

std::optional<FontGlyphImage> renderFilledShapes(const Document& document, const QTransform& device,
                                                bool aliased, ScanOutline scan)
{
    if (document.styled)
        return {};
    auto tree = readSvgTree(document.xml, &document.images);
    QList<FilledShape> shapes;
    int remaining = 16384;
    if (!tree || !appendFilledShapes(*tree, 0, FillStyle{}, shapes, remaining))
        return {};
    QRectF design;
    for (const auto& shape : shapes) {
        design |= shape.transform.mapRect(shape.image ? shape.image->target : shape.path.boundingRect());
        if (!shape.outline.isEmpty())
            design |= shape.transform.mapRect(shape.outline.boundingRect());
    }
    if (design.isEmpty())
        return FontGlyphImage{FontGlyphImage::Rendered};
    const auto bounds = glyphBounds(device.mapRect(design));
    if (!bounds)
        return {};
    QImage image(bounds->size(), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    const auto transform = device * QTransform::fromTranslate(-bounds->x(), -bounds->y());
    QRectF objectBounds;
    if (needsObjectBounds(document)) {
        for (const auto& shape : shapes) {
            objectBounds |= shape.image ? shape.transform.mapRect(shape.image->target)
                                       : shape.transform.map(shape.path).boundingRect();
        }
    }
    std::optional<QPainterPath> geometry;
    if (!document.clipReferences.isEmpty()) {
        geometry = clipPaths(image, document, transform, objectBounds, false);
        if (!geometry)
            return {};
        if (geometry->isEmpty())
            return FontGlyphImage{FontGlyphImage::Rendered};
    }

    image.fill(Qt::transparent);
    const auto* clip = geometry ? &*geometry : nullptr;
    const QSet<QByteArray> noSignatures;
    VectorDevice target(image, scan, aliased, noSignatures, nullptr, clip);
    paintFilledShapes(target, shapes, transform, aliased);
    if (!target.succeeded() || (!target.clippedGeometry() && !applyClipPath(image, clip, scan, aliased)))
        return {};

    FillStyle rootStyle;
    if (!document.maskReferences.isEmpty() && !readFillStyle(tree->nodes.constFirst(), rootStyle))
        return {};
    const auto paintMask = [&](VectorDevice& output, const QString& reference, const QTransform& mapping) {
        const auto node = tree->references.constFind(reference);
        QList<FilledShape> content;
        if (node == tree->references.cend() || !appendFilledShapes(*tree, *node, rootStyle, content, remaining))
            return false;
        paintFilledShapes(output, content, mapping, aliased);
        return true;
    };
    if (!applyMasks(image, document, objectBounds, transform, scan, aliased, noSignatures, paintMask))
        return {};
    return FontGlyphImage{FontGlyphImage::Rendered, std::move(image), bounds->topLeft()};
}

}

FontGlyphImage render(QByteArrayView svg, QByteArrayView cpal, quint32 glyph, qreal unitsPerEm,
                      qreal pixelSize, const QTransform& transform, const QColor& foreground,
                      bool aliased, ScanOutline scan, bool allowCompatibility, bool allowQtSvg)
{
    QByteArrayView record;
    const auto status = documentForGlyph(svg, glyph, record);
    if (status != FontGlyphImage::Rendered)
        return {status};
    if (!transform.isAffine() || !std::isfinite(unitsPerEm) || unitsPerEm <= 0
        || !std::isfinite(pixelSize) || pixelSize <= 0)
        return {FontGlyphImage::Unsupported};

    const auto document = prepare(decodedDocument(record), QStringLiteral("glyph%1").arg(glyph),
                                  unitsPerEm, foreground, cpal);
    const qreal scale = pixelSize / unitsPerEm;
    const auto device = document.viewport * QTransform::fromScale(scale, scale) * transform;
    if (scan) {
        if (auto filled = renderFilledShapes(document, device, aliased, scan))
            return std::move(*filled);
    }
    if (!allowQtSvg)
        return {FontGlyphImage::Unsupported};
    QSvgRenderer renderer;
    renderer.setAnimationEnabled(false);
    if (document.xml.isEmpty() || !renderer.load(document.xml)
        || (!document.element.isEmpty() && !renderer.elementExists(document.element)))
        return {FontGlyphImage::Unsupported};

    // QtSvg returns the document bounds for an empty element ID.
    const auto design = renderer.boundsOnElement(document.element);
    if (design.isEmpty())
        return {FontGlyphImage::Rendered};
    const auto calculatedBounds = glyphBounds(device.mapRect(design));
    if (!calculatedBounds)
        return {FontGlyphImage::Unsupported};
    const auto bounds = *calculatedBounds;
    QImage image(bounds.size(), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {FontGlyphImage::Unsupported};
    const auto transformToImage = device * QTransform::fromTranslate(-bounds.x(), -bounds.y());
    QSet<QByteArray> signatures;
    signatures.reserve(document.images.size());
    for (const auto& pixels : document.images)
        signatures.insert(imageSignature(pixels));
    QRectF objectBounds;
    renderer.setViewBox(design);
    if (needsObjectBounds(document)) {
        // Replay in design coordinates so stroke width does not affect the object box.
        VectorDevice measure(image, nullptr, false, signatures, nullptr, nullptr, &objectBounds);
        {
            QPainter painter(&measure);
            renderer.render(&painter, design);
        }
        if (!measure.succeeded())
            return {FontGlyphImage::Unsupported};
    }
    std::optional<QPainterPath> geometry;
    if (!document.clipReferences.isEmpty()) {
        geometry = clipPaths(image, document, transformToImage, objectBounds, true);
        if (!geometry)
            return {FontGlyphImage::Unsupported};
        if (geometry->isEmpty())
            return {FontGlyphImage::Rendered};
    }
    const auto* clip = geometry ? &*geometry : nullptr;
    const auto paint = [&](QPaintDevice& target) {
        QPainter painter(&target);
        painter.setRenderHint(QPainter::Antialiasing, !aliased);
        painter.setWorldTransform(transformToImage);
        renderer.render(&painter, design);
    };
    const auto paintMask = [&](VectorDevice& output, const QString& reference, const QTransform& mapping) {
        if (!renderer.elementExists(reference))
            return false;
        const auto bounds = renderer.boundsOnElement(reference);
        if (!bounds.isEmpty()) {
            QPainter painter(&output);
            painter.setWorldTransform(mapping);
            renderer.render(&painter, reference, bounds);
        }
        return true;
    };
    if (scan) {
        image.fill(Qt::transparent);
        VectorDevice target(image, scan, aliased, signatures, nullptr, clip);
        paint(target);
        if (target.succeeded()) {
            if ((!target.clippedGeometry() && !applyClipPath(image, clip, scan, aliased))
                || !applyMasks(image, document, objectBounds, transformToImage, scan, aliased, signatures, paintMask))
                return {FontGlyphImage::Unsupported};
            return {FontGlyphImage::Rendered, std::move(image), bounds.topLeft()};
        }
    }
    if (!allowCompatibility)
        return {FontGlyphImage::Unsupported};
    image.fill(Qt::transparent);
    paint(image);
    if (!applyClipPath(image, clip, scan, aliased)
        || !applyMasks(image, document, objectBounds, transformToImage, scan, aliased, signatures, paintMask))
        return {FontGlyphImage::Unsupported};
    return {FontGlyphImage::Rendered, std::move(image), bounds.topLeft()};
}
}
