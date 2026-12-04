#include "spotlightanswer.h"

#include <QLocale>
#include <QRegularExpression>
#include <cmath>
#include <limits>

namespace {
constexpr double invalid = std::numeric_limits<double>::quiet_NaN();
constexpr auto numberPattern = R"((?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)";

class Expression {
public:
    explicit Expression(QStringView input) : m_input(input) {}

    double evaluate()
    {
        const double result = sum();
        skipSpaces();
        return m_position == m_input.size() && m_operation ? result : invalid;
    }

private:
    void skipSpaces()
    {
        while (m_position < m_input.size() && m_input[m_position].isSpace())
            ++m_position;
    }

    bool consume(QChar token)
    {
        skipSpaces();
        if (m_position == m_input.size() || m_input[m_position] != token)
            return false;
        ++m_position;
        return true;
    }

    double sum()
    {
        double value = product();
        while (std::isfinite(value)) {
            if (consume(u'+'))
                value += product();
            else if (consume(u'-'))
                value -= product();
            else
                break;
            m_operation = true;
        }
        return value;
    }

    double product()
    {
        double value = unary();
        while (std::isfinite(value)) {
            if (consume(u'*'))
                value *= unary();
            else if (consume(u'/'))
                value /= unary();
            else
                break;
            m_operation = true;
        }
        return value;
    }

    double unary()
    {
        if (consume(u'+'))
            return unary();
        if (consume(u'-'))
            return -unary();
        if (consume(u'√')) {
            m_operation = true;
            return std::sqrt(unary());
        }
        double value = atom();
        if (!std::isfinite(value))
            return invalid;
        if (consume(u'%')) {
            value /= 100.;
            m_operation = true;
        }
        if (consume(u'^')) {
            m_operation = true;
            const double exponent = unary();
            return std::isfinite(exponent) ? std::pow(value, exponent) : invalid;
        }
        return value;
    }

    double atom()
    {
        if (consume(u'(')) {
            const double value = sum();
            return consume(u')') ? value : invalid;
        }
        static const QRegularExpression number(QString::fromLatin1(numberPattern));
        const auto match = number.matchView(m_input, m_position, QRegularExpression::NormalMatch,
                                            QRegularExpression::AnchorAtOffsetMatchOption);
        if (match.hasMatch()) {
            m_position = match.capturedEnd();
            bool ok = false;
            const double value = match.capturedView().toDouble(&ok);
            return ok ? value : invalid;
        }

        const qsizetype start = m_position;
        while (m_position < m_input.size() && m_input[m_position].isLetter())
            ++m_position;
        const auto name = m_input.sliced(start, m_position - start);
        if (name == u"pi" || name == u"π" || name == u"e") {
            m_operation = true;
            return name == u"e" ? 2.718281828459045 : 3.141592653589793;
        }

        using Function = double (*)(double);
        static constexpr struct { QStringView name; Function call; } functions[] = {
            {u"sqrt", std::sqrt}, {u"abs", std::fabs}, {u"sin", std::sin},
            {u"cos", std::cos}, {u"tan", std::tan}, {u"ln", std::log},
            {u"log", std::log10}, {u"exp", std::exp}
        };
        for (const auto& function : functions) {
            if (name == function.name && consume(u'(')) {
                const double value = sum();
                m_operation = true;
                return consume(u')') && std::isfinite(value) ? function.call(value) : invalid;
            }
        }
        return invalid;
    }

    QStringView m_input;
    qsizetype m_position = 0;
    bool m_operation = false;
};

enum class Dimension { Length, Mass, Temperature, Volume, Area, Speed, Duration };
struct Unit {
    Dimension dimension;
    QStringView symbol;
    QStringView aliases;
    double scale;
    double zero = 0;
};


constexpr Unit units[] = {
    {Dimension::Length, u"mm", u"mm|millimeter|millimeters|millimetre|millimetres|毫米", .001},
    {Dimension::Length, u"cm", u"cm|centimeter|centimeters|centimetre|centimetres|厘米", .01},
    {Dimension::Length, u"m", u"m|meter|meters|metre|metres|米", 1},
    {Dimension::Length, u"km", u"km|kilometer|kilometers|kilometre|kilometres|公里|千米", 1000},
    {Dimension::Length, u"in", u"in|inch|inches|英寸", .0254},
    {Dimension::Length, u"ft", u"ft|foot|feet|英尺", .3048},
    {Dimension::Length, u"yd", u"yd|yard|yards|码", .9144},
    {Dimension::Length, u"mi", u"mi|mile|miles|英里", 1609.344},
    {Dimension::Length, u"nmi", u"nmi|nautical mile|nautical miles|海里", 1852},
    {Dimension::Mass, u"mg", u"mg|milligram|milligrams|毫克", .000001},
    {Dimension::Mass, u"g", u"g|gram|grams|克", .001},
    {Dimension::Mass, u"kg", u"kg|kilogram|kilograms|千克|公斤", 1},
    {Dimension::Mass, u"t", u"t|tonne|tonnes|metric ton|metric tons|吨", 1000},
    {Dimension::Mass, u"oz", u"oz|ounce|ounces|盎司", .028349523125},
    {Dimension::Mass, u"lb", u"lb|lbs|pound|pounds|磅", .45359237},
    {Dimension::Mass, u"st", u"st|stone|stones|英石", 6.35029318},
    {Dimension::Temperature, u"°C", u"c|°c|℃|celsius|摄氏|摄氏度", 1, 273.15},
    {Dimension::Temperature, u"°F", u"f|°f|℉|fahrenheit|华氏|华氏度", 5. / 9., 459.67},
    {Dimension::Temperature, u"K", u"k|°k|kelvin|开尔文", 1},
    {Dimension::Volume, u"mL", u"ml|milliliter|milliliters|millilitre|millilitres|毫升", .001},
    {Dimension::Volume, u"L", u"l|liter|liters|litre|litres|升", 1},
    {Dimension::Volume, u"US gal", u"gal|gallon|gallons|us gal|us gallon|us gallons|美制加仑", 3.785411784},
    {Dimension::Volume, u"imp gal", u"imp gal|imperial gallon|imperial gallons|英制加仑", 4.54609},
    {Dimension::Volume, u"US fl oz", u"fl oz|fluid ounce|fluid ounces|us fl oz|液量盎司", .0295735295625},
    {Dimension::Area, u"m²", u"m2|m^2|square meter|square meters|square metre|square metres|平方米", 1},
    {Dimension::Area, u"ft²", u"ft2|ft^2|square foot|square feet|平方英尺", .09290304},
    {Dimension::Area, u"km²", u"km2|km^2|square kilometer|square kilometers|平方公里", 1000000},
    {Dimension::Area, u"ha", u"ha|hectare|hectares|公顷", 10000},
    {Dimension::Area, u"ac", u"ac|acre|acres|英亩", 4046.8564224},
    {Dimension::Speed, u"m/s", u"m/s|meters per second|米/秒", 1},
    {Dimension::Speed, u"km/h", u"km/h|kph|kilometers per hour|公里/小时", 1. / 3.6},
    {Dimension::Speed, u"mph", u"mph|mi/h|miles per hour|英里/小时", .44704},
    {Dimension::Speed, u"kn", u"kn|knot|knots|节", 1852. / 3600.},
    {Dimension::Duration, u"s", u"s|sec|second|seconds|秒", 1},
    {Dimension::Duration, u"min", u"min|minute|minutes|分钟", 60},
    {Dimension::Duration, u"h", u"h|hr|hour|hours|小时", 3600},
    {Dimension::Duration, u"d", u"d|day|days|天", 86400},
};

const Unit* findUnit(QStringView name)
{
    name = name.trimmed();
    for (const auto& unit : units)
        for (const auto alias : unit.aliases.tokenize(u'|'))
            if (alias == name)
                return &unit;
    return nullptr;
}

QStringView defaultTarget(const Unit& source)
{
    switch (source.dimension) {
    case Dimension::Length:
        if (source.symbol == u"km" || source.symbol == u"nmi")
            return u"mi";
        if (source.symbol == u"cm" || source.symbol == u"mm")
            return u"in";
        if (source.symbol == u"in")
            return u"cm";
        if (source.symbol == u"m")
            return u"ft";
        return source.symbol == u"mi" ? u"km" : u"m";
    case Dimension::Mass:
        return source.symbol == u"oz" || source.symbol == u"lb" || source.symbol == u"st"
            ? u"kg" : u"lb";
    case Dimension::Temperature:
        return source.symbol == u"°C" ? u"f" : u"c";
    case Dimension::Volume:
        return source.symbol == u"L" || source.symbol == u"mL" ? u"us gal" : u"l";
    case Dimension::Area:
        return source.symbol == u"ft²" || source.symbol == u"ac" ? u"m2" : u"ft2";
    case Dimension::Speed:
        return source.symbol == u"mph" ? u"km/h" : u"mph";
    case Dimension::Duration:
        return source.symbol == u"s" ? u"min" : u"s";
    }
    return {};
}

QString formatNumber(double value)
{
    return QLocale().toString(value == 0 ? 0. : value, 'g', 12);
}

QString convert(const QString& query)
{
    static const QRegularExpression measurement(
        QStringLiteral("^([+-]?%1)\\s*([^0-9]+?.*?)"
                       "(?:(?:\\s+(?:to|in)\\s+|\\s*(?:[=＝]|换算成|转换成|转换为|換算成|轉換成|转|換|换)\\s*)(.+))?$")
            .arg(QString::fromLatin1(numberPattern)));
    const auto match = measurement.match(query);
    if (!match.hasMatch())
        return {};
    const auto* source = findUnit(match.capturedView(2));
    if (!source)
        return {};
    const auto* target = findUnit(match.hasCaptured(3) ? match.capturedView(3) : defaultTarget(*source));
    if (!target || target->dimension != source->dimension)
        return {};
    bool ok = false;
    const double quantity = match.capturedView(1).toDouble(&ok);
    const double base = (quantity + source->zero) * source->scale;
    double result = base / target->scale - target->zero;
    if (!ok || !std::isfinite(result) || (source->dimension == Dimension::Temperature && base < 0))
        return {};
    if (source->dimension == Dimension::Temperature && std::abs(result) < 1e-10)
        result = 0.;
    return formatNumber(result) + u' ' + target->symbol.toString();
}
}

QString SpotlightAnswer::evaluate(QStringView query)
{
    // Bound work and parser recursion while the search field is being edited.
    if (query.size() > 256)
        return {};
    QString input = query.toString().normalized(QString::NormalizationForm_KC).simplified().toLower();
    input.replace(u'×', u'*').replace(u'÷', u'/').replace(u'−', u'-');
    const QString decimalPoint = QLocale().decimalPoint();
    if (decimalPoint != QStringLiteral("."))
        input.replace(decimalPoint, QStringLiteral("."));
    if (input.endsWith(u'='))
        input.chop(1);
    input = input.trimmed();
    if (const QString answer = convert(input); !answer.isEmpty())
        return answer;
    static const QRegularExpression percentageOf(QStringLiteral(R"(%\s*(?:of|的)\s*)"));
    input.replace(percentageOf, QStringLiteral("%*"));
    const double result = Expression(input).evaluate();
    if (!std::isfinite(result))
        return {};
    return formatNumber(result);
}
