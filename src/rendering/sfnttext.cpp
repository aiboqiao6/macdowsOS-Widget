#include "rendering/sfnttext.h"
#include "rendering/sfnttable.h"
#include "rendering/sfntvariation.h"
#include "rendering/truetypeoutline.h"

#include <QCache>
#include <QFont>
#include <QFontDatabase>
#include <QSet>
#include <QVarLengthArray>
#include <QtEndian>
#include <private/qfontengine_p.h>
#include <private/qrawfont_p.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace SfntText {
namespace {

using Sfnt::Table;

constexpr int firstAscii = 0x20;
constexpr int lastAscii = 0x7e;

using AsciiMap = std::array<quint16, lastAscii - firstAscii + 1>;

bool mapFormat4(Table table, AsciiMap& result)
{
    if (!table.contains(0, 16) || !table.u16(6) || (table.u16(6) & 1))
        return false;
    const int count = table.u16(6) / 2;
    const int starts = 16 + count * 2;
    const int deltas = starts + count * 2;
    const int ranges = deltas + count * 2;
    const int arraysEnd = ranges + count * 2;
    if (!table.contains(0, arraysEnd))
        return false;
    int previousEnd = -1;
    for (int i = 0; i < count; ++i) {
        const int start = table.u16(starts + 2 * i);
        const int end = table.u16(14 + 2 * i);
        if (start <= previousEnd || end < start)
            return false;
        previousEnd = end;
        const int delta = table.u16(deltas + 2 * i);
        const int range = table.u16(ranges + 2 * i);
        for (int character = qMax(start, firstAscii); character <= qMin(end, lastAscii); ++character) {
            if (!range) {
                result[character - firstAscii] = quint16(character + delta);
            } else {
                const int at = ranges + 2 * i + range + 2 * (character - start);
                if (at < arraysEnd || !table.contains(at, 2))
                    return false;
                const int glyph = table.u16(at);
                result[character - firstAscii] = glyph ? quint16(glyph + delta) : 0;
            }
        }
    }
    return true;
}

bool mapFormat12(Table table, AsciiMap& result)
{
    if (!table.contains(0, 16))
        return false;
    const qsizetype count = table.u32(12);
    if (count > (table.bytes.size() - 16) / 12)
        return false;
    quint32 previousEnd = 0;
    for (qsizetype i = 0; i < count; ++i) {
        const qsizetype at = 16 + i * 12;
        const quint32 start = table.u32(at);
        const quint32 end = table.u32(at + 4);
        const quint32 glyph = table.u32(at + 8);
        if ((i && start <= previousEnd) || end < start || end > 0x10ffff || glyph > 65535 || end - start > 65535 - glyph)
            return false;
        for (quint32 character = qMax(start, quint32(firstAscii)); character <= qMin(end, quint32(lastAscii)); ++character)
            result[character - firstAscii] = quint16(glyph + character - start);
        previousEnd = end;
    }
    return true;
}

struct CmapTables {
    Table nominal;
    Table variations;
};

std::optional<CmapTables> selectCmap(Table table)
{
    if (!table.contains(0, 4) || table.u16(0) != 0 || !table.contains(4, table.u16(2) * 8))
        return std::nullopt;
    int rank = 0;
    qsizetype selected = 0;
    Table variations;
    for (int i = 0; i < table.u16(2); ++i) {
        const int at = 4 + 8 * i;
        const int platform = table.u16(at);
        const int encoding = table.u16(at + 2);
        const qsizetype offset = table.u32(at + 4);
        if (!table.contains(offset, 2))
            return std::nullopt;
        const int format = table.u16(offset);
        if (platform == 0 && encoding == 5) {
            if (format != 14 || !table.contains(offset, 10) || !variations.bytes.isEmpty())
                return std::nullopt;
            const qsizetype length = table.u32(offset + 2);
            if (length < 10 || !table.contains(offset, length))
                return std::nullopt;
            variations.bytes = table.bytes.sliced(offset, length);
        }
        const int candidate = platform == 3 && encoding == 10 && format == 12 ? 4
            : platform == 0 && encoding >= 4 && format == 12 ? 3
            : platform == 3 && encoding == 1 && format == 4 ? 2
            : platform == 0 && encoding <= 3 && format == 4 ? 1 : 0;
        if (candidate > rank) {
            selected = offset;
            rank = candidate;
        }
    }
    if (!rank || !table.contains(selected, rank >= 3 ? 8 : 4))
        return std::nullopt;
    const qsizetype length = rank >= 3 ? table.u32(selected + 4) : table.u16(selected + 2);
    if (length < 16 || !table.contains(selected, length))
        return std::nullopt;
    return CmapTables{{table.bytes.sliced(selected, length)}, variations};
}

quint16 cmapGlyph(Table table, quint32 character)
{
    if (table.u16(0) == 12) {
        qsizetype low = 0, high = table.u32(12);
        while (low < high) {
            const qsizetype mid = low + (high - low) / 2;
            const qsizetype group = 16 + mid * 12;
            const auto first = table.u32(group);
            if (character < first)
                high = mid;
            else if (character > table.u32(group + 4))
                low = mid + 1;
            else
                return quint16(table.u32(group + 8) + character - first);
        }
        return 0;
    }

    if (character > 0xffff)
        return 0;
    const auto codeUnit = int(character);
    const int count = table.u16(6) / 2;
    int low = 0, high = count;
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (table.u16(14 + mid * 2) < codeUnit)
            low = mid + 1;
        else
            high = mid;
    }
    const int starts = 16 + count * 2;
    if (low == count || table.u16(starts + 2 * low) > codeUnit)
        return 0;
    const int deltas = starts + count * 2;
    const int ranges = deltas + count * 2;
    const int delta = table.u16(deltas + 2 * low);
    const int range = table.u16(ranges + 2 * low);
    if (!range)
        return quint16(codeUnit + delta);
    const int at = ranges + 2 * low + range + 2 * (codeUnit - table.u16(starts + 2 * low));
    if (at < ranges + count * 2 || !table.contains(at, 2))
        return 0;
    const int glyph = table.u16(at);
    return glyph ? quint16(glyph + delta) : 0;
}

bool isVariationSelector(quint32 code)
{
    return (code >= 0x180b && code <= 0x180d) || code == 0x180f
        || (code >= 0xfe00 && code <= 0xfe0f) || (code >= 0xe0100 && code <= 0xe01ef);
}

bool validVariationMappings(Table table, qsizetype at, qsizetype headerEnd, int glyphCount,
                            bool defaults, qsizetype& remaining)
{
    if (!at)
        return true;
    if (at < headerEnd || !table.contains(at, 4))
        return false;
    const qsizetype count = table.u32(at);
    const int stride = defaults ? 4 : 5;
    if (count > remaining || count > (table.bytes.size() - at - 4) / stride)
        return false;
    remaining -= count;
    quint32 last = 0;
    for (qsizetype i = 0; i < count; ++i) {
        const auto record = at + 4 + i * stride;
        const auto first = table.u24(record);
        const auto end = first + (defaults ? table.u8(record + 3) : 0);
        if ((i && first <= last) || end > 0x10ffff || (first <= 0xdfff && end >= 0xd800)
            || (!defaults && (!table.u16(record + 3) || table.u16(record + 3) >= glyphCount)))
            return false;
        last = end;
    }
    return true;
}

bool validateVariations(Table table, int glyphCount)
{
    if (table.bytes.isEmpty())
        return true;
    const auto selectors = table.u32(6);
    const qsizetype end = 10 + qsizetype(selectors) * 11;
    if (selectors > 260 || !table.contains(0, end))
        return false;
    qsizetype remaining = table.bytes.size() / 4;
    quint32 last = 0;
    for (quint32 i = 0; i < selectors; ++i) {
        const qsizetype at = 10 + qsizetype(i) * 11;
        const auto selector = table.u24(at);
        if (selector <= last || !isVariationSelector(selector)
            || !validVariationMappings(table, table.u32(at + 3), end, glyphCount, true, remaining)
            || !validVariationMappings(table, table.u32(at + 7), end, glyphCount, false, remaining))
            return false;
        last = selector;
    }
    return true;
}

// Find the first sorted scalar or scalar range whose last value reaches code.
qsizetype findVariationRecord(Table table, qsizetype start, qsizetype count, int stride,
                             quint32 code, bool ranges = false)
{
    qsizetype low = 0, high = count;
    while (low < high) {
        const qsizetype mid = low + (high - low) / 2;
        const auto at = start + mid * stride;
        const auto end = table.u24(at) + (ranges ? table.u8(at + 3) : 0);
        if (end < code)
            low = mid + 1;
        else
            high = mid;
    }
    if (low == count || table.u24(start + low * stride) > code)
        return -1;
    return start + low * stride;
}

quint16 variationGlyph(Table table, quint32 code, quint32 selector, quint16 nominal)
{
    if (table.bytes.isEmpty())
        return 0;
    const auto record = findVariationRecord(table, 10, table.u32(6), 11, selector);
    if (record < 0)
        return 0;
    const qsizetype defaults = table.u32(record + 3);
    if (defaults && findVariationRecord(table, defaults + 4, table.u32(defaults), 4, code, true) >= 0)
        return nominal;
    const qsizetype alternate = table.u32(record + 7);
    if (alternate) {
        const auto at = findVariationRecord(table, alternate + 4, table.u32(alternate), 5, code);
        if (at >= 0)
            return table.u16(at + 3);
    }
    // CoreText consumes a registered selector even when the base has no
    // entry in either list. Leave the nominal mapping intact in that case.
    return nominal;
}

std::optional<QList<quint16>> readCoverage(Table table, qsizetype coverage, int glyphCount)
{
    if (!table.contains(coverage, 4))
        return std::nullopt;
    const int format = table.u16(coverage);
    const int count = table.u16(coverage + 2);
    const int stride = format == 1 ? 2 : 6;
    if ((format != 1 && format != 2) || !table.contains(coverage + 4, count * stride))
        return std::nullopt;
    QList<quint16> glyphs;
    int last = -1;
    for (int i = 0; i < count; ++i) {
        const auto at = coverage + 4 + i * stride;
        const int start = table.u16(at);
        const int end = format == 1 ? start : table.u16(at + 2);
        if (start <= last || end < start || end >= glyphCount || end - start + 1 > 8192 - glyphs.size()
            || (format == 2 && table.u16(at + 4) != glyphs.size()))
            return std::nullopt;
        for (int glyph = start; glyph <= end; ++glyph)
            glyphs.append(quint16(glyph));
        last = end;
    }
    return glyphs;
}

struct Ligature {
    QList<quint16> components;
    quint16 glyph;
};
using Substitutions = QHash<quint16, QList<Ligature>>;

bool readLigatures(Table table, qsizetype offset, int glyphCount, Substitutions& rules, int& remaining)
{
    if (!table.contains(offset, 6) || table.u16(offset) != 1)
        return false;
    const auto coverage = offset + table.u16(offset + 2);
    const int count = table.u16(offset + 4);
    const auto mapped = readCoverage(table, coverage, glyphCount);
    if (!mapped || mapped->size() != count || !table.contains(offset + 6, count * 2))
        return false;
    const auto& starters = *mapped;
    for (int i = 0; i < count; ++i) {
        const auto set = offset + table.u16(offset + 6 + i * 2);
        if (!table.contains(set, 2))
            return false;
        const int entries = table.u16(set);
        if (!table.contains(set + 2, entries * 2) || (remaining -= entries) < 0)
            return false;
        for (int j = 0; j < entries; ++j) {
            const auto ligature = set + table.u16(set + 2 + j * 2);
            if (!table.contains(ligature, 4))
                return false;
            const quint16 output = table.u16(ligature);
            const int size = table.u16(ligature + 2) - 1;
            if (!output || output >= glyphCount || size < 1 || size > 63
                || !table.contains(ligature + 4, size * 2) || (remaining -= size) < 0)
                return false;
            Ligature entry{{}, output};
            for (int k = 0; k < size; ++k) {
                const auto glyph = table.u16(ligature + 4 + k * 2);
                if (!glyph || glyph >= glyphCount)
                    return false;
                entry.components.append(glyph);
            }
            rules[starters[i]].append(std::move(entry));
        }
    }
    return true;
}

struct LayoutLookups {
    qsizetype lookupList = 0;
    QList<quint16> defaults;
    QList<quint16> localized;
    QList<quint16> attachments;
};

void sortUnique(QList<quint16>& values)
{
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
}

std::optional<QHash<int, qsizetype>> featureOverrides(Table table, qsizetype variations,
                                                     int featureCount, const QList<qreal>& coordinates)
{
    QHash<int, qsizetype> overrides;
    if (!variations)
        return overrides;
    if (!table.contains(variations, 8) || table.u32(variations) != 0x00010000)
        return {};
    const auto count = table.u32(variations + 4);
    constexpr int conditionLimit = 4096;
    if (count > conditionLimit || !table.contains(variations + 8, qsizetype(count) * 8))
        return {};
    int remaining = conditionLimit;
    for (quint32 i = 0; i < count; ++i) {
        const auto record = variations + 8 + qsizetype(i) * 8;
        const auto setOffset = table.u32(record);
        if (setOffset) {
            const auto set = variations + setOffset;
            if (!table.contains(set, 2))
                return {};
            const int conditions = table.u16(set);
            if ((remaining -= conditions) < 0 || !table.contains(set + 2, conditions * 4))
                return {};
            bool matches = true;
            for (int c = 0; c < conditions && matches; ++c) {
                const auto relative = table.u32(set + 2 + c * 4);
                const auto condition = set + relative;
                // Unknown condition types can have backend-specific semantics.
                if (!relative || !table.contains(condition, 8) || table.u16(condition) != 1)
                    return {};
                const int axis = table.u16(condition + 2);
                const auto lower = qint16(table.u16(condition + 4));
                const auto upper = qint16(table.u16(condition + 6));
                matches = axis < coordinates.size() && lower <= coordinates.at(axis) && coordinates.at(axis) <= upper;
            }
            if (!matches)
                continue;
        }
        const auto substitutionOffset = table.u32(record + 4);
        if (!substitutionOffset)
            return overrides;
        const auto substitutions = variations + substitutionOffset;
        if (!table.contains(substitutions, 6))
            return {};
        if (table.u16(substitutions) != 1)
            continue;
        const int replacements = table.u16(substitutions + 4);
        if (replacements > featureCount || !table.contains(substitutions + 6, replacements * 6))
            return {};
        int previous = -1;
        for (int j = 0; j < replacements; ++j) {
            const auto replacement = substitutions + 6 + j * 6;
            const int feature = table.u16(replacement);
            const auto relative = table.u32(replacement + 2);
            if (feature <= previous || feature >= featureCount || relative < quint32(6 + replacements * 6))
                return {};
            const auto alternate = substitutions + relative;
            if (!table.contains(alternate, 4))
                return {};
            overrides.insert(feature, alternate);
            previous = feature;
        }
        return overrides;
    }
    return overrides;
}

std::optional<LayoutLookups> readLayoutLookups(Table table, bool positioning, QByteArrayView writingScript,
                                               const QList<qreal>& coordinates)
{
    if (table.bytes.isEmpty())
        return LayoutLookups{};
    if (!table.contains(0, 10) || table.u16(0) != 1 || table.u16(2) > 1)
        return {};
    const bool hasVariationsOffset = table.u16(2) == 1;
    if (hasVariationsOffset && !table.contains(10, 4))
        return {};
    const qsizetype scripts = table.u16(4);
    const qsizetype features = table.u16(6);
    const qsizetype lookups = table.u16(8);
    if (!table.contains(scripts, 2) || !table.contains(features, 2) || !table.contains(lookups, 2)
        || !table.contains(lookups + 2, table.u16(lookups) * 2))
        return std::nullopt;
    const int count = table.u16(features);
    if (count > 256 || !table.contains(features + 2, count * 6))
        return std::nullopt;

    const auto overrides = featureOverrides(table, hasVariationsOffset ? table.u32(10) : 0, count, coordinates);
    if (!overrides)
        return {};
    QList<QList<quint16>> featureLookups(count);
    QList<bool> local(count);
    QList<bool> attachment(count);
    for (int i = 0; i < count; ++i) {
        const auto record = features + 2 + i * 6;
        const auto tag = table.bytes.sliced(record, 4);
        if (!positioning && (tag == "dlig" || tag == "frac" || tag == "fwid" || tag == "pwid"
            || tag == "trad" || tag == "vert" || tag == "vrt2" || tag == "dnom" || tag == "numr" || tag == "rtlm"))
            continue;
        attachment[i] = positioning && (tag == "mark" || tag == "mkmk");
        if (positioning ? tag != "kern" && !attachment[i]
            : tag != "liga" && tag != "clig" && tag != "rlig" && tag != "ccmp" && tag != "calt" && tag != "locl")
            return std::nullopt;
        local[i] = tag == "locl";
        const auto feature = overrides->value(i, features + table.u16(record + 4));
        if (!table.contains(feature, 4) || table.u16(feature + 2) > 64
            || !table.contains(feature + 4, table.u16(feature + 2) * 2))
            return std::nullopt;
        for (int j = 0; j < table.u16(feature + 2); ++j)
            featureLookups[i].append(table.u16(feature + 4 + j * 2));
    }

    LayoutLookups result;
    result.lookupList = lookups;
    bool haveCommon = false;
    const auto acceptLanguage = [&](qsizetype language) {
        if (!table.contains(language, 6) || table.u16(language) || table.u16(language + 2) != 0xffff
            || table.u16(language + 4) > count || !table.contains(language + 6, table.u16(language + 4) * 2))
            return false;
        QList<quint16> active;
        QList<quint16> attachments;
        for (int i = 0; i < table.u16(language + 4); ++i) {
            const int index = table.u16(language + 6 + i * 2);
            if (index >= count)
                return false;
            (local[index] ? result.localized : attachment[index] ? attachments : active).append(featureLookups[index]);
        }
        sortUnique(active);
        sortUnique(attachments);
        if (haveCommon)
            return result.defaults == active && result.attachments == attachments;
        haveCommon = true;
        result.defaults = std::move(active);
        result.attachments = std::move(attachments);
        return true;
    };

    const int scriptCount = table.u16(scripts);
    if (scriptCount > 64 || !table.contains(scripts + 2, scriptCount * 6))
        return std::nullopt;
    bool hasWritingScript = false, hasDefault = false;
    for (int i = 0; i < scriptCount; ++i) {
        const auto record = scripts + 2 + 6 * i;
        const auto tag = table.bytes.sliced(record, 4);
        if (tag != writingScript && tag != "DFLT")
            continue;
        hasWritingScript |= tag == writingScript;
        hasDefault |= tag == "DFLT";
        const auto script = scripts + table.u16(record + 4);
        if (!table.contains(script, 4) || !table.u16(script) || table.u16(script + 2) > 64
            || !table.contains(script + 4, table.u16(script + 2) * 6)
            || !acceptLanguage(script + table.u16(script)))
            return std::nullopt;
        for (int j = 0; j < table.u16(script + 2); ++j) {
            if (!acceptLanguage(script + table.u16(script + 8 + 6 * j)))
                return std::nullopt;
        }
    }

    sortUnique(result.localized);
    const auto lookupCount = result.defaults.size() + result.localized.size() + result.attachments.size();
    if (lookupCount && (!hasWritingScript || !hasDefault))
        return std::nullopt;
    if (lookupCount > 32)
        return std::nullopt;
    return result;
}

template<typename ReadSubtable>
bool visitLookup(Table table, qsizetype list, int id, int extension, int allowedFlags, ReadSubtable readSubtable)
{
    if (id >= table.u16(list))
        return false;
    const auto lookup = list + table.u16(list + 2 + id * 2);
    if (!table.contains(lookup, 6) || (table.u16(lookup + 2) & ~allowedFlags))
        return false;
    const int kind = table.u16(lookup);
    const int subtables = table.u16(lookup + 4);
    if (!subtables || subtables > 64 || !table.contains(lookup + 6, subtables * 2))
        return false;
    for (int i = 0; i < subtables; ++i) {
        auto sub = lookup + table.u16(lookup + 6 + i * 2);
        int type = kind;
        if (kind == extension) {
            if (!table.contains(sub, 8) || table.u16(sub) != 1)
                return false;
            type = table.u16(sub + 2);
            sub += table.u32(sub + 4);
        }
        if (!table.contains(sub, 4) || !readSubtable(sub, type))
            return false;
    }
    return true;
}

bool appendGuard(Table table, qsizetype sub, int type, int glyphCount, QSet<quint16>& guarded)
{
    const int format = table.u16(sub);
    qsizetype field = sub + 2;
    if (type == 6 && format == 3) {
        // The first input coverage follows the backtrack coverages.
        const auto inputs = sub + 4 + table.u16(sub + 2) * 2;
        if (!table.contains(inputs, 4) || !table.u16(inputs))
            return false;
        field = inputs + 2;
    } else if (type < 1 || type > 4) {
        if (type != 6 || (format != 1 && format != 2))
            return false;
    }
    const auto coverage = readCoverage(table, sub + table.u16(field), glyphCount);
    if (!coverage)
        return false;
    guarded.unite(QSet<quint16>(coverage->cbegin(), coverage->cend()));
    return true;
}

struct GlyphClass {
    quint16 first;
    quint16 last;
    quint16 index;
};

int classOf(const QList<GlyphClass>& ranges, quint16 glyph)
{
    const auto entry = std::lower_bound(ranges.cbegin(), ranges.cend(), glyph,
        [](const GlyphClass& range, quint16 value) { return range.last < value; });
    return entry != ranges.cend() && entry->first <= glyph ? entry->index : 0;
}

bool readClasses(Table table, qsizetype at, int glyphCount, int classes, QList<GlyphClass>& ranges)
{
    if (!table.contains(at, 4))
        return false;
    if (table.u16(at) == 1) {
        if (!table.contains(at, 6))
            return false;
        const int start = table.u16(at + 2);
        const int count = table.u16(at + 4);
        if (start + count > glyphCount || !table.contains(at + 6, count * 2))
            return false;
        for (int i = 0; i < count; ++i) {
            const auto index = table.u16(at + 6 + i * 2);
            if (index >= classes)
                return false;
            if (index)
                ranges.append({quint16(start + i), quint16(start + i), index});
        }
        return true;
    }
    const int count = table.u16(at + 2);
    if (table.u16(at) != 2 || !table.contains(at + 4, count * 6))
        return false;
    int last = -1;
    for (int i = 0; i < count; ++i) {
        const auto record = at + 4 + i * 6;
        const auto first = table.u16(record);
        const auto end = table.u16(record + 2);
        const auto index = table.u16(record + 4);
        if (first <= last || first > end || end >= glyphCount || index >= classes)
            return false;
        if (index)
            ranges.append({first, end, index});
        last = end;
    }
    return true;
}

struct ChainAction {
    quint16 inputIndex;
    quint16 lookup;
};

struct ChainRule {
    QList<quint16> before;
    QList<quint16> input;
    QList<quint16> after;
    QList<ChainAction> actions;
};

struct ClassChain {
    QList<quint16> coverage;
    QList<GlyphClass> beforeClasses;
    QList<GlyphClass> inputClasses;
    QList<GlyphClass> afterClasses;
    QHash<quint16, QList<ChainRule>> rules;
};

using SingleSubstitutions = QHash<quint16, quint16>;

struct MarkFiltering {
    bool ignoreMarks = false;
    std::optional<QList<quint16>> markFilter;

    bool ignores(quint16 mark) const
    {
        return ignoreMarks || (markFilter && !std::binary_search(markFilter->cbegin(), markFilter->cend(), mark));
    }
};

struct SubstitutionLookup {
    SingleSubstitutions single;
    Substitutions ligatures;
    QList<ClassChain> classChains;
    MarkFiltering filtering;
};

bool readSingleSubstitution(Table table, qsizetype offset, int glyphCount, SingleSubstitutions& rules, int& remaining)
{
    if (!table.contains(offset, 6))
        return false;
    const int format = table.u16(offset);
    const auto coverage = readCoverage(table, offset + table.u16(offset + 2), glyphCount);
    if (!coverage || (format != 1 && format != 2) || (remaining -= coverage->size()) < 0
        || (format == 2 && (table.u16(offset + 4) != coverage->size()
            || !table.contains(offset + 6, coverage->size() * 2))))
        return false;
    for (qsizetype i = 0; i < coverage->size(); ++i) {
        const auto input = coverage->at(i);
        const auto output = format == 1 ? quint16(input + table.u16(offset + 4)) : table.u16(offset + 6 + i * 2);
        if (!output || output >= glyphCount)
            return false;
        rules.tryEmplace(input, output); // First matching subtable wins.
    }
    return true;
}

bool readClassSequence(Table table, qsizetype& offset, QList<quint16>& sequence, int first, int& remaining)
{
    if (!table.contains(offset, 2))
        return false;
    const int count = table.u16(offset) - first;
    offset += 2;
    if (count < 0 || count > 127 || !table.contains(offset, count * 2) || (remaining -= count) < 0)
        return false;
    for (int i = 0; i < count; ++i, offset += 2)
        sequence.append(table.u16(offset));
    return true;
}

bool readClassChain(Table table, qsizetype offset, int glyphCount, ClassChain& chain,
                    QSet<quint16>& referenced, int& remaining)
{
    if (!table.contains(offset, 12))
        return false;
    auto coverage = readCoverage(table, offset + table.u16(offset + 2), glyphCount);
    const int sets = table.u16(offset + 10);
    if (!coverage || (remaining -= coverage->size() + sets) < 0 || !table.contains(offset + 12, sets * 2)
        || !readClasses(table, offset + table.u16(offset + 4), glyphCount, 65536, chain.beforeClasses)
        || !readClasses(table, offset + table.u16(offset + 6), glyphCount, 65536, chain.inputClasses)
        || !readClasses(table, offset + table.u16(offset + 8), glyphCount, 65536, chain.afterClasses))
        return false;
    remaining -= chain.beforeClasses.size() + chain.inputClasses.size() + chain.afterClasses.size();
    if (remaining < 0)
        return false;
    chain.coverage = std::move(*coverage);
    for (int i = 0; i < sets; ++i) {
        const auto relative = table.u16(offset + 12 + i * 2);
        if (!relative)
            continue;
        const auto set = offset + relative;
        if (!table.contains(set, 2))
            return false;
        const int count = table.u16(set);
        if ((remaining -= count) < 0 || !table.contains(set + 2, count * 2))
            return false;
        auto& rules = chain.rules[quint16(i)];
        for (int j = 0; j < count; ++j) {
            auto rule = set + table.u16(set + 2 + j * 2);
            ChainRule item;
            if (!readClassSequence(table, rule, item.before, 0, remaining)
                || !readClassSequence(table, rule, item.input, 1, remaining)
                || !readClassSequence(table, rule, item.after, 0, remaining)
                || !table.contains(rule, 2))
                return false;
            const int actions = table.u16(rule);
            if ((remaining -= actions) < 0 || !table.contains(rule + 2, actions * 4))
                return false;
            for (int k = 0; k < actions; ++k) {
                const auto inputIndex = table.u16(rule + 2 + k * 4);
                const auto lookup = table.u16(rule + 4 + k * 4);
                if (inputIndex > item.input.size())
                    return false;
                item.actions.append({inputIndex, lookup});
                referenced.insert(lookup);
            }
            rules.append(std::move(item));
        }
    }
    return true;
}

std::optional<QList<quint16>> readMarkFilter(Table gdef, int index, int glyphCount)
{
    if (!gdef.contains(0, 14) || gdef.u16(0) != 1 || gdef.u16(2) < 2)
        return {};
    const auto sets = gdef.u16(12);
    if (!sets || !gdef.contains(sets, 4) || gdef.u16(sets) != 1)
        return {};
    const int count = gdef.u16(sets + 2);
    if (index >= count || !gdef.contains(sets + 4, count * 4))
        return {};
    const auto offset = gdef.u32(sets + 4 + index * 4);
    if (offset < quint32(4 + count * 4))
        return {};
    return readCoverage(gdef, sets + qsizetype(offset), glyphCount);
}

bool readMarkFiltering(Table table, qsizetype at, Table gdef, int glyphCount,
                       MarkFiltering& filtering, int& remaining)
{
    const int flags = table.u16(at + 2);
    filtering.ignoreMarks = flags & 8;
    if (!(flags & 0x10))
        return true;
    const auto index = at + 6 + table.u16(at + 4) * 2;
    if (!table.contains(index, 2))
        return false;
    filtering.markFilter = readMarkFilter(gdef, table.u16(index), glyphCount);
    return filtering.markFilter && (remaining -= filtering.markFilter->size()) >= 0;
}

bool readSubstitutions(Table table, Table gdef, int glyphCount, QByteArrayView writingScript, const QList<qreal>& coordinates,
                       QList<SubstitutionLookup>& substitutions,
                       QHash<quint16, SingleSubstitutions>& singles, QSet<quint16>& guarded)
{
    const auto layout = readLayoutLookups(table, false, writingScript, coordinates);
    if (!layout)
        return false;
    int remaining = 8192;
    QSet<quint16> referenced;
    for (const auto id : layout->defaults) {
        SubstitutionLookup lookup;
        if (!visitLookup(table, layout->lookupList, id, 7, 0x18, [&](qsizetype sub, int type) {
            if (type == 1)
                return readSingleSubstitution(table, sub, glyphCount, lookup.single, remaining);
            if (type == 4)
                return readLigatures(table, sub, glyphCount, lookup.ligatures, remaining);
            if (type == 6 && table.u16(sub) == 2) {
                ClassChain chain;
                if (!readClassChain(table, sub, glyphCount, chain, referenced, remaining))
                    return false;
                lookup.classChains.append(std::move(chain));
                return true;
            }
            return appendGuard(table, sub, type, glyphCount, guarded);
        }))
            return false;
        const int kinds = !lookup.single.isEmpty() + !lookup.ligatures.isEmpty() + !lookup.classChains.isEmpty();
        const auto at = layout->lookupList + table.u16(layout->lookupList + 2 + id * 2);
        if (kinds > 1 || (table.u16(at + 2) && lookup.ligatures.isEmpty())
            || !readMarkFiltering(table, at, gdef, glyphCount, lookup.filtering, remaining))
            return false;
        if (kinds)
            substitutions.append(std::move(lookup));
    }
    for (const auto id : layout->localized) {
        if (!visitLookup(table, layout->lookupList, id, 7, 0, [&](qsizetype sub, int type) {
            return appendGuard(table, sub, type, glyphCount, guarded);
        }))
            return false;
    }
    for (const auto id : referenced) {
        SingleSubstitutions lookup;
        if (!visitLookup(table, layout->lookupList, id, 7, 0, [&](qsizetype sub, int type) {
            return type == 1 && readSingleSubstitution(table, sub, glyphCount, lookup, remaining);
        }))
            return false;
        singles.insert(id, std::move(lookup));
    }
    return true;
}

struct PositioningScale {
    int ppem;
    int scaledPixels;
    qreal units;
    SfntVariation::VariationStore* variations;
};

std::optional<qreal> deviceDelta(Table table, qsizetype at, const PositioningScale& size, bool invert = false)
{
    if (!table.contains(at, 6))
        return std::nullopt;
    const int format = table.u16(at + 4);
    const int scale = invert ? -size.scaledPixels : size.scaledPixels;
    if (format == 0x8000) {
        if (!size.variations)
            return 0;
        const auto delta = size.variations->delta(table.u32(at));
        const auto adjusted = delta * scale / size.units;
        if (size.variations->invalid() || size.variations->exhausted() || qAbs(adjusted) > std::numeric_limits<int>::max() / 4)
            return std::nullopt;
        return adjusted;
    }
    const int ppem = size.ppem;
    const int first = table.u16(at);
    const int last = table.u16(at + 2);
    if (format < 1 || format > 3 || last < first)
        return std::nullopt;
    const int bits = 1 << format;
    const int perWord = 16 / bits;
    if (!table.contains(at + 6, ((last - first) / perWord + 1) * 2))
        return std::nullopt;
    if (!ppem || ppem < first || ppem > last)
        return 0;
    const int index = ppem - first;
    const int modulus = 1 << bits;
    int delta = (table.u16(at + 6 + index / perWord * 2) >> (16 - (index % perWord + 1) * bits)) & (modulus - 1);
    if (delta >= modulus / 2)
        delta -= modulus;
    return delta * scale / ppem;
}

struct GlyphAdjustment {
    qint64 x = 0;
    qint64 y = 0;
    qint64 advance = 0;
    qsizetype parent = -1;
};

struct PairPositioning {
    QByteArray bytes;
    quint16 firstFormat = 0;
    quint16 secondFormat = 0;
    int valueSize = 0;
    QList<qsizetype> pairSets;
    QList<quint16> coverage;
    QList<GlyphClass> leftClasses;
    QList<GlyphClass> rightClasses;
    qsizetype subtable = 0;
    int columns = 0;
    QHash<qsizetype, int> devices;

    struct Values {
        qsizetype offset;
        qsizetype deviceBase;
    };

    std::optional<Values> pairValues(quint16 left, quint16 right) const
    {
        const auto first = std::lower_bound(coverage.cbegin(), coverage.cend(), left);
        if (first == coverage.cend() || *first != left)
            return std::nullopt;
        if (columns)
            return Values{subtable + 16 + valueSize * (classOf(leftClasses, left) * columns + classOf(rightClasses, right)),
                          subtable};
        const Table table{bytes};
        const auto set = pairSets.at(first - coverage.cbegin());
        int low = 0, high = table.u16(set);
        const auto records = set + 2;
        while (low < high) {
            const int mid = (low + high) / 2;
            const auto at = records + mid * (2 + valueSize);
            const auto glyph = table.u16(at);
            if (glyph == right)
                return Values{at + 2, set};
            if (glyph < right)
                low = mid + 1;
            else
                high = mid;
        }
        return std::nullopt;
    }

    void apply(Values values, qint64 scale, GlyphAdjustment& first, GlyphAdjustment& second) const
    {
        const Table table{bytes};
        auto offset = values.offset;
        const auto applyValue = [&](quint16 format, GlyphAdjustment& glyph) {
            const auto read = [&] {
                const auto value = qint16(table.u16(offset));
                offset += 2;
                return value;
            };
            if (format & 1)
                glyph.x += (read() * scale + 32768) >> 16;
            if (format & 2)
                glyph.y += (-read() * scale + 32768) >> 16;
            if (format & 4)
                glyph.advance += (read() * scale + 32768) >> 16;
            if (format & 8)
                offset += 2; // yAdvance does not move the pen in horizontal layout.
            const auto readDevice = [&] {
                const auto device = table.u16(offset);
                offset += 2;
                return device ? devices.value(values.deviceBase + device) : 0;
            };
            if (format & 0x10)
                glyph.x += readDevice();
            if (format & 0x20)
                glyph.y -= readDevice();
            if (format & 0x40)
                glyph.advance += readDevice();
            if (format & 0x80)
                offset += 2;
        };
        applyValue(firstFormat, first);
        applyValue(secondFormat, second);
    }
};

bool readPairs(const QByteArray& bytes, qsizetype sub, int glyphCount, const PositioningScale& size,
               PairPositioning& result, int& remaining)
{
    const Table table{bytes};
    if (!table.contains(sub, 10))
        return false;
    result.firstFormat = table.u16(sub + 4);
    result.secondFormat = table.u16(sub + 6);
    if ((result.firstFormat | result.secondFormat) & ~0xff)
        return false;
    result.valueSize = 2 * (qPopulationCount(result.firstFormat) + qPopulationCount(result.secondFormat));
    result.bytes = bytes;
    result.subtable = sub;
    const auto readDevices = [&](qsizetype offset, qsizetype base) {
        for (const auto format : {result.firstFormat, result.secondFormat}) {
            offset += 2 * qPopulationCount(quint16(format & 0x0f));
            for (int count = qPopulationCount(quint16(format & 0xf0)); count; --count, offset += 2) {
                const auto relative = table.u16(offset);
                const auto at = base + relative;
                if (!relative || result.devices.contains(at))
                    continue;
                const auto delta = deviceDelta(table, at, size);
                if (!delta)
                    return false;
                result.devices.insert(at, int(std::lround(*delta)));
            }
        }
        return true;
    };
    const bool hasDevices = (result.firstFormat | result.secondFormat) & 0xf0;
    auto glyphs = readCoverage(table, sub + table.u16(sub + 2), glyphCount);
    if (!glyphs)
        return false;
    result.coverage = std::move(*glyphs);
    if (table.u16(sub) == 1) {
        const int sets = table.u16(sub + 8);
        if (sets != result.coverage.size() || !table.contains(sub + 10, sets * 2))
            return false;
        result.pairSets.reserve(sets);
        for (int i = 0; i < sets; ++i) {
            const auto set = sub + table.u16(sub + 10 + i * 2);
            if (!table.contains(set, 2))
                return false;
            const int count = table.u16(set);
            const int recordSize = 2 + result.valueSize;
            if (!table.contains(set + 2, count * recordSize) || (remaining -= count) < 0)
                return false;
            result.pairSets.append(set);
            int last = -1;
            for (int j = 0; j < count; ++j) {
                const auto at = set + 2 + j * recordSize;
                const auto right = table.u16(at);
                if (right <= last || right >= glyphCount || (hasDevices && !readDevices(at + 2, set)))
                    return false;
                last = right;
            }
        }
        return true;
    }

    if (table.u16(sub) != 2 || !table.contains(sub, 16))
        return false;
    const int rows = table.u16(sub + 12);
    const int columns = table.u16(sub + 14);
    if (!rows || !columns || rows > remaining / columns || !table.contains(sub + 16, rows * columns * result.valueSize)
        || !readClasses(table, sub + table.u16(sub + 8), glyphCount, rows, result.leftClasses)
        || !readClasses(table, sub + table.u16(sub + 10), glyphCount, columns, result.rightClasses))
        return false;
    remaining -= rows * columns;
    result.columns = columns;
    if (hasDevices) {
        for (int i = 0; i < rows * columns; ++i) {
            if (!readDevices(sub + 16 + i * result.valueSize, sub))
                return false;
        }
    }
    return true;
}

struct MarkAnchor {
    QPoint design;
    QPointF device;
};

struct MarkPositioning {
    struct Mark {
        int anchorClass;
        MarkAnchor anchor;
    };
    QList<quint16> markCoverage;
    QList<quint16> parentCoverage;
    QList<Mark> marks;
    QList<std::optional<MarkAnchor>> parentAnchors;
    QList<int> componentEnds;
    int classes = 0;

    std::optional<QPoint> offset(quint16 parent, quint16 mark, float scale, int component) const
    {
        const auto markEntry = std::lower_bound(markCoverage.cbegin(), markCoverage.cend(), mark);
        const auto parentEntry = std::lower_bound(parentCoverage.cbegin(), parentCoverage.cend(), parent);
        if (markEntry == markCoverage.cend() || *markEntry != mark
            || parentEntry == parentCoverage.cend() || *parentEntry != parent)
            return std::nullopt;
        const auto& record = marks.at(markEntry - markCoverage.cbegin());
        const auto parentIndex = parentEntry - parentCoverage.cbegin();
        auto row = parentIndex;
        if (!componentEnds.isEmpty()) {
            const int end = componentEnds.at(parentIndex);
            const int first = parentIndex ? componentEnds.at(parentIndex - 1) : 0;
            row = component > 0 ? qMin(end, first + component) - 1 : end - 1;
        }
        const auto& anchor = parentAnchors.at(row * classes + record.anchorClass);
        if (!anchor)
            return std::nullopt;
        // Round the difference of the scaled coordinates, as in the existing
        // shaper. Scaling the difference first can change a half-unit result.
        const auto parentX = float(anchor->design.x()) * scale + float(anchor->device.x());
        const auto parentY = float(-anchor->design.y()) * scale + float(anchor->device.y());
        const auto markX = float(record.anchor.design.x()) * scale + float(record.anchor.device.x());
        const auto markY = float(-record.anchor.design.y()) * scale + float(record.anchor.device.y());
        return QPoint(int(std::lround(parentX - markX)), int(std::lround(parentY - markY)));
    }
};

std::optional<MarkAnchor> readAnchor(Table table, qsizetype at, const PositioningScale& size)
{
    if (!table.contains(at, 6))
        return std::nullopt;
    MarkAnchor anchor{{qint16(table.u16(at + 2)), qint16(table.u16(at + 4))}, {}};
    if (table.u16(at) == 1)
        return anchor;
    if (table.u16(at) != 3 || !table.contains(at, 10))
        return std::nullopt;
    const auto x = table.u16(at + 6);
    const auto y = table.u16(at + 8);
    const auto dx = x ? deviceDelta(table, at + x, size) : std::optional<qreal>(0);
    const auto dy = y ? deviceDelta(table, at + y, size, true) : std::optional<qreal>(0);
    if (!dx || !dy)
        return std::nullopt;
    anchor.device = QPointF(*dx, *dy);
    return anchor;
}

bool readMarkPositioning(Table table, qsizetype sub, int type, int glyphCount, const PositioningScale& size,
                         MarkPositioning& result, int& remaining)
{
    if (!table.contains(sub, 12) || table.u16(sub) != 1)
        return false;
    for (int field : {2, 4, 8, 10}) {
        if (!table.u16(sub + field))
            return false;
    }
    auto marks = readCoverage(table, sub + table.u16(sub + 2), glyphCount);
    auto parents = readCoverage(table, sub + table.u16(sub + 4), glyphCount);
    const int classes = table.u16(sub + 6);
    const auto markArray = sub + table.u16(sub + 8);
    const auto parentArray = sub + table.u16(sub + 10);
    if (!marks || !parents || classes <= 0 || !table.contains(markArray, 2) || !table.contains(parentArray, 2))
        return false;
    const int markCount = table.u16(markArray);
    const int parentCount = table.u16(parentArray);
    if (markCount != marks->size() || parentCount != parents->size() || markCount > remaining
        || parentCount > (remaining - markCount) / classes)
        return false;
    if (!table.contains(markArray + 2, markCount * 4))
        return false;
    remaining -= markCount;
    result.markCoverage = std::move(*marks);
    result.parentCoverage = std::move(*parents);
    result.classes = classes;
    result.marks.reserve(markCount);
    for (int i = 0; i < markCount; ++i) {
        const auto entry = markArray + 2 + i * 4;
        const int anchorClass = table.u16(entry);
        const auto offset = table.u16(entry + 2);
        const auto anchor = offset ? readAnchor(table, markArray + offset, size) : std::nullopt;
        if (anchorClass >= classes || !anchor)
            return false;
        result.marks.append({anchorClass, *anchor});
    }
    const auto appendRows = [&](qsizetype offsets, qsizetype anchorBase, int rows) {
        if (!rows || rows > remaining / classes || !table.contains(offsets, rows * classes * 2))
            return false;
        const int count = rows * classes;
        remaining -= count;
        for (int i = 0; i < count; ++i) {
            const auto offset = table.u16(offsets + i * 2);
            const auto anchor = offset ? readAnchor(table, anchorBase + offset, size) : std::nullopt;
            if (offset && !anchor)
                return false;
            result.parentAnchors.append(anchor);
        }
        return true;
    };
    if (type != 5)
        return !parentCount || appendRows(parentArray + 2, parentArray, parentCount);

    if (!table.contains(parentArray + 2, parentCount * 2))
        return false;
    result.componentEnds.reserve(parentCount);
    for (int i = 0; i < parentCount; ++i) {
        const auto offset = table.u16(parentArray + 2 + i * 2);
        const auto ligature = parentArray + offset;
        if (offset < 2 + parentCount * 2 || !table.contains(ligature, 2))
            return false;
        const int rows = table.u16(ligature);
        const auto firstRow = result.parentAnchors.size() / classes;
        if (!appendRows(ligature + 2, ligature, rows))
            return false;
        result.componentEnds.append(int(firstRow) + rows);
    }
    return true;
}

struct PositioningLookup {
    QList<PairPositioning> pairs;
    QList<MarkPositioning> marks;
    MarkFiltering filtering;
    int attachmentType = 0;
};

bool readPositioning(const QByteArray& bytes, Table gdef, int glyphCount, const PositioningScale& size, const QList<qreal>& coordinates,
                     QList<PositioningLookup>& positioning, QSet<quint16>& markCoverage)
{
    const Table table{bytes};
    const auto layout = readLayoutLookups(table, true, "latn", coordinates);
    if (!layout)
        return false;
    const auto& markLookups = layout->attachments;
    auto lookups = layout->defaults;
    lookups.append(markLookups);
    sortUnique(lookups);
    int remaining = 65536;
    for (const int id : lookups) {
        PositioningLookup lookup;
        const bool markLookup = std::binary_search(markLookups.cbegin(), markLookups.cend(), id);
        if (markLookup && std::binary_search(layout->defaults.cbegin(), layout->defaults.cend(), id))
            return false;
        if (!visitLookup(table, layout->lookupList, id, 9, markLookup ? 0x18 : 8, [&](qsizetype sub, int type) {
            if (markLookup) {
                MarkPositioning marks;
                if (type < 4 || type > 6 || (lookup.attachmentType && lookup.attachmentType != type)
                    || !readMarkPositioning(table, sub, type, glyphCount, size, marks, remaining))
                    return false;
                lookup.attachmentType = type;
                markCoverage.unite(QSet<quint16>(marks.markCoverage.cbegin(), marks.markCoverage.cend()));
                lookup.marks.append(std::move(marks));
                return true;
            }
            PairPositioning pairs;
            if (type != 2 || !readPairs(bytes, sub, glyphCount, size, pairs, remaining))
                return false;
            lookup.pairs.append(std::move(pairs));
            return true;
        }))
            return false;
        const auto at = layout->lookupList + table.u16(layout->lookupList + 2 + id * 2);
        if (!readMarkFiltering(table, at, gdef, glyphCount, lookup.filtering, remaining))
            return false;
        positioning.append(std::move(lookup));
    }
    return true;
}

struct FontCoverage {
    AsciiMap ascii{};
    QByteArray cmap, variations;
    int glyphCount = 0;

    quint16 glyph(quint32 code, quint32 selector) const
    {
        const auto index = code >= firstAscii && code <= lastAscii ? ascii[code - firstAscii] : cmapGlyph({cmap}, code);
        const auto nominal = index < glyphCount ? index : quint16(0);
        return selector ? variationGlyph({variations}, code, selector, nominal) : nominal;
    }
};

FontCoverage readFontCoverage(const QRawFont& face)
{
    const auto* engine = QRawFontPrivate::get(face)->fontEngine;
    uint size = 0;
    if (!engine->getSfntTableData(qFromBigEndian<quint32>("cmap"), nullptr, &size) || size > 1024 * 1024)
        return {};
    const int glyphCount = int(face.glyphCount());
    const auto cmap = face.fontTable("cmap");
    const auto selected = selectCmap({cmap});
    FontCoverage coverage;
    if (glyphCount <= 0 || glyphCount > 65535 || !selected
        || !validateVariations(selected->variations, glyphCount))
        return {};
    const auto nominal = selected->nominal;
    if (!(nominal.u16(0) == 12 ? mapFormat12(nominal, coverage.ascii) : mapFormat4(nominal, coverage.ascii)))
        return {};
    coverage.cmap = nominal.bytes.toByteArray();
    coverage.variations = selected->variations.bytes.toByteArray();
    coverage.glyphCount = glyphCount;
    return coverage;
}

FontCoverage coverageFor(const QRawFont& face)
{
    static thread_local QCache<QRawFont, FontCoverage> cache(32);
    if (const auto* cached = cache.object(face))
        return *cached;
    auto coverage = readFontCoverage(face);
    cache.insert(face, new FontCoverage(coverage));
    return coverage;
}

struct FontData {
    QList<SubstitutionLookup> substitutions;
    QHash<quint16, SingleSubstitutions> singles;
    QSet<quint16> guarded;
    QList<PositioningLookup> positioning;
    QSet<quint16> markCoverage;
    QList<GlyphClass> glyphClasses;
    bool hasGlyphClasses = false;
    QByteArray metrics;
    QByteArray widthVariations;
    QList<qreal> widthCoordinates;
    bool usePhantomWidths = false;
    mutable QHash<quint16, int> widthDeltas;
    qreal units = 0;
};

FontData loadFont(const QRawFont& face, const FontCoverage& coverage, bool han)
{
    const auto* engine = QRawFontPrivate::get(face)->fontEngine;
    if (engine->type() != QFontEngine::Freetype || (engine->synthesized() & QFontEngine::SynthesizedStretch))
        return {};
    const auto tableSize = [engine](const char (&name)[5]) {
        uint size = 0;
        return engine->getSfntTableData(qFromBigEndian<quint32>(name), nullptr, &size) ? size : 0;
    };
    // These tables can change glyph order, advances or positioning independently
    // of cmap, the supported OpenType features and hmtx. Keep such faces on the existing complex path.
    const auto hvarSize = tableSize("HVAR");
    if (!tableSize("glyf") || tableSize("kern")
        || tableSize("kerx") || tableSize("morx") || tableSize("mort") || tableSize("trak")
        || tableSize("Silf") || hvarSize > 1024 * 1024 || (han && tableSize("GPOS"))
        || tableSize("GSUB") > 1024 * 1024 || tableSize("GPOS") > 1024 * 1024 || tableSize("hmtx") > 256 * 1024)
        return {};
    const int glyphCount = coverage.glyphCount;
    const auto units = face.unitsPerEm();
    if (!std::isfinite(units) || units < 16 || units > 16384)
        return {};
    QList<qreal> coordinates;
    if (tableSize("fvar")) {
        const auto gvarSize = tableSize("gvar");
        if (gvarSize < 20 || tableSize("fvar") > 1024 * 1024 || tableSize("avar") > 1024 * 1024)
            return {};
        coordinates = SfntVariation::readVariationCoordinates(face);
        if (coordinates.isEmpty())
            return {};
    }
    const auto hhea = face.fontTable("hhea");
    const Table header{hhea};
    if (!header.contains(0, 36))
        return {};
    const int metricsCount = header.u16(34);
    const auto hmtx = face.fontTable("hmtx");
    if (metricsCount <= 0 || metricsCount > glyphCount || hmtx.size() < 4 * metricsCount)
        return {};
    FontData data;
    const bool activeVariations = std::any_of(coordinates.cbegin(), coordinates.cend(),
                                               [](qreal coordinate) { return coordinate != 0; });
    data.usePhantomWidths = activeVariations && !hvarSize;
    if (hvarSize) {
        if (coordinates.isEmpty())
            return {};
        const auto hvar = face.fontTable("HVAR");
        const Table widths{hvar};
        if (!widths.contains(0, 20) || widths.u32(0) != 0x00010000 || widths.u32(4) < 20
            || !widths.contains(widths.u32(4), 8))
            return {};
        if (activeVariations) {
            data.widthVariations = hvar;
            data.widthCoordinates = coordinates;
        }
    }
    const auto gsub = face.fontTable("GSUB");
    const auto gpos = face.fontTable("GPOS");
    if ((!gsub.isEmpty() || !gpos.isEmpty()) && tableSize("GDEF") > 1024 * 1024)
        return {};
    const auto gdef = !gsub.isEmpty() || !gpos.isEmpty() ? face.fontTable("GDEF") : QByteArray();
    if (!readSubstitutions({gsub}, {gdef}, glyphCount, han ? "hani" : "latn", coordinates, data.substitutions, data.singles, data.guarded))
        return {};
    if (!gpos.isEmpty()) {
        const auto pixels = face.pixelSize();
        if (!std::isfinite(pixels) || pixels < 1 || pixels > 4096)
            return {};
        qsizetype storeOffset = 0;
        const Table definition{gdef};
        if (!gdef.isEmpty()) {
            if (!definition.contains(0, 12) || definition.u16(0) != 1)
                return {};
            const auto version = definition.u16(2);
            if (version >= 3) {
                if (!definition.contains(0, 18))
                    return {};
                storeOffset = definition.u32(14);
            }
            const auto glyphClasses = definition.u16(4);
            data.hasGlyphClasses = glyphClasses != 0;
            if (data.hasGlyphClasses && !readClasses(definition, glyphClasses, glyphCount, 5, data.glyphClasses))
                return {};
        }
        SfntVariation::VariationStore store(definition, 0, storeOffset, coordinates);
        const PositioningScale scale{int(pixels), int(pixels * 64), units, activeVariations ? &store : nullptr};
        if (!readPositioning(gpos, definition, glyphCount, scale, coordinates, data.positioning, data.markCoverage))
            return {};
    }
    data.metrics = hmtx.first(metricsCount * 4);
    data.units = units;
    return data;
}

bool substituteLigatures(QList<quint32>& glyphs, const SubstitutionLookup& lookup,
                         QList<qsizetype>& marks, QList<int>& components, QList<int>& glyphComponents)
{
    const auto ignores = [&](qsizetype index) {
        return lookup.filtering.ignores(quint16(glyphs.at(index)));
    };
    for (qsizetype at = 0; at < glyphs.size(); ++at) {
        const auto found = lookup.ligatures.constFind(quint16(glyphs.at(at)));
        if (found == lookup.ligatures.cend())
            continue;
        for (const auto& ligature : *found) {
            const auto size = ligature.components.size();
            if (size > glyphs.size() - at - 1)
                continue;
            if (marks.isEmpty()) {
                if (!std::equal(ligature.components.cbegin(), ligature.components.cend(), glyphs.cbegin() + at + 1))
                    continue;
                glyphs[at] = ligature.glyph;
                glyphs.remove(at + 1, size);
                break;
            }
            const auto firstMark = std::lower_bound(marks.cbegin(), marks.cend(), at) - marks.cbegin();
            if (firstMark < marks.size() && marks.at(firstMark) == at) {
                if (!ignores(at) && std::equal(ligature.components.cbegin(), ligature.components.cend(),
                                                     glyphs.cbegin() + at + 1))
                    return false;
                continue;
            }
            QVarLengthArray<qsizetype, 8> matched{at};
            auto markIndex = firstMark;
            auto glyphIndex = at + 1;
            for (const auto component : ligature.components) {
                while (markIndex < marks.size() && glyphIndex == marks.at(markIndex) && ignores(glyphIndex)) {
                    ++markIndex;
                    ++glyphIndex;
                }
                if (glyphIndex >= glyphs.size() || glyphs.at(glyphIndex) != component)
                    break;
                matched.append(glyphIndex++);
            }
            if (matched.size() != size + 1)
                continue;
            if (markIndex < marks.size() && marks.at(markIndex) <= matched.last())
                return false;

            int precedingComponents = 0;
            auto mark = firstMark;
            for (qsizetype i = 0; i < matched.size(); ++i) {
                const auto base = matched.at(i);
                const int count = glyphComponents.at(base);
                const auto next = i + 1 < matched.size() ? matched.at(i + 1) : glyphs.size();
                while (mark < marks.size() && marks.at(mark) < next) {
                    // Trailing marks remain attached only while they are contiguous with the last base.
                    if (i + 1 == matched.size() && marks.at(mark) != base + (mark - markIndex) + 1)
                        break;
                    const int prior = components.at(mark);
                    components[mark] = precedingComponents + (prior > 0 ? qMin(prior, count) : count);
                    marks[mark] -= i;
                    ++mark;
                }
                precedingComponents += count;
            }
            for (; mark < marks.size(); ++mark)
                marks[mark] -= size;
            for (qsizetype i = matched.size() - 1; i > 0; --i) {
                glyphs.removeAt(matched.at(i));
                glyphComponents.removeAt(matched.at(i));
            }
            glyphs[at] = ligature.glyph;
            glyphComponents[at] = precedingComponents;
            break;
        }
    }
    return true;
}

bool matchClasses(const QList<quint32>& glyphs, qsizetype from, qsizetype step,
                  const QList<quint16>& pattern, const QList<GlyphClass>& classes)
{
    for (const auto expected : pattern) {
        if (from < 0 || from >= glyphs.size() || classOf(classes, quint16(glyphs.at(from))) != expected)
            return false;
        from += step;
    }
    return true;
}

const ChainRule* matchingRule(const ClassChain& chain, const QList<quint32>& glyphs, qsizetype at)
{
    const auto glyph = quint16(glyphs.at(at));
    if (!std::binary_search(chain.coverage.cbegin(), chain.coverage.cend(), glyph))
        return nullptr;
    const auto found = chain.rules.constFind(quint16(classOf(chain.inputClasses, glyph)));
    if (found == chain.rules.cend())
        return nullptr;
    for (const auto& rule : *found) {
        if (matchClasses(glyphs, at - 1, -1, rule.before, chain.beforeClasses)
            && matchClasses(glyphs, at + 1, 1, rule.input, chain.inputClasses)
            && matchClasses(glyphs, at + 1 + rule.input.size(), 1, rule.after, chain.afterClasses))
            return &rule;
    }
    return nullptr;
}

void substituteClassChains(QList<quint32>& glyphs, const QList<ClassChain>& chains,
                           const QHash<quint16, SingleSubstitutions>& singles)
{
    for (qsizetype at = 0; at < glyphs.size(); ++at) {
        for (const auto& chain : chains) {
            const auto* rule = matchingRule(chain, glyphs, at);
            if (!rule)
                continue;
            for (const auto& action : rule->actions) {
                const auto& single = *singles.constFind(action.lookup);
                const auto index = at + action.inputIndex;
                const auto replacement = single.constFind(quint16(glyphs.at(index)));
                if (replacement != single.cend())
                    glyphs[index] = *replacement;
            }
            at += rule->input.size();
            break;
        }
    }
}

struct FaceCandidate {
    QRawFont face;
    FontCoverage coverage;
    bool resolved = false;
};

bool appendRun(ShapedLine& line, const QFont& font, const FaceCandidate& candidate,
               bool han, QList<quint32> indexes, QList<qsizetype> markIndexes)
{
    const auto& face = candidate.face;
    static thread_local QCache<QRawFont, FontData> latinCache(32);
    static thread_local QCache<QRawFont, FontData> hanCache(16);
    auto& cache = han ? hanCache : latinCache;
    const auto* data = cache.object(face);
    if (!data) {
        auto* loaded = new FontData(loadFont(face, candidate.coverage, han));
        cache.insert(face, loaded);
        data = loaded;
    }
    if (data->metrics.isEmpty())
        return false;

    const bool useShaping = !(font.styleStrategy() & QFont::PreferNoShaping);
    if (!markIndexes.isEmpty() && data->markCoverage.isEmpty())
        return false;
    QList<int> components(markIndexes.size(), 0);
    QList<int> glyphComponents(markIndexes.isEmpty() ? 0 : indexes.size(), 1);
    if (useShaping) {
        const auto needsUnsupportedLookup = [&] {
            return std::any_of(indexes.cbegin(), indexes.cend(),
                [&](quint32 glyph) { return data->guarded.contains(quint16(glyph)); });
        };
        if (needsUnsupportedLookup())
            return false;
        for (const auto& lookup : data->substitutions) {
            if (!lookup.single.isEmpty()) {
                for (auto& glyph : indexes) {
                    if (const auto replacement = lookup.single.constFind(quint16(glyph)); replacement != lookup.single.cend())
                        glyph = *replacement;
                }
            } else if (!lookup.ligatures.isEmpty()) {
                if (!substituteLigatures(indexes, lookup, markIndexes, components, glyphComponents))
                    return false;
            } else {
                substituteClassChains(indexes, lookup.classChains, data->singles);
            }
            if (needsUnsupportedLookup())
                return false;
        }
    }

    const auto pixels = face.pixelSize();
    if (!std::isfinite(pixels) || pixels < 1 || pixels > 4096)
        return false;
    const qint64 units = qint64(data->units);
    // Match the layout engine's rounded 16.16 FreeType scale for hmtx
    // and its truncated scale for GPOS adjustments.
    const qint64 linearScale = (qint64(qRound(pixels * 64)) * 65536 + units / 2) / units;
    const qint64 pairScale = qint64(pixels * 64) * 65536 / units;
    const int lastMetric = int(data->metrics.size() / 4) - 1;
    QVarLengthArray<GlyphAdjustment, 128> adjustments;
    QVarLengthArray<bool, 128> markFlags;
    if (useShaping && (!data->markCoverage.isEmpty() || !data->glyphClasses.isEmpty())) {
        markFlags.resize(indexes.size(), false);
        for (const auto index : markIndexes)
            markFlags[index] = true;
        for (qsizetype i = 0; i < indexes.size(); ++i) {
            const auto glyph = quint16(indexes.at(i));
            if ((data->hasGlyphClasses && (classOf(data->glyphClasses, glyph) == 3) != markFlags[i])
                || (!markFlags[i] && data->markCoverage.contains(glyph)))
                return false;
        }
    }
    if (useShaping && indexes.size() > 1 && !data->positioning.isEmpty()
        && (font.kerning() || !markIndexes.isEmpty())) {
        const auto isMark = [&markFlags](qsizetype at) { return !markFlags.isEmpty() && markFlags.at(at); };
        adjustments.resize(indexes.size());
        const float anchorScale = float(qint64(pixels * 64)) / float(units);
        for (const auto& lookup : data->positioning) {
            if (!lookup.marks.isEmpty()) {
                if (markIndexes.isEmpty())
                    continue;
                const bool attachToMark = lookup.attachmentType == 6;
                qsizetype base = -1;
                qsizetype previousMark = -1;
                int previousComponent = 0;
                qsizetype markIndex = 0;
                for (qsizetype i = 0; i < indexes.size(); ++i) {
                    if (!isMark(i)) {
                        base = i;
                        previousMark = -1;
                        continue;
                    }
                    const int component = components.at(markIndex++);
                    if (lookup.filtering.ignores(quint16(indexes.at(i))))
                        continue;
                    const auto parent = attachToMark ? previousMark : base;
                    const int parentComponent = previousComponent;
                    previousMark = i;
                    previousComponent = component;
                    if (parent < 0 || (attachToMark && parentComponent != component))
                        continue;
                    if (!attachToMark) {
                        const bool ligature = component != 0
                            || classOf(data->glyphClasses, quint16(indexes.at(parent))) == 2;
                        if (ligature != (lookup.attachmentType == 5))
                            continue;
                    }
                    for (const auto& subtable : lookup.marks) {
                        const auto offset = subtable.offset(quint16(indexes.at(parent)), quint16(indexes.at(i)), anchorScale, component);
                        if (!offset)
                            continue;
                        auto& mark = adjustments[i];
                        mark.x = offset->x();
                        mark.y = offset->y();
                        mark.parent = parent;
                        break;
                    }
                }
            } else if (font.kerning()) {
                qsizetype i = 0;
                while (i + 1 < indexes.size()) {
                    const auto first = i++;
                    if (lookup.filtering.ignoreMarks && isMark(first))
                        continue;
                    while (i < indexes.size() && lookup.filtering.ignoreMarks && isMark(i))
                        ++i;
                    if (i == indexes.size())
                        break;
                    for (const auto& subtable : lookup.pairs) {
                        if (const auto offset = subtable.pairValues(quint16(indexes.at(first)), quint16(indexes.at(i)))) {
                            subtable.apply(*offset, pairScale, adjustments[first], adjustments[i]);
                            if (subtable.secondFormat)
                                ++i;
                            break;
                        }
                    }
                }
            }
        }
        for (const auto mark : markIndexes) {
            if (adjustments.at(mark).parent < 0)
                return false;
        }
    } else if (!markIndexes.isEmpty()) {
        return false;
    }
    std::optional<SfntVariation::VariationStore> widthStore;
    if (!data->widthVariations.isEmpty()) {
        const Table hvar{data->widthVariations};
        widthStore.emplace(hvar, hvar.u32(8), hvar.u32(4), data->widthCoordinates);
    }
    QList<QPointF> positions;
    positions.reserve(indexes.size());
    qreal x = line.advance;
    for (qsizetype i = 0; i < indexes.size(); ++i) {
        const auto glyph = quint16(indexes.at(i));
        if (adjustments.isEmpty()) {
            positions.append(QPointF(x, 0));
        } else {
            const auto& adjust = adjustments.at(i);
            const QPointF placement(qreal(adjust.x) / 64, qreal(adjust.y) / 64);
            if (adjust.parent >= 0) {
                positions.append(positions.at(adjust.parent) + placement);
                continue; // An attached nonspacing mark has zero horizontal advance.
            }
            positions.append(QPointF(x, 0) + placement);
            x += qreal(adjust.advance) / 64;
        }
        int designAdvance = qFromBigEndian<quint16>(
            data->metrics.constData() + qMin(int(glyph), lastMetric) * 4);
        if (widthStore || data->usePhantomWidths) {
            auto delta = data->widthDeltas.constFind(glyph);
            if (delta == data->widthDeltas.cend()) {
                int rounded = 0;
                if (widthStore) {
                    const auto adjustment = widthStore->delta(glyph);
                    if (widthStore->invalid() || widthStore->exhausted() || qAbs(adjustment) > 65535)
                        return false;
                    rounded = int(std::floor(adjustment + 0.5));
                } else {
                    const auto width = TrueTypeOutline::variationAdvance(face, glyph);
                    if (!width)
                        return false;
                    rounded = *width - designAdvance;
                }
                delta = data->widthDeltas.insert(glyph, rounded);
            }
            designAdvance += *delta;
            if (designAdvance < 0 || designAdvance > 65535)
                return false;
        }
        const qint64 linearAdvance = (designAdvance * linearScale + 32) / 64;
        x += qreal(linearAdvance >> 10) / 64;
    }
    QGlyphRun run;
    run.setRawFont(face);
    run.setGlyphIndexes(indexes);
    run.setPositions(positions);
    line.runs.append(std::move(run));
    line.advance = x;
    return true;
}

enum class Script { Unsupported, Common, Latin, Han };

Script simpleScript(quint32 u)
{
    if (u >= firstAscii && u <= lastAscii) {
        const bool letter = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
        return letter ? Script::Latin : Script::Common;
    }
    if (u <= 0xffff && QChar::isLetter(u) && QChar::script(u) == QChar::Script_Latin)
        return Script::Latin;
    if ((u >= 0x3400 && u <= 0x4dbf) || (u >= 0x4e00 && u <= 0x9fff))
        return Script::Han;
    // Unified ideographs in planes 2 and 3. Compatibility characters can
    // normalize to a different sequence and are handled by the full shaper.
    if (((u >= 0x20000 && u < 0x2f800) || (u >= 0x30000 && u <= 0x3ffff))
        && QChar::script(u) == QChar::Script_Han)
        return Script::Han;
    return Script::Unsupported;
}

struct Cluster {
    quint32 base;
    quint32 selector;
    Script script;
    qsizetype markStart = 0;
    qsizetype markCount = 0;
};

bool readClusters(QStringView text, bool useShaping, QVarLengthArray<Cluster, 128>& clusters,
                  QString& marks, Script& initialScript)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        quint32 code = text.at(i).unicode();
        if (QChar::isHighSurrogate(code)) {
            if (i + 1 == text.size() || !text.at(i + 1).isLowSurrogate())
                return false;
            code = QChar::surrogateToUcs4(code, text.at(++i).unicode());
        }
        if (isVariationSelector(code)) {
            if (clusters.isEmpty() || clusters.last().script != Script::Han || clusters.last().selector
                || code < 0xfe00 || code == 0xfe0e || code == 0xfe0f)
                return false;
            clusters.last().selector = code;
            continue;
        }
        const auto script = simpleScript(code);
        if (script == Script::Unsupported)
            return false;
        Cluster cluster{code, 0, script};
        if (script == Script::Latin) {
            const auto start = i;
            while (i + 1 < text.size() && text.at(i + 1).unicode() >= 0x0300
                   && text.at(i + 1).unicode() <= 0x036f && text.at(i + 1).isMark())
                ++i;
            if (!useShaping && (code > lastAscii || i != start))
                return false;
            if (i != start || (code > lastAscii && QChar::decompositionTag(code) == QChar::Canonical)) {
                const auto normalized = text.sliced(start, i - start + 1).toString().normalized(QString::NormalizationForm_C);
                if (normalized.isEmpty() || simpleScript(normalized.front().unicode()) != Script::Latin)
                    return false;
                cluster.base = normalized.front().unicode();
                const QStringView remainder = QStringView(normalized).sliced(1);
                for (const auto mark : remainder) {
                    if (mark.unicode() < 0x0300 || mark.unicode() > 0x036f || mark.category() != QChar::Mark_NonSpacing
                        || !mark.combiningClass())
                        return false;
                }
                cluster.markStart = marks.size();
                cluster.markCount = remainder.size();
                marks.append(remainder);
            }
        }
        if (initialScript == Script::Common)
            initialScript = script;
        clusters.append(cluster);
    }
    return true;
}

} // namespace

std::optional<ShapedLine> shapeLine(const QFont& font, QStringView text)
{
    if (text.isEmpty() || text.size() > 128 || font.capitalization() != QFont::MixedCase
        || font.hintingPreference() != QFont::PreferNoHinting || font.wordSpacing() != 0
        || (font.stretch() && font.stretch() != QFont::Unstretched)
        || ((font.resolveMask() & QFont::LetterSpacingResolved)
            && font.letterSpacing() != (font.letterSpacingType() == QFont::PercentageSpacing ? 100 : 0))
        || !font.featureTags().isEmpty())
        return std::nullopt;

    const QStringList families = font.families();
    if (families.isEmpty() || families.size() > 8 || (font.styleStrategy() & QFont::ContextFontMerging))
        return std::nullopt;
    const bool allowMerging = !(font.styleStrategy() & QFont::NoFontMerging);
    const auto familyCount = allowMerging ? families.size() : 1;

    QVarLengthArray<Cluster, 128> clusters;
    Script initialScript = Script::Common;
    const bool useShaping = !(font.styleStrategy() & QFont::PreferNoShaping);
    QString residualMarks;
    if (!readClusters(text, useShaping, clusters, residualMarks, initialScript))
        return std::nullopt;

    QVarLengthArray<FaceCandidate, 4> candidates(familyCount);
    ShapedLine line;
    Script currentScript = initialScript;
    qsizetype currentFace = -1;
    QList<quint32> indexes;
    indexes.reserve(clusters.size() + residualMarks.size());
    QList<qsizetype> markIndexes;
    for (const auto& cluster : clusters) {
        const auto marks = QStringView(residualMarks).sliced(cluster.markStart, cluster.markCount);
        const auto script = cluster.script == Script::Common ? currentScript : cluster.script;
        qsizetype chosen = -1;
        quint16 glyph = 0;
        for (qsizetype i = 0; i < familyCount; ++i) {
            auto& candidate = candidates[i];
            if (!candidate.resolved) {
                candidate.resolved = true;
                QFont requested(font);
                if (families.size() != 1)
                    requested.setFamily(families.at(i));
                auto face = QRawFont::fromFont(requested, QFontDatabase::Any);
                if (face.isValid() && face.familyName().compare(families.at(i), Qt::CaseInsensitive) == 0) {
                    candidate.coverage = coverageFor(face);
                    candidate.face = std::move(face);
                }
            }
            if (!candidate.face.isValid())
                continue;
            // Unknown coverage must reach the compatibility shaper before trying a lower-priority face.
            if (candidate.coverage.cmap.isEmpty())
                return std::nullopt;
            glyph = candidate.coverage.glyph(cluster.base, cluster.selector);
            if (glyph) {
                if (std::any_of(marks.cbegin(), marks.cend(),
                    [&](QChar mark) { return !candidate.coverage.glyph(mark.unicode(), 0); }))
                    return std::nullopt;
                chosen = i;
                break;
            }
            // A higher-priority face can still draw a canonically decomposed
            // cluster. Keep its original fallback and mark positioning.
            if (script == Script::Latin && cluster.base > lastAscii
                && QChar::decompositionTag(cluster.base) == QChar::Canonical) {
                const auto base = QChar::decomposition(cluster.base);
                if (!base.isEmpty() && candidate.coverage.glyph(base.front().unicode(), 0))
                    return std::nullopt;
            }
        }
        if (chosen < 0)
            return std::nullopt;
        if (!indexes.isEmpty() && (currentFace != chosen || currentScript != script)) {
            if (!appendRun(line, font, candidates[currentFace], currentScript == Script::Han, std::move(indexes), markIndexes))
                return std::nullopt;
            indexes.clear();
            markIndexes.clear();
        }
        currentFace = chosen;
        currentScript = script;
        indexes.append(glyph);
        for (const auto mark : marks) {
            markIndexes.append(indexes.size());
            indexes.append(candidates[chosen].coverage.glyph(mark.unicode(), 0));
        }
    }
    if (!appendRun(line, font, candidates[currentFace], currentScript == Script::Han, std::move(indexes), markIndexes))
        return std::nullopt;
    return line;
}

}
