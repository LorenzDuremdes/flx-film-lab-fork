#include "LensLibrary.h"

#include "LensSimulation.h"
#include "Recipe.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

namespace lenslib {

namespace {

const QHash<QString, QString> &designNames()
{
    static const QHash<QString, QString> names = {
        {"landscape", "Landscape lens"}, {"petzval", "Petzval"}, {"aplanat", "Aplanat"},
        {"rapid-rectilinear", "Rapid Rectilinear"}, {"triplet", "Triplet"}, {"tessar", "Tessar"},
        {"heliar", "Heliar"}, {"dagor", "Dagor"}, {"plasmat", "Plasmat"}, {"double-gauss", "Double Gauss"},
        {"sonnar", "Sonnar"}, {"ernostar", "Ernostar"}, {"biogon", "Biogon"}, {"retrofocus", "Retrofocus"},
        {"telephoto", "Telephoto"}, {"mirror", "Mirror"}, {"soft-focus", "Soft focus"},
        {"apodization", "Apodization"}, {"anamorphic", "Anamorphic"}, {"meniscus", "Meniscus"},
        {"chevalier", "Chevalier achromat"}, {"hypergon", "Hypergon"}, {"anastigmat", "Anastigmat"},
        {"tele", "Telephoto"}, {"topogon", "Topogon"}, {"russar", "Russar"}, {"hologon", "Hologon"}};
    return names;
}

const QHash<QString, QString> &traitNames()
{
    static const QHash<QString, QString> names = {
        {"soft-focus", "Soft focus"}, {"swirl", "Swirl"}, {"soap-bubble", "Soap bubble"}, {"donut", "Donut"},
        {"cat-eye", "Cat's eye"}, {"glow", "Glow"}, {"curved-field", "Curved field"}, {"neutral", "Neutral"},
        {"smooth-blur", "Smooth blur"}, {"oval-blur", "Oval blur"}, {"wide-angle-falloff", "Wide-angle fall-off"}};
    return names;
}

QString readable(const QString &key)
{
    QString text = key;
    text.replace(QLatin1Char('-'), QLatin1Char(' '));
    if (!text.isEmpty())
        text[0] = text[0].toUpper();
    return text;
}

const QStringList &eras()
{
    static const QStringList list = {"before 1890", "1890–1929", "1930–1959", "1960–1989", "1990 and later"};
    return list;
}
const QStringList &angles()
{
    static const QStringList list = {"ultra-wide", "wide", "normal", "short telephoto", "telephoto"};
    return list;
}
const QStringList &speeds()
{
    static const QStringList list = {"f/1.4 and faster", "up to f/2", "up to f/2.8", "up to f/4.5", "slower"};
    return list;
}
const QStringList &sharpnesses()
{
    static const QStringList list = {"soft", "moderately sharp", "sharp", "very sharp", "not modelled"};
    return list;
}

QString scaleText(double scale)
{
    return scale < 1 ? QString::number(scale, 'f', 2) : QString::number(scale, 'f', 1);
}

} // namespace

QStringList formatKeys()
{
    QStringList keys;
    for (const LensFormat &f : lensFormats)
        keys << QString::fromUtf8(f.key);
    return keys;
}

QString formatLabel(const QString &key)
{
    if (key == QLatin1String("35mm"))
        return QStringLiteral("35 mm");
    if (key == QLatin1String("half-frame"))
        return QStringLiteral("half/cine");
    return key;
}

double formatDiagonal(const QString &key)
{
    const LensFormat *f = lensFormat(key.toStdString());
    return f ? std::hypot(f->longMM, f->shortMM) : 0;
}

QString ownFormat(const PsfInfo &lens)
{
    return lens.madeFor.isEmpty() ? QString() : lens.madeFor.first();
}

QString rowLabel(const PsfInfo &lens)
{
    if (lens.madeFor.isEmpty())
        return {};
    if (lens.madeFor.size() == 1)
        return formatLabel(lens.madeFor.first());
    // the smallest and the largest, in the formats' order
    const QStringList keys = formatKeys();
    QString low, high;
    for (const QString &key : keys)
        if (lens.madeFor.contains(key)) {
            if (low.isEmpty())
                low = key;
            high = key;
        }
    if (low.isEmpty())
        return formatLabel(lens.madeFor.first());
    return low == high ? formatLabel(low) : formatLabel(low) + QStringLiteral("–") + formatLabel(high);
}

QString effectiveFormat(const LensSimulation &lens, const std::string &filmFormat)
{
    if (lens.format == "native")
        return {};
    if (lensFormat(lens.format))
        return QString::fromStdString(lens.format);
    for (const PlateFormat &p : plateFormats)          // a glass plate's size
        if (filmFormat == p.key)
            return QString::fromLatin1(p.lensKey);
    return filmFormat == "35 mm" ? QStringLiteral("35mm") : QStringLiteral("6x9");
}

QString formatLine(const PsfInfo &lens, const QString &usedOn, double designDiagonalUsed)
{
    const QString own = ownFormat(lens);
    if (own.isEmpty())
        return {};
    QStringList labels;
    for (const QString &key : lens.madeFor)
        labels << formatLabel(key);
    QString made = QStringLiteral("Made for ") + labels.join(QStringLiteral(", "));
    if (!lens.madeForLabel.isEmpty())
        made += QStringLiteral(" (") + lens.madeForLabel + QStringLiteral(")");
    if (!usedOn.isEmpty() && lens.madeFor.contains(usedOn))
        return made + QStringLiteral(". Simulated on %1, with the lens at its own size.").arg(formatLabel(usedOn));
    // the format it was made for that is nearest the one it is used on
    const double target = usedOn.isEmpty() ? designDiagonalUsed : formatDiagonal(usedOn);
    QString nearest = own;
    for (const QString &key : lens.madeFor)
        if (target > 0 && formatDiagonal(key) > 0
            && std::abs(std::log(formatDiagonal(key) / target)) < std::abs(std::log(formatDiagonal(nearest) / target)))
            nearest = key;
    const double ownDiagonal = formatDiagonal(nearest);
    made += QStringLiteral(" (diagonal %1 mm)").arg(qRound(ownDiagonal));
    if (!(target > 0) || !(ownDiagonal > 0))
        return made + QStringLiteral(".");
    const double scale = target / ownDiagonal;
    const QString where = usedOn.isEmpty()
        ? QStringLiteral("on the diagonal its prescription was entered at, %1 mm").arg(qRound(target))
        : QStringLiteral("on %1").arg(formatLabel(usedOn));
    if (std::abs(scale - 1) < 0.03)
        return made + QStringLiteral(". Simulated %1, at about the lens's own size.").arg(where);
    return made + QStringLiteral(". Simulated %1, with the lens scaled to %2x, so the framing stays and the blur "
                                 "becomes %3.")
                      .arg(where, scaleText(scale), scale < 1 ? QStringLiteral("smaller") : QStringLiteral("larger"));
}

QString eraOf(const PsfInfo &lens)
{
    if (lens.year <= 0)
        return {};
    const int y = lens.year;
    return eras()[y < 1890 ? 0 : y < 1930 ? 1 : y < 1960 ? 2 : y < 1990 ? 3 : 4];
}

double angleOfView(const PsfInfo &lens)
{
    if (!(lens.diagonalMm > 0) || !(lens.focalLengthMm > 0))
        return 0;
    return 2 * std::atan(lens.diagonalMm / (2 * lens.focalLengthMm)) * 180 / 3.14159265358979323846;
}

QString angleOf(const PsfInfo &lens)
{
    const double a = angleOfView(lens);
    if (!(a > 0))
        return {};
    return angles()[a >= 90 ? 0 : a >= 60 ? 1 : a >= 40 ? 2 : a >= 20 ? 3 : 4];
}

QString speedOf(const PsfInfo &lens)
{
    const double f = lens.apertureMin;
    if (!(f > 0))
        return {};
    return speeds()[f <= 1.45 ? 0 : f <= 2.05 ? 1 : f <= 2.85 ? 2 : f <= 4.55 ? 3 : 4];
}

QString sharpnessOf(const PsfInfo &lens)
{
    return sharpnesses().contains(lens.sharpness) ? lens.sharpness : QStringLiteral("not modelled");
}

double ownFocalLength(const PsfInfo &lens)
{
    const double own = formatDiagonal(ownFormat(lens));
    if (own > 0 && lens.diagonalMm > 0 && lens.focalLengthMm > 0)
        return lens.focalLengthMm * own / lens.diagonalMm;
    return lens.focalLengthMm;
}

bool isRealData(const PsfInfo &lens)
{
    return lens.category == QLatin1String("patent-simulation") || lens.category == QLatin1String("published-prescription")
        || lens.category == QLatin1String("measured");
}

QString kindLabel(const PsfInfo &lens)
{
    if (lens.category == QLatin1String("historical-reconstruction"))
        return QStringLiteral("reconstruction");
    if (lens.category == QLatin1String("generic-design"))
        return QStringLiteral("model");
    if (lens.category == QLatin1String("artistic"))
        return QStringLiteral("look");
    return {};
}

QString designName(const QString &type)
{
    return designNames().value(type, readable(type));
}

QString traitName(const QString &trait)
{
    return traitNames().value(trait, readable(trait));
}

bool matches(const PsfInfo &lens, const QString &search)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QStringList terms = search.toLower().replace(QChar(0x00d7), QLatin1Char('x')).split(spaces, Qt::SkipEmptyParts);
    if (terms.isEmpty())
        return true;
    QStringList fields = {lens.name, lens.maker, lens.designer, lens.camera, lens.designType, designName(lens.designType),
                          lens.madeForLabel, lens.patentNumber, kindLabel(lens)};
    if (lens.year > 0)
        fields << QString::number(lens.year);
    for (const QString &key : lens.madeFor)
        fields << key << formatLabel(key);
    for (const QString &trait : lens.traits)
        fields << trait << traitName(trait);
    const QString haystack = fields.join(QLatin1Char('\n')).toLower().replace(QChar(0x00d7), QLatin1Char('x'));
    for (const QString &term : terms)
        if (!haystack.contains(term))
            return false;
    return true;
}

QString facetName(Facet facet)
{
    switch (facet) {
    case Facet::Format: return QStringLiteral("Format");
    case Facet::Era: return QStringLiteral("Era");
    case Facet::Angle: return QStringLiteral("Angle of view");
    case Facet::Speed: return QStringLiteral("Speed");
    case Facet::Design: return QStringLiteral("Design");
    case Facet::Character: return QStringLiteral("Character");
    case Facet::Sharpness: return QStringLiteral("Sharpness");
    }
    return {};
}

bool Filters::empty() const
{
    if (realOnly || !search.trimmed().isEmpty())
        return false;
    for (const auto &[facet, options] : chosen)
        if (!options.empty())
            return false;
    return true;
}

QStringList valuesOf(const PsfInfo &lens, Facet facet)
{
    auto one = [](const QString &v) { return v.isEmpty() ? QStringList() : QStringList{v}; };
    switch (facet) {
    case Facet::Format: return lens.madeFor;
    case Facet::Era: return one(eraOf(lens));
    case Facet::Angle: return one(angleOf(lens));
    case Facet::Speed: return one(speedOf(lens));
    case Facet::Design: return one(lens.designType);
    case Facet::Character: return lens.traits;
    case Facet::Sharpness: return one(sharpnessOf(lens));
    }
    return {};
}

QStringList optionsOf(Facet facet, const std::vector<PsfInfo> &lenses)
{
    switch (facet) {
    case Facet::Format: return QStringList{QStringLiteral("current")} + formatKeys();
    case Facet::Era: return eras();
    case Facet::Angle: return angles();
    case Facet::Speed: return speeds();
    case Facet::Sharpness: return sharpnesses();
    case Facet::Design:
    case Facet::Character: {
        QStringList found;
        for (const PsfInfo &lens : lenses)
            for (const QString &v : valuesOf(lens, facet))
                if (!found.contains(v))
                    found << v;
        std::sort(found.begin(), found.end(), [facet](const QString &a, const QString &b) {
            return QString::localeAwareCompare(optionName(facet, a), optionName(facet, b)) < 0;
        });
        return found;
    }
    }
    return {};
}

QString optionName(Facet facet, const QString &option)
{
    if (facet == Facet::Format)
        return option == QLatin1String("current") ? QStringLiteral("Current Lens format") : formatLabel(option);
    if (facet == Facet::Design)
        return designName(option);
    if (facet == Facet::Character)
        return traitName(option);
    return option;
}

bool passes(const PsfInfo &lens, const Filters &filters, const QString &currentFormat, std::optional<Facet> skip)
{
    if (filters.realOnly && !isRealData(lens))
        return false;
    if (!matches(lens, filters.search))
        return false;
    for (const auto &[facet, options] : filters.chosen) {
        if (options.empty() || (skip && *skip == facet))
            continue;
        const QStringList values = valuesOf(lens, facet);
        bool any = false;
        for (const QString &option : options)
            if (values.contains(option)
                || (facet == Facet::Format && option == QLatin1String("current") && !currentFormat.isEmpty()
                    && values.contains(currentFormat)))
                any = true;
        if (!any)
            return false;
    }
    return true;
}

int countWith(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat, Facet facet,
              const QString &option)
{
    int n = 0;
    for (const PsfInfo &lens : lenses) {
        if (!passes(lens, filters, currentFormat, facet))
            continue;
        const QStringList values = valuesOf(lens, facet);
        if (values.contains(option)
            || (facet == Facet::Format && option == QLatin1String("current") && !currentFormat.isEmpty()
                && values.contains(currentFormat)))
            ++n;
    }
    return n;
}

int countPassing(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat)
{
    return int(std::count_if(lenses.begin(), lenses.end(),
                             [&](const PsfInfo &lens) { return passes(lens, filters, currentFormat); }));
}

QString sortName(SortKey key)
{
    switch (key) {
    case SortKey::Format: return QStringLiteral("Format");
    case SortKey::Year: return QStringLiteral("Year");
    case SortKey::Name: return QStringLiteral("Name");
    case SortKey::Angle: return QStringLiteral("Angle of view");
    case SortKey::Speed: return QStringLiteral("Speed");
    case SortKey::Sharpness: return QStringLiteral("Sharpness");
    }
    return {};
}

std::vector<Row> arrange(const std::vector<PsfInfo> &lenses, const Filters &filters, const QString &currentFormat,
                         SortKey key, bool ascending)
{
    struct Item {
        int index;
        int rank;        // the group's place; ascending or descending already applied
        QString group;   // its heading, without the count
        double value;    // within the group, ascending or descending already applied
        QString name;
    };
    const QStringList keys = formatKeys();
    constexpr int first = -100000, last = 100000;
    std::vector<Item> items;
    for (int i = 0; i < int(lenses.size()); ++i) {
        const PsfInfo &lens = lenses[size_t(i)];
        if (!passes(lens, filters, currentFormat))
            continue;
        Item item{i, 0, QString(), 0, lens.name};
        const double sign = ascending ? 1 : -1;
        auto classed = [&](const QStringList &classes, const QString &cls, const QString &unknown) {
            const int at = int(classes.indexOf(cls));
            item.rank = at < 0 ? last : int(sign) * at;
            item.group = at < 0 ? unknown : readable(cls);
        };
        switch (key) {
        case SortKey::Format: {
            // a lens made for the current format sits in its group, at the top
            QString group = !currentFormat.isEmpty() && lens.madeFor.contains(currentFormat) ? currentFormat : ownFormat(lens);
            const int at = int(keys.indexOf(group));
            item.rank = group.isEmpty() || at < 0 ? last : group == currentFormat ? first : int(sign) * at;
            item.group = group.isEmpty() ? QStringLiteral("Other")
                : formatLabel(group) + (group == currentFormat ? QStringLiteral(" (current Lens format)") : QString());
            item.value = sign * (lens.year > 0 ? lens.year : 3000);
            break;
        }
        case SortKey::Year:
            classed(eras(), eraOf(lens), QStringLiteral("Year unknown"));
            item.value = sign * (lens.year > 0 ? lens.year : 3000);
            break;
        case SortKey::Name:
            item.rank = 0;
            item.value = 0;
            break;
        case SortKey::Angle:
            classed(angles(), angleOf(lens), QStringLiteral("Angle of view unknown"));
            item.value = -sign * angleOfView(lens); // ascending: widest first
            break;
        case SortKey::Speed:
            classed(speeds(), speedOf(lens), QStringLiteral("Speed unknown"));
            item.value = sign * lens.apertureMin;
            break;
        case SortKey::Sharpness: {
            const QString cls = sharpnessOf(lens);
            const int at = int(sharpnesses().indexOf(cls));
            const bool modelled = at >= 0 && at < 4;
            item.rank = modelled ? int(sign) * at : last;
            item.group = readable(cls);
            item.value = sign * lens.mtf50PictureOpen;
            break;
        }
        }
        items.push_back(item);
    }
    std::stable_sort(items.begin(), items.end(), [ascending](const Item &a, const Item &b) {
        if (a.rank != b.rank)
            return a.rank < b.rank;
        if (a.value != b.value)
            return a.value < b.value;
        const int byName = QString::localeAwareCompare(a.name, b.name);
        return ascending ? byName < 0 : byName > 0;
    });
    std::vector<Row> rows;
    const bool headed = key != SortKey::Name;
    for (size_t i = 0; i < items.size(); ++i) {
        if (headed && (i == 0 || items[i].group != items[i - 1].group)) {
            size_t n = i;
            while (n < items.size() && items[n].group == items[i].group)
                ++n;
            rows.push_back({items[i].group + QStringLiteral(" · %1").arg(n - i), -1});
        }
        rows.push_back({QString(), items[i].index});
    }
    return rows;
}

QString storeState(const Filters &filters, SortKey key, bool ascending)
{
    QStringList parts;
    parts << QStringLiteral("sort=%1").arg(int(key)) << QStringLiteral("ascending=%1").arg(ascending ? 1 : 0)
          << QStringLiteral("real=%1").arg(filters.realOnly ? 1 : 0);
    for (const auto &[facet, options] : filters.chosen) {
        if (options.empty())
            continue;
        QStringList values(options.begin(), options.end());
        parts << QStringLiteral("f%1=%2").arg(int(facet)).arg(values.join(QLatin1Char(',')));
    }
    return parts.join(QLatin1Char(';'));
}

void readState(const QString &text, Filters &filters, SortKey &key, bool &ascending)
{
    filters = {};
    key = SortKey::Format;
    ascending = true;
    for (const QString &part : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const QString name = part.section(QLatin1Char('='), 0, 0), value = part.section(QLatin1Char('='), 1);
        if (name == QLatin1String("sort")) {
            const int k = value.toInt();
            if (k >= 0 && k < kSortCount)
                key = SortKey(k);
        } else if (name == QLatin1String("ascending")) {
            ascending = value != QLatin1String("0");
        } else if (name == QLatin1String("real")) {
            filters.realOnly = value == QLatin1String("1");
        } else if (name.startsWith(QLatin1Char('f'))) {
            const int f = name.mid(1).toInt();
            if (f >= 0 && f < kFacetCount)
                for (const QString &v : value.split(QLatin1Char(','), Qt::SkipEmptyParts))
                    filters.chosen[Facet(f)].insert(v);
        }
    }
}

std::vector<ShortGroup> shortList(const std::vector<PsfInfo> &lenses, const QStringList &favourites,
                                  const QStringList &recent, const QString &currentFormat, bool allBase,
                                  const QString &currentId, const std::vector<int> &forFilm,
                                  const QString &forFilmHeading)
{
    QHash<QString, int> byId;
    for (int i = 0; i < int(lenses.size()); ++i)
        byId.insert(lenses[size_t(i)].id, i);
    std::set<int> listed;
    std::vector<ShortGroup> groups;
    ShortGroup film{forFilmHeading, {}};
    for (int i : forFilm) {
        if (film.lenses.size() >= 5)
            break;
        if (i >= 0 && i < int(lenses.size()) && listed.insert(i).second)
            film.lenses.push_back(i);
    }
    if (!film.lenses.empty())
        groups.push_back(film);
    ShortGroup favs{QStringLiteral("Favourites"), {}};
    for (const QString &id : favourites)
        if (byId.contains(id) && listed.insert(byId.value(id)).second)
            favs.lenses.push_back(byId.value(id));
    ShortGroup recents{QStringLiteral("Recent"), {}};
    for (const QString &id : recent) {
        if (recents.lenses.size() >= 5)
            break;
        if (byId.contains(id) && listed.insert(byId.value(id)).second)
            recents.lenses.push_back(byId.value(id));
    }
    if (!currentId.isEmpty() && byId.contains(currentId) && listed.insert(byId.value(currentId)).second)
        recents.lenses.insert(recents.lenses.begin(), byId.value(currentId));
    if (!favs.lenses.empty())
        groups.push_back(favs);
    if (!recents.lenses.empty())
        groups.push_back(recents);
    // the base lenses, by format: the current one's first
    bool currentHas = false;
    for (const PsfInfo &lens : lenses)
        if (lens.base && lens.madeFor.contains(currentFormat))
            currentHas = true;
    const bool every = allBase || !currentHas;
    QStringList order = formatKeys();
    if (order.removeAll(currentFormat) > 0)
        order.prepend(currentFormat);
    std::map<QString, std::vector<int>> byFormat;
    for (int i = 0; i < int(lenses.size()); ++i) {
        const PsfInfo &lens = lenses[size_t(i)];
        if (!lens.base || listed.count(i))
            continue;
        if (!every && !lens.madeFor.contains(currentFormat))
            continue;
        const QString group = lens.madeFor.contains(currentFormat) ? currentFormat : ownFormat(lens);
        byFormat[group].push_back(i);
    }
    for (const QString &key : order) {
        const auto it = byFormat.find(key);
        if (it == byFormat.end())
            continue;
        groups.push_back({QStringLiteral("Base lenses · ") + formatLabel(key), it->second});
    }
    if (const auto it = byFormat.find(QString()); it != byFormat.end())
        groups.push_back({QStringLiteral("Base lenses"), it->second});
    return groups;
}

int filmYear(const std::string &stock)
{
    // Films still made, or made over decades, have no year: any lens of
    // their format fits them.
    static const std::map<std::string, int> years = {
        {"nbs_1922_ordinary_plate", 1922},
        {"nbs_1922_orthochromatic_plate", 1922},
        {"nbs_1922_panchromatic_plate", 1922},
        {"autochrome_lumiere", 1907},
    };
    const auto it = years.find(stock);
    return it == years.end() ? 0 : it->second;
}

QString filmLensFormat(const std::string &filmFormat)
{
    return effectiveFormat(LensSimulation{}, filmFormat);
}

std::vector<int> lensesForFilm(const std::vector<PsfInfo> &lenses, const QString &formatKey, int year)
{
    // the lenses made for the format; if none, for the nearest format a lens was made for
    auto madeFor = [&](const QString &key) {
        std::vector<int> out;
        for (int i = 0; i < int(lenses.size()); ++i)
            if (lenses[size_t(i)].madeFor.contains(key))
                out.push_back(i);
        return out;
    };
    std::vector<int> fit = madeFor(formatKey);
    if (fit.empty() && formatDiagonal(formatKey) > 0) {
        const double target = formatDiagonal(formatKey);
        QString nearest;
        for (const QString &key : formatKeys())
            if (!madeFor(key).empty()
                && (nearest.isEmpty()
                    || std::abs(std::log(formatDiagonal(key) / target)) < std::abs(std::log(formatDiagonal(nearest) / target))))
                nearest = key;
        if (!nearest.isEmpty())
            fit = madeFor(nearest);
    }
    // not newer than the film, when the film has a year and such lenses exist
    if (year > 0) {
        std::vector<int> older;
        for (int i : fit)
            if (lenses[size_t(i)].year > 0 && lenses[size_t(i)].year <= year)
                older.push_back(i);
        if (!older.empty())
            fit = older;
    }
    // the angle of view on the lens's own format, degrees diagonal; 0 unknown
    auto angle = [&](const PsfInfo &lens) {
        const double own = formatDiagonal(ownFormat(lens)), focal = ownFocalLength(lens);
        if (!(own > 0) || !(focal > 0))
            return 0.0;
        return 2 * std::atan(own / (2 * focal)) * 180 / 3.14159265358979323846;
    };
    std::stable_sort(fit.begin(), fit.end(), [&](int a, int b) {
        const auto key = [&](const PsfInfo &l) {
            const double degrees = angle(l);
            const bool normal = degrees >= 40 && degrees <= 60;
            // normal lenses newest first; the others nearest a normal angle first
            const double next = normal ? -l.year : degrees > 0 ? std::abs(std::log(degrees / 50)) : 1e9;
            return std::make_tuple(!isRealData(l), !normal, !l.base, next);
        };
        return key(lenses[size_t(a)]) < key(lenses[size_t(b)]);
    });
    return fit;
}

int filmPick(const std::vector<PsfInfo> &lenses, const std::vector<int> &fit, const QString &currentId)
{
    for (int i : fit)
        if (!currentId.isEmpty() && lenses[size_t(i)].id == currentId)
            return i;
    return fit.empty() ? -1 : fit.front();
}

QString forFilmHeading(const QString &formatKey, int year)
{
    QString heading = QStringLiteral("For this film · ") + formatLabel(formatKey);
    if (year > 0)
        heading += QStringLiteral(", up to %1").arg(year);
    return heading;
}

} // namespace lenslib
