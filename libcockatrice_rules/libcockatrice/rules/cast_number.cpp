#include "cast_number.h"

#include "alt_cast_spec.h"
#include "choose_spec.h"

namespace rules
{

std::optional<QPair<int, int>> castNumberRange(const ScriptAbility &ability)
{
    if (ability.kind != QLatin1String("SP") || ability.has(QStringLiteral("Cost")) ||
        ability.param(QStringLiteral("AnnounceType")).trimmed() != QLatin1String("ChooseNumber")) {
        return std::nullopt;
    }
    bool minOk = false;
    bool maxOk = false;
    const int min = ability.param(QStringLiteral("Min")).trimmed().toInt(&minOk);
    const int max = ability.param(QStringLiteral("Max")).trimmed().toInt(&maxOk);
    if (!minOk || !maxOk || min < 0 || max < min || max - min >= ChooseNumberSpec::kMaxOptions) {
        return std::nullopt;
    }
    return qMakePair(min, max);
}

std::optional<QPair<int, int>> castNumberRange(const CardFace &face)
{
    const ScriptAbility *spell = nullptr;
    for (const ScriptAbility &ability : face.abilities) {
        if (ability.kind == QLatin1String("SP")) {
            if (spell) {
                return std::nullopt;
            }
            spell = &ability;
        }
    }
    return spell ? castNumberRange(*spell) : std::nullopt;
}

QList<AnnouncedCost> announcedCosts(const CardFace &face)
{
    QList<AnnouncedCost> costs;
    for (const QString &line : face.keywords) {
        const AltCastSpec spec = AltCastSpec::parse(line);
        if (spec.kind == AltCastSpec::AnnouncedCost && spec.isSupported()) {
            costs.append({line.section(QLatin1Char(':'), 1), spec.cost});
        }
    }
    return costs;
}

} // namespace rules
