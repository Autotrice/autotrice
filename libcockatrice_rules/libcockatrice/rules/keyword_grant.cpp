#include "keyword_grant.h"

#include "alt_cast_spec.h"
#include "mana_ability.h"
#include "protection_spec.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

bool isFixedWard(const QString &keyword)
{
    static const QRegularExpression fixed(QStringLiteral(R"(^Ward:(\d+|(\{[0-9WUBRGCX/P]+\})+)$)"));
    return fixed.match(keyword).hasMatch();
}

bool wardCostOf(const QString &keyword, QString &cost)
{
    if (!keyword.startsWith(QLatin1String("Ward:"))) {
        return false;
    }
    cost = keyword.mid(5).trimmed();
    return !cost.isEmpty();
}

bool isChosenColorProtection(const QString &keyword)
{
    const QStringList parts = keyword.split(QLatin1Char(':'));
    return (parts.size() == 2 || parts.size() == 3) && parts[0] == QLatin1String("Protection") &&
           parts[1].trimmed() == QLatin1String("Card.ChosenColor");
}

bool isGrantableParamKeyword(const QString &keyword)
{
    static const QRegularExpression payLife(QStringLiteral(R"(^Ward:PayLife<[1-9]\d*>$)"));
    static const QRegularExpression landwalk(
        QStringLiteral(R"(^Landwalk:(Plains|Island|Swamp|Mountain|Forest|Desert|Gate|Lair|Locus|Cave)$)"));
    if (payLife.match(keyword).hasMatch() || landwalk.match(keyword).hasMatch()) {
        return true;
    }
    if (!keyword.startsWith(QLatin1String("Protection"))) {
        return false;
    }
    if (isChosenColorProtection(keyword)) {
        return true;
    }
    if (keyword.startsWith(QLatin1String("Protection:"))) {
        // `Protection:<quality>[:<text>]`; a further `:<exception>` (702.16n-p) is not read, so it stays manual.
        const QStringList parts = keyword.split(QLatin1Char(':'));
        const QString quality = parts.value(1).trimmed();
        if (parts.size() > 3 || quality.contains(QLatin1String("Player")) ||
            quality.contains(QLatin1String("Emblem")) || quality.contains(QLatin1String("Chosen")) ||
            quality.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    const ProtectionSpec spec = ProtectionSpec::parse(keyword);
    return spec.present && (spec.everything || spec.eachColor || spec.selector.isSupported());
}

QString continuousAffectedSelector(const ScriptAbility &ability, QStringList &unsupported)
{
    const bool hasAffected = ability.has(QStringLiteral("Affected"));
    const QString affected = ability.param(QStringLiteral("Affected")).trimmed();
    QString selector;
    if (ability.has(QStringLiteral("AffectedDefined"))) {
        QString defined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
        if (defined == QLatin1String("AttachedBy Self")) {
            defined = QStringLiteral("Attached"); // Forge's spelling for the card the source is attached to
        }
        if (defined == QLatin1String("Self") && (!hasAffected || !affected.contains(QLatin1Char(',')))) {
            // `AffectedDefined$ Self | Affected$ Card.attacking`: the source itself, while it matches the filter.
            selector = !hasAffected ? QStringLiteral("Card.Self")
                                    : affected + (affected.contains(QLatin1Char('.')) ? QStringLiteral("+Self")
                                                                                      : QStringLiteral(".Self"));
        } else if ((defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped") ||
                    defined == QLatin1String("Attached")) &&
                   !affected.contains(QLatin1Char(','))) {
            const QString attached = defined == QLatin1String("Enchanted")  ? QStringLiteral("EnchantedBy")
                                     : defined == QLatin1String("Equipped") ? QStringLiteral("EquippedBy")
                                                                            : QStringLiteral("AttachedBy");
            const QString base = hasAffected ? affected : QStringLiteral("Card");
            selector = base + (base.contains(QLatin1Char('.')) ? QStringLiteral("+") : QStringLiteral(".")) + attached;
        } else {
            unsupported.append(QStringLiteral("affected:") + defined);
        }
    } else if (hasAffected) {
        selector = affected;
    } else {
        unsupported.append(QStringLiteral("affected:missing"));
    }
    return selector;
}

bool effectZoneNames(const ScriptAbility &ability, const QString &zoneWord)
{
    const QString zones = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield"));
    for (const QString &zone : zones.split(QLatin1Char(','))) {
        if (zone.trimmed() == zoneWord || zone.trimmed() == QLatin1String("All")) {
            return true;
        }
    }
    return false;
}

bool effectZonesWalked(const ScriptAbility &ability)
{
    static const QSet<QString> walked = {"Battlefield", "Graveyard", "Exile"};
    const QString zones = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield"));
    for (const QString &zone : zones.split(QLatin1Char(','))) {
        if (!walked.contains(zone.trimmed())) {
            return false;
        }
    }
    return true;
}

KeywordGrant
KeywordGrant::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars, bool battlefieldStatic)
{
    KeywordGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("AddKeyword"))) {
        return result;
    }
    // A static that works on cards in another zone does not change what is on the battlefield.
    if (ability.has(QStringLiteral("AffectedZone")) &&
        ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Battlefield")) {
        return result;
    }
    result.present = true;

    // Other readers judge CanBlock*, AddType, Set*, Add{Ability,Trigger}; gate keys are StaticCondition's.
    static const QSet<QString> allowed = {
        "Affected",    "AffectedDefined", "AddKeyword", "AddPower",     "AddToughness", "AffectedZone",
        "EffectZone",  "AddType",         "SetPower",   "SetToughness", "Station",      "CanBlockAmount",
        "CanBlockAny", "AddAbility",      "AddTrigger", "AddSVar",      "Goad"}; // Goad$: GoadStatic's
    for (const auto &param : ability.params) {
        // STATION-ADDSTATIC, GRANT-STATIC: AddStaticAbility$ is AbilityGrant's to judge.
        const bool staticGrant = param.first == QLatin1String("AddStaticAbility");
        // REMOVE-TYPES: the Remove keys are TypeGrant's; a line it refuses grants no keyword either.
        const bool typeRemoval = TypeRemoval::isKey(param.first) && TypeGrant::parse(ability, svars).supported();
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !StaticCondition::isGateKey(param.first) && !staticGrant && !typeRemoval) {
            result.unsupported.append(QStringLiteral("param:") + param.first);
        }
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.unsupported.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.unsupported.append(result.condition.unmeasurable(svars));
        }
    }
    if (!effectZonesWalked(ability)) {
        result.unsupported.append(QStringLiteral("param:EffectZone"));
    }

    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }

    for (const QString &raw : ability.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
        const QString keyword = raw.trimmed();
        if (keyword.isEmpty()) {
            continue;
        }
        // Parameterised keywords (`Ward:2`, `Protection from black`, `MustBeBlockedBy Creature.X`) need more
        // than a name to enforce.
        const bool readable = battlefieldStatic && isGrantableParamKeyword(keyword);
        if (!readable &&
            ((!isFixedWard(keyword) && keyword.contains(QLatin1Char(':'))) || keyword.contains(QLatin1Char('.')) ||
             keyword.startsWith(QLatin1String("Protection")) || keyword.startsWith(QLatin1String("MustBe")))) {
            result.unsupported.append(QStringLiteral("keyword:") + keyword);
        }
        result.keywords.append(keyword);
    }
    result.unsupported.removeDuplicates();
    return result;
}

ZoneKeywordGrant ZoneKeywordGrant::parse(const ScriptAbility &ability)
{
    ZoneKeywordGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("AddKeyword")) ||
        ability.param(QStringLiteral("AffectedZone")).trimmed() != QLatin1String("Hand")) {
        return result;
    }
    result.present = true;
    static const QSet<QString> allowed = {"Affected", "AddKeyword", "AffectedZone", "EffectZone"};
    for (const auto &param : ability.params) {
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first)) {
            result.unsupported.append(QStringLiteral("param:") + param.first);
        }
    }
    if (ability.has(QStringLiteral("EffectZone")) &&
        ability.param(QStringLiteral("EffectZone")).trimmed() != QLatin1String("Battlefield")) {
        result.unsupported.append(QStringLiteral("param:EffectZone"));
    }
    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }
    for (const QString &raw : ability.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
        const QString keyword = raw.trimmed();
        if (keyword.isEmpty()) {
            continue;
        }
        result.keywords.append(keyword);
        const AltCastSpec spec = AltCastSpec::parse(keyword);
        if (spec.kind != AltCastSpec::Cycling || !spec.isSupported()) {
            result.unsupported.append(QStringLiteral("zone-keyword:") + keyword.section(QLatin1Char(':'), 0, 0));
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

} // namespace rules
