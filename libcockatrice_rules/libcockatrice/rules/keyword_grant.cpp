// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "keyword_grant.h"

#include "alt_cast_spec.h"
#include "attach_spec.h"
#include "cant_target.h"
#include "combat_restriction.h"
#include "cost_modifier.h"
#include "count_expr.h"
#include "lose_abilities.h"
#include "mana_ability.h"
#include "player_spec.h"
#include "protection_spec.h"
#include "refusal_reason.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>
#include <utility>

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

bool isHostProtectionException(const QString &exception)
{
    return exception.trimmed() == QLatin1String("Card.CardUID_HostCardUID");
}

bool isChosenColorProtection(const QString &keyword)
{
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.size() < 2 || parts[0] != QLatin1String("Protection") ||
        parts[1].trimmed() != QLatin1String("Card.ChosenColor")) {
        return false;
    }
    // part 2 is the effect text; the trailing fields name what the protection does not stop (an attached Aura or
    // Equipment its controller owns, the card that granted it, SBA). Each is read like ProtectionSpec reads it.
    for (int i = 3; i < parts.size(); ++i) {
        for (const QString &raw : parts[i].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            QString exception = raw.trimmed();
            if (exception.isEmpty() || exception == QLatin1String("SBA") || isHostProtectionException(exception)) {
                continue;
            }
            exception.replace(QLatin1String("Player.PlayerUID_HostCardControllerUID"),
                              QLatin1String("Player.EnchantedController"));
            if (!ValidSelector::parse(exception).isSupported()) {
                return false;
            }
        }
    }
    return true;
}

namespace
{
bool hasChosenTypeToken(const QString &quality)
{
    if (quality == QLatin1String("ChosenType")) {
        return true;
    }
    const qsizetype dot = quality.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        return false;
    }
    return quality.mid(dot + 1).split(QLatin1Char('+')).contains(QLatin1String("ChosenType"));
}

QString substituteChosenTypeToken(const QString &quality, const QString &chosenType)
{
    if (quality == QLatin1String("ChosenType")) {
        return chosenType;
    }
    const qsizetype dot = quality.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        return {};
    }
    QStringList props = quality.mid(dot + 1).split(QLatin1Char('+'));
    for (QString &prop : props) {
        if (prop == QLatin1String("ChosenType")) {
            prop = chosenType;
        }
    }
    return quality.left(dot + 1) + props.join(QLatin1Char('+'));
}
} // namespace

bool isChosenTypeProtection(const QString &keyword)
{
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if ((parts.size() != 2 && parts.size() != 3) || parts[0] != QLatin1String("Protection")) {
        return false;
    }
    const QString quality = parts[1].trimmed();
    if (quality.contains(QLatin1String("Player")) || quality.contains(QLatin1String("Emblem")) ||
        quality.contains(QLatin1String("Remembered")) || !hasChosenTypeToken(quality)) {
        return false;
    }
    const QString substituted = substituteChosenTypeToken(quality, QStringLiteral("Creature"));
    if (substituted.isEmpty() || substituted.contains(QLatin1String("Chosen"))) {
        return false;
    }
    return quality == QLatin1String("ChosenType") || ValidSelector::parse(quality).isSupported();
}

QString resolveChosenTypeProtection(const QString &keyword, const QString &chosenType)
{
    const QString chosen = chosenType.trimmed();
    if (chosen.isEmpty() || !isChosenTypeProtection(keyword)) {
        return {};
    }
    const QString quality = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
    const QString resolved = substituteChosenTypeToken(quality, chosen);
    if (resolved.isEmpty() || !ValidSelector::parse(resolved).isSupported()) {
        return {};
    }
    return QStringLiteral("Protection:") + resolved;
}

bool isChosenPlayerProtection(const QString &keyword)
{
    const QStringList parts = keyword.split(QLatin1Char(':'));
    return (parts.size() == 2 || parts.size() == 3) && parts[0] == QLatin1String("Protection") &&
           parts[1].trimmed() == QLatin1String("Player.PlayerUID_ChosenPlayerUID");
}

bool isYourChosenNameProtection(const ScriptAbility &ability, const QString &keyword)
{
    return ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("You") &&
           keyword.startsWith(QLatin1String("Protection:")) &&
           keyword.section(QLatin1Char(':'), 1, 1).trimmed() == QLatin1String("ChosenName");
}

namespace
{
const QLatin1String kChosenParity("cmcChosenEvenOdd");
const QLatin1String kChosenNumber("cmcNEChosenNumber");
} // namespace

QString resolveChosenValueProtection(const QString &keyword, const QString &parity, std::optional<int> number)
{
    if (!keyword.startsWith(QLatin1String("Protection:"))) {
        return {};
    }
    QString quality = keyword.section(QLatin1Char(':'), 1, 1);
    const bool readsParity = quality.contains(kChosenParity);
    const bool readsNumber = quality.contains(kChosenNumber);
    if ((!readsParity && !readsNumber) || (readsParity && parity != QLatin1String("Odd") && parity != "Even") ||
        (readsNumber && !number)) {
        return {};
    }
    quality.replace(kChosenParity, QLatin1String("cmc") + parity);
    if (number) {
        quality.replace(kChosenNumber, QStringLiteral("cmcNE%1").arg(*number));
    }
    if (quality.contains(QLatin1String("Chosen")) ||
        !ProtectionSpec::parse(QStringLiteral("Protection:") + quality).selector.isSupported()) {
        return {};
    }
    // The trailing text describes the unresolved quality, so it is dropped.
    return QStringLiteral("Protection:") + quality;
}

bool isOwnChosenValueProtection(const ScriptAbility &ability,
                                const QString &keyword,
                                const QMap<QString, QString> &svars)
{
    if (ability.param(QStringLiteral("AffectedDefined")).trimmed() != QLatin1String("Self") ||
        ability.has(QStringLiteral("Affected")) ||
        resolveChosenValueProtection(keyword, QStringLiteral("Odd"), 0).isEmpty()) {
        return false;
    }
    const auto chooses = [&svars](const char *api) {
        const QString line = QStringLiteral("DB$ ") + QLatin1String(api);
        return std::any_of(svars.cbegin(), svars.cend(),
                           [&line](const QString &svar) { return svar.startsWith(line + QLatin1String(" |")); });
    };
    return (!keyword.contains(kChosenParity) || chooses("ChooseEvenOdd")) &&
           (!keyword.contains(kChosenNumber) || chooses("ChooseNumber"));
}

QString playerProtectionKeyword(int playerId)
{
    return QStringLiteral("Protection:Player.PlayerUID_%1:the chosen player").arg(playerId);
}

bool isChosenTypeLandwalk(const QString &keyword)
{
    return keyword == QLatin1String("Landwalk:ChosenType");
}

bool isYourBasicLandwalk(const QString &keyword)
{
    return keyword == QLatin1String("Landwalk:YourBasic");
}

bool isVariableWard(const QString &keyword, const QMap<QString, QString> &svars, QString *varName)
{
    static const QRegularExpression varWard(QStringLiteral(R"(^Ward:([A-Za-z][A-Za-z0-9_]*)$)"));
    const QRegularExpressionMatch match = varWard.match(keyword);
    if (!match.hasMatch()) {
        return false;
    }
    const QString name = match.captured(1);
    if (!svars.contains(name) || !CountExpr::parseAmount(name, svars).isSupported()) {
        return false;
    }
    if (varName) {
        *varName = name;
    }
    return true;
}

/// T6-KW-COMBAT-TEXT: the sentence forms a Continuous grant or an animation may carry. effectPreventsDamage
/// matches the granted line exactly like a printed one, so the shield is read for the permanent that has it.
static bool isDamagePreventionSentence(const QString &keyword)
{
    static const QSet<QString> damageSentences = {
        QStringLiteral("Prevent all damage that would be dealt to CARDNAME."),
        QStringLiteral("Prevent all damage that would be dealt by CARDNAME."),
        QStringLiteral("Prevent all damage that would be dealt to and dealt by CARDNAME."),
        QStringLiteral("Prevent all combat damage that would be dealt to CARDNAME."),
        QStringLiteral("Prevent all combat damage that would be dealt by CARDNAME."),
        QStringLiteral("Prevent all combat damage that would be dealt to and dealt by CARDNAME.")};
    return damageSentences.contains(keyword);
}

bool isGrantableParamKeyword(const QString &keyword, const QMap<QString, QString> &svars)
{
    // A Saga that enters with it asks for the chapter (server_saga.cpp reads the grants as the Saga enters).
    if (keyword == QLatin1String("Read ahead")) {
        return true;
    }
    static const QRegularExpression payLife(QStringLiteral(R"(^Ward:PayLife<[1-9]\d*>$)"));
    static const QRegularExpression toxic(QStringLiteral(R"(^Toxic:[1-9]\d*$)"));
    // Shown on the card; no server reader acts on the number or restriction. Banding's damage is divided by askDivision
    // (server_combat.cpp hasBandingKeyword); the attack and combat-damage triggers stay with the players.
    static const QRegularExpression numbered(
        QStringLiteral(R"(^(Annihilator|Afflict|Renown|Modular|Afterlife|Poisonous|Absorb|Bushido|Bloodthirst|)"
                       R"(Firebending|Fabricate):[1-9]\d*$)"));
    // `X` is the amount the script defines (Annihilator:X, Bushido:X); without the SVar it is unreadable.
    static const QRegularExpression variable(QStringLiteral(R"(^(Annihilator|Bushido):X$)"));
    static const QRegularExpression bandsWith(QStringLiteral(R"(^Bands with other:[^:]+:[^:]+$)"));
    // T6-KW-COMBAT-TEXT: `Soulshift:N` is the shape `CalcKeywordN$` fills in. N itself is the other reader's
    // (the line stays manual when it can't compute it); the keyword is only shown and no server reader acts on it.
    static const QRegularExpression soulshiftN(QStringLiteral(R"(^Soulshift:N$)"));
    if (numbered.match(keyword).hasMatch() || bandsWith.match(keyword).hasMatch() ||
        soulshiftN.match(keyword).hasMatch() || isDamagePreventionSentence(keyword)) {
        return true;
    }
    if (variable.match(keyword).hasMatch() && svars.contains(QStringLiteral("X")) &&
        CountExpr::parseAmount(QStringLiteral("X"), svars).isSupported()) {
        return true;
    }
    if (payLife.match(keyword).hasMatch() || isChosenTypeLandwalk(keyword) || isYourBasicLandwalk(keyword) ||
        toxic.match(keyword).hasMatch()) {
        return true;
    }
    // `Landwalk:<ValidLand>[:<text>]`: the same selector checkKeywords judges, read against the defender's lands.
    const QString land = landwalkSelectorText(keyword);
    if (!land.isEmpty() && ValidSelector::parse(land).isSupported()) {
        return true;
    }
    // `MustBeBlockedBy <ValidCard>` (space or colon): a combat restriction the players apply.
    if (keyword.startsWith(QLatin1String("MustBeBlockedBy"))) {
        QString selector = keyword.mid(16).trimmed();
        if (selector.startsWith(QLatin1Char(':'))) {
            selector = selector.mid(1).trimmed();
        }
        return !selector.isEmpty() && ValidSelector::parse(selector).isSupported();
    }
    // An aura's enchant restriction, read by the attach machinery: the selector (and the graveyard form) is the same
    // one AttachSpec parses for a printed `K:Enchant:` line.
    AttachSpec::Enchant enchant;
    if (keyword.startsWith(QLatin1String("Enchant")) && AttachSpec::parseEnchant(keyword, enchant)) {
        return enchant.isSupported();
    }
    // Storage Matrix / K'rrik: the keyword is shown on the card and the players apply it by hand; no server reader
    // re-creates the choice or the alternative payment for a granted copy.
    if ((keyword.startsWith(QLatin1String("OnlyUntapChosen:")) ||
         keyword.startsWith(QLatin1String("PayLifeInsteadOf:"))) &&
        !keyword.section(QLatin1Char(':'), 1).trimmed().isEmpty()) {
        return true;
    }
    if (keyword.startsWith(QLatin1String("Hexproof:"))) {
        const QStringList parts = keyword.split(QLatin1Char(':'));
        const QString quality = parts.value(1).trimmed();
        if ((parts.size() != 2 && parts.size() != 3) || quality.isEmpty() ||
            quality.contains(QLatin1String("Player")) || quality.contains(QLatin1String("Emblem")) ||
            quality.contains(QLatin1String("Chosen")) || quality.contains(QLatin1String("Remembered"))) {
            return false;
        }
        return ValidSelector::parse(quality).isSupported();
    }
    if (!keyword.startsWith(QLatin1String("Protection"))) {
        return false;
    }
    if (keyword == QLatin1String("Protection")) {
        // A bare Protection marker (shared-keyword lines: "as long as a creature card with ... protection is in a
        // graveyard"): ProtectionSpec reads it as unknown protection, so the grant is understood and the players
        // resolve the protected card's targeting.
        return true;
    }
    if (isChosenColorProtection(keyword) || isChosenTypeProtection(keyword)) {
        return true;
    }
    if (keyword.startsWith(QLatin1String("Protection:"))) {
        // `Protection:<quality>[:<text>[:<exception>[,<exception>]]]`. ProtectionSpec reads the exceptions; one it
        // can't read would make every protected answer Unknown, so it stays manual here.
        const QStringList parts = keyword.split(QLatin1Char(':'));
        const QString quality = parts.value(1).trimmed();
        // PROTECTION-FORMS: `Player.Opponent` is read from who controls the source. A chosen name, number or parity
        // (and a remembered object) is not known where the protected permanent is judged: the answer would always be
        // Unknown, so nothing would be blocked or prevented. A chosen player is isChosenPlayerProtection's.
        if ((quality.contains(QLatin1String("Player")) && !PlayerSpec::parse(quality).isOpponentsOnly()) ||
            quality.contains(QLatin1String("Emblem")) || quality.contains(QLatin1String("Chosen")) ||
            quality.contains(QLatin1String("Remembered"))) {
            return false;
        }
        for (int i = 3; i < parts.size(); ++i) {
            for (const QString &raw : parts[i].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString exception = raw.trimmed();
                if (exception.isEmpty() || exception == QLatin1String("SBA") || isHostProtectionException(exception)) {
                    continue;
                }
                if (!ValidSelector::parse(exception).isSupported()) {
                    return false;
                }
            }
        }
    }
    const ProtectionSpec spec = ProtectionSpec::parse(keyword);
    return spec.present && (spec.everything || spec.eachColor || spec.dynamic != ProtectionSpec::Dynamic::None ||
                            spec.selector.isSupported());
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
    // The zones ContinuousWalk hosts a static from. `All` names every zone, so the host is read wherever it is.
    static const QSet<QString> walked = {"Battlefield", "Graveyard", "Exile", "Command", "Stack", "All"};
    const QString zones = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield"));
    for (const QString &zone : zones.split(QLatin1Char(','))) {
        if (!walked.contains(zone.trimmed())) {
            return false;
        }
    }
    return true;
}

SharedKeywordSpec SharedKeywordSpec::parse(const ScriptAbility &ability)
{
    SharedKeywordSpec result;
    if (!ability.has(QStringLiteral("SharedKeywordsZone"))) {
        if (ability.has(QStringLiteral("SharedRestrictions"))) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:SharedRestrictions")));
        }
        return result;
    }
    result.present = true;
    ScriptAbility zoneLine;
    zoneLine.params.append({QStringLiteral("AffectedZone"), ability.param(QStringLiteral("SharedKeywordsZone"))});
    const AffectedZones zones = AffectedZones::parse(zoneLine);
    // The library is hidden and no card shares keywords across it: refuse rather than read a whole deck. SHARED-
    // KEYWORDS-PINNED: a pump or counter whose restriction names one card (`Card.TriggeredCard` for the creature that
    // entered, `Card.IsRemembered` for the cards a PeekAndReveal looked at) reads nothing else, so the library may be
    // listed there (Mutable Pupa, Priest of Possibility). A static keeps refusing it.
    static const QRegularExpression pinned(QStringLiteral("^(Card|Creature)\\.(TriggeredCard|IsRemembered)$"));
    const bool onePinnedCard = ability.api != QLatin1String("Continuous") &&
                               pinned.match(ability.param(QStringLiteral("SharedRestrictions")).trimmed()).hasMatch();
    if (!zones.isSupported() || (zones.names(QStringLiteral("Library")) && !onePinnedCard)) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:SharedKeywordsZone")));
    } else if (zones.all) {
        result.zones = {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Exile"),
                        QStringLiteral("Command"),     QStringLiteral("Stack"),     QStringLiteral("Hand")};
        if (onePinnedCard) {
            result.zones.append(QStringLiteral("Library"));
        }
    } else {
        result.zones = zones.words;
    }
    if (!ability.has(QStringLiteral("SharedRestrictions"))) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:SharedRestrictions")));
    } else {
        result.restrictions = ValidSelector::parse(ability.param(QStringLiteral("SharedRestrictions")).trimmed());
        if (!result.restrictions.unsupported.isEmpty()) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:SharedRestrictions")));
        }
    }
    return result;
}

bool isDefinedManaValueProtection(const ScriptAbility &ability, const QString &keyword)
{
    const QString defined = ability.param(QStringLiteral("KeywordDefined")).trimmed();
    return keyword == QLatin1String("Protection from EachCMCAmongDefined") && !defined.isEmpty() &&
           ValidSelector::parse(defined).isSupported();
}

KeywordGrant KeywordGrant::parse(const ScriptAbility &ability,
                                 const QMap<QString, QString> &svars,
                                 bool battlefieldStatic,
                                 bool anyZone,
                                 bool buffGrant)
{
    KeywordGrant result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("AddKeyword"))) {
        return result;
    }
    result.zones = AffectedZones::parse(ability);
    // A static that works only on cards in another zone changes nothing on the battlefield. `anyZone` is the
    // server's cross-zone reader, which matches the card's own zone and keeps the grant for it.
    if (!anyZone && !result.zones.names(QStringLiteral("Battlefield"))) {
        return result;
    }
    if (!result.zones.isSupported()) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:AffectedZone")));
    }
    result.present = true;

    // Other readers judge CanBlock*, AddType, Set*, Add{Ability,Trigger}; gate keys are StaticCondition's.
    static const QSet<QString> allowed = {"Affected", "AffectedDefined", "AddKeyword", "AddPower", "AddToughness",
                                          "AffectedZone", "EffectZone", "AddType", "SetPower", "SetToughness",
                                          "Station", "CanBlockAmount", "CanBlockAny", "AddAbility", "AddTrigger",
                                          "AddSVar", "Goad", "SetColor", "AddColor",
                                          // CONT-REMOVE-KEYWORD: RemoveKeyword$/CantHaveKeyword$ are KeywordRemoval's;
                                          // a line grants a keyword and removes another at once (Sky Tether).
                                          "RemoveKeyword", "CantHaveKeyword",
                                          // ANIM-SPEC-KEYS: the CDA flag is the P/T reader's (layer 7a); a keyword
                                          // granted beside it still applies.
                                          "CharacteristicDefining",
                                          // TOP-CARD-GATE / SHARED-KEYWORDS: read below.
                                          "TopCardOfLibraryIs", "SharedKeywordsZone",
                                          "SharedRestrictions"}; // Goad$: GoadStatic's, SetColor$: ColorStatic's
    // KEYWORD-DEFINED: `KeywordDefined$` is read only for the keyword it defines.
    bool definedKeyword = false;
    for (const QString &raw : ability.param(QStringLiteral("AddKeyword")).split(QLatin1Char('&'))) {
        definedKeyword = definedKeyword || (battlefieldStatic && isDefinedManaValueProtection(ability, raw.trimmed()));
    }
    for (const auto &param : ability.params) {
        // STATION-ADDSTATIC, GRANT-STATIC: AddStaticAbility$ is AbilityGrant's to judge.
        const bool staticGrant = param.first == QLatin1String("AddStaticAbility");
        // AG1: `Secondary$ True` on the outer line is a text marker.
        const bool marker =
            param.first == QLatin1String("Secondary") && param.second.trimmed() == QLatin1String("True");
        // REMOVE-TYPES: the Remove keys are TypeGrant's; a line it refuses grants no keyword either.
        const bool typeRemoval = TypeRemoval::isKey(param.first) && TypeGrant::parse(ability, svars).supported();
        // CONT-GRANTS-4: AddAllCreatureTypes$ (layer 4) is TypeGrant's; the keyword half still applies.
        const bool allCreatureTypes =
            param.first == QLatin1String("AddAllCreatureTypes") && TypeGrant::parse(ability, svars).supported();
        // R2c2: RemoveAllAbilities$ True beside the grant is LoseAbilitiesStatic's; the keyword outlives it.
        const bool loseAbilities = param.first == QLatin1String("RemoveAllAbilities") &&
                                   LoseAbilitiesStatic::parse(ability, svars).supported();
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !StaticCondition::isGateKey(param.first, ability) && !staticGrant && !typeRemoval && !allCreatureTypes &&
            !marker && !loseAbilities &&
            !(param.first == QLatin1String("SetName") && NameStatic::parse(ability).supported) &&
            !(param.first == QLatin1String("KeywordDefined") && definedKeyword)) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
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
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
    }
    // TOP-CARD-GATE: "as long as the top card of your library is a Goblin card" (Conspicuous Snoop, Vampire
    // Nocturnus). The server matches the selector against the controller's live top card on every call.
    if (ability.has(QStringLiteral("TopCardOfLibraryIs"))) {
        result.hasTopCard = true;
        result.topCard = ValidSelector::parse(ability.param(QStringLiteral("TopCardOfLibraryIs")).trimmed());
        if (!result.topCard.unsupported.isEmpty()) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs")));
        }
    }
    // SHARED-KEYWORDS: "as long as a creature card with flying is in a graveyard, CARDNAME has flying" (Cairn
    // Wanderer). Each written keyword is granted only while a card in the named zones matching the restriction has it.
    if (ability.has(QStringLiteral("SharedKeywordsZone")) || ability.has(QStringLiteral("SharedRestrictions"))) {
        const SharedKeywordSpec spec = SharedKeywordSpec::parse(ability);
        result.shared = spec.present;
        result.sharedZones = spec.zones;
        result.sharedRestrictions = spec.restrictions;
        result.unsupported.append(spec.unsupported);
    }

    QString selector = continuousAffectedSelector(ability, result.unsupported);
    // ANIM-SPEC-KEYS: a characteristic-defining line has no Affected$: it defines the permanent itself, as PtStatic
    // reads it. The keyword beside it is the permanent's own too.
    if (ability.param(QStringLiteral("CharacteristicDefining")).trimmed() == QLatin1String("True") &&
        !ability.has(QStringLiteral("Affected")) && !ability.has(QStringLiteral("AffectedDefined"))) {
        settle(result.unsupported, RefusalReason::fromLegacy(QStringLiteral("affected:missing")));
        selector = QStringLiteral("Card.Self");
    }
    // PLAYER-KEYWORD-MIXED: in `Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof` the `You` part is the
    // controller's keyword (PlayerKeywordStatic, read where a player is targeted); only the rest names permanents.
    if (!selector.isEmpty() && !ability.has(QStringLiteral("AffectedDefined")) && selector.contains(QLatin1Char(',')) &&
        PlayerKeywordStatic::parse(ability).supported()) {
        const QString permanents = PlayerKeywordStatic::permanentPartsOf(selector);
        if (!permanents.isEmpty()) {
            selector = permanents;
        }
    }
    if (!selector.isEmpty()) {
        // COMBAT-REFS: the keyword walk matches a battlefield grant against facts that carry the source's
        // combat relations (ContinuousWalk::affects), so blockingSource / blockedBySource are readable there.
        result.affected = ValidSelector::parse(selector, {.allowCombatRefs = battlefieldStatic});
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
        // KW-COST-FORMS: a permanent's own static may also grant a cost-bearing keyword (Equip:0, Crew:2, ...):
        // its shape is read and the keyword is shown on the card, the mechanic stays with the players.
        // An Effect's statics (Hunter's Ambush) read the prevention sentences too: effectPreventsDamage takes them
        // from the granted keywords of the affected permanent.
        const bool readable =
            isDamagePreventionSentence(keyword) ||
            battlefieldStatic &&
                (isGrantableParamKeyword(keyword, svars) || isChosenPlayerProtection(keyword) ||
                 isYourChosenNameProtection(ability, keyword) || isOwnChosenValueProtection(ability, keyword, svars) ||
                 isVariableWard(keyword, svars) || detail::grantedCostKeywordReadable(keyword, svars) ||
                 isDefinedManaValueProtection(ability, keyword));
        const bool shapeRefused =
            !readable &&
            ((!isFixedWard(keyword) && keyword.contains(QLatin1Char(':'))) || keyword.contains(QLatin1Char('.')) ||
             keyword.startsWith(QLatin1String("Protection")) || keyword.startsWith(QLatin1String("MustBe")));
        const QString manual = grantedKeywordManualFamily(keyword, svars, buffGrant);
        if (shapeRefused) {
            // A cost-bearing family the static grant does not read (Casualty:2, Offspring:2, ...) keeps the
            // keyword-grant shape reason when it is malformed; a known Pump-grantable shape reports its manual family.
            QStringList pumpBad;
            const bool knownPumpShape =
                !manual.isEmpty() && pumpKeywords(keyword, &pumpBad).contains(keyword) && pumpBad.isEmpty();
            if (knownPumpShape) {
                result.manualReasons.append(QStringLiteral("granted-kw-manual:") + manual);
            } else {
                result.unsupported.append(QStringLiteral("keyword:") + keyword);
            }
        } else if (!manual.isEmpty()) {
            // GRANTED-KW-MANUAL: the keyword is shown but its trigger/permission/cost is not run from the granted copy.
            result.manualReasons.append(QStringLiteral("granted-kw-manual:") + manual);
        }
        result.keywords.append(keyword);
    }
    result.unsupported.removeDuplicates();
    result.manualReasons.removeDuplicates();
    return result;
}

bool keywordRemovalMatches(const QString &lost, const QString &keyword)
{
    if (lost == keyword) {
        return true;
    }
    // `Protection:<quality>:<text>`: the text only describes the quality, so it doesn't decide the match.
    if (lost.startsWith(QLatin1String("Protection:")) && keyword.startsWith(QLatin1String("Protection:")) &&
        lost.count(QLatin1Char(':')) <= 2 &&
        lost.section(QLatin1Char(':'), 1, 1).trimmed() == keyword.section(QLatin1Char(':'), 1, 1).trimmed()) {
        return true;
    }
    // Forge names the family when the whole family goes: every `Protection from ...` / `Ward:...` form is a match.
    if (lost == QLatin1String("Protection")) {
        return keyword.startsWith(QLatin1String("Protection"));
    }
    if (lost == QLatin1String("Ward")) {
        return keyword.startsWith(QLatin1String("Ward"));
    }
    // `Reflect` names the keyword whatever its cost (`Reflect:0`): the token copy lacks the ability.
    if (lost == QLatin1String("Reflect")) {
        return keyword.startsWith(QLatin1String("Reflect:"));
    }
    // `AllSuffixKeywords$ walk` ("loses all landwalk abilities"): every keyword of the family ends with the suffix.
    // The family is dynamic (`Forestwalk`, `Landwalk:Forest`, `Landwalk:ChosenType`), so the suffix is matched
    // against the keyword the reader has, case-insensitively like Forge.
    if (lost.startsWith(QLatin1String("AllSuffixKeywords:"))) {
        const QString suffix = lost.mid(18).trimmed();
        // `Landwalk:Forest` is the landwalk family with a parameter: the base name carries the suffix.
        const QString base = keyword.section(QLatin1Char(':'), 0, 0);
        return !suffix.isEmpty() &&
               (keyword.endsWith(suffix, Qt::CaseInsensitive) || base.endsWith(suffix, Qt::CaseInsensitive));
    }
    return false;
}

KeywordRemoval KeywordRemoval::parse(const ScriptAbility &ability)
{
    KeywordRemoval result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        (!ability.has(QStringLiteral("RemoveKeyword")) && !ability.has(QStringLiteral("CantHaveKeyword")))) {
        return result;
    }
    result.present = true;
    static const QSet<QString> allowed = {"Affected", "AffectedDefined", "RemoveKeyword", "CantHaveKeyword",
                                          "AffectedZone", "EffectZone",
                                          // ANIM-SPEC-KEYS: the P/T reader judges these; the removal is still read.
                                          "AddPower", "AddToughness",
                                          // CONT-REMOVE-KEYWORD: AddKeyword$ is KeywordGrant's; a line grants a
                                          // keyword and removes another at once (Sky Tether).
                                          "AddKeyword"};
    for (const auto &param : ability.params) {
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first)) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
        }
    }
    // The removal reader works on battlefield permanents; the EffectZone$ is where the line is hosted (an emblem in
    // the command zone works from there), which the walk reads.
    if (ability.has(QStringLiteral("AffectedZone")) &&
        !AffectedZones::parse(ability).names(QStringLiteral("Battlefield"))) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:AffectedZone")));
    }
    if (!effectZonesWalked(ability)) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
    }
    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
        if (!result.affected.keywordsRead().isEmpty()) {
            result.unsupported.append(QStringLiteral("affected:keyword-selector"));
        }
    }
    for (const auto &[key, list] :
         {std::pair<QString, QStringList *>(QStringLiteral("RemoveKeyword"), &result.keywords),
          std::pair<QString, QStringList *>(QStringLiteral("CantHaveKeyword"), &result.cantHave)}) {
        for (const QString &raw : ability.param(key).split(QLatin1Char('&'))) {
            const QString keyword = raw.trimmed();
            if (keyword.isEmpty()) {
                continue;
            }
            // A parameterised keyword the keyword walk carries (Landwalk:Island, Protection from red) is removed
            // like the printed one; one it cannot read is named here.
            if (!isGrantableParamKeyword(keyword) &&
                (keyword.contains(QLatin1Char(':')) || keyword.contains(QLatin1Char('.')) ||
                 keyword.startsWith(QLatin1String("Protection")))) {
                result.unsupported.append(QStringLiteral("keyword:") + keyword);
            }
            list->append(keyword);
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

ZoneKeywordGrant ZoneKeywordGrant::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    ZoneKeywordGrant result;
    // `Graveyard,Stack`: a graveyard grant that also names the stack so the spell cast from the graveyard keeps the
    // keyword (Niv-Mizzet, Supreme). The server reads that spell as the graveyard card it came from
    // (grantedGraveyardKeywordsOf), so the pair is a graveyard grant.
    QString zoneWord = ability.param(QStringLiteral("AffectedZone")).trimmed();
    if (zoneWord.remove(QLatin1Char(' ')) == QLatin1String("Graveyard,Stack") ||
        zoneWord == QLatin1String("Stack,Graveyard")) {
        zoneWord = QStringLiteral("Graveyard");
    } else if (zoneWord == QLatin1String("Battlefield,Stack") || zoneWord == QLatin1String("Stack,Battlefield")) {
        // `Battlefield,Stack`: the battlefield half is KeywordGrant's (combatKeywordsOf); the spell half is read from
        // the stack (grantedStackKeywordsOf), so the pair is a stack grant (Shieldmage Elder's prevention sentence).
        zoneWord = QStringLiteral("Stack");
    }
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        (!ability.has(QStringLiteral("AddKeyword")) && !ability.has(QStringLiteral("AddHiddenKeyword"))) ||
        (zoneWord != QLatin1String("Hand") && zoneWord != QLatin1String("Stack") &&
         zoneWord != QLatin1String("Graveyard"))) {
        return result;
    }
    result.present = true;
    result.stack = zoneWord == QLatin1String("Stack");
    result.graveyard = zoneWord == QLatin1String("Graveyard");
    QSet<QString> allowed = {"Affected", "AddKeyword", "AffectedZone", "EffectZone"};
    if (result.graveyard) {
        // GRAVE-HIDDEN-KW: a graveyard static may add a hidden keyword (`Pardic Firecat`), read into the card facts.
        allowed.insert(QStringLiteral("AddHiddenKeyword"));
    }
    // A gate is read where the grant is collected. A graveyard grant's hidden keyword goes into the card facts
    // without that read, so a gated line that adds one stays refused.
    const bool gated = result.stack || (result.graveyard && !ability.has(QStringLiteral("AddHiddenKeyword")));
    for (const auto &param : ability.params) {
        // Secondary$ True only hides this line's text on a two-line card: it is not a rule.
        if (param.first == QLatin1String("Secondary") && param.second.trimmed() == QLatin1String("True")) {
            continue;
        }
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first) &&
            !(gated && StaticCondition::isGateKey(param.first, ability))) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
        }
    }
    if (result.stack || result.graveyard) {
        result.condition = StaticCondition::parse(ability);
        if (result.condition.conditional) {
            result.unsupported.append(result.condition.reasons);
            if (result.condition.isSupported()) {
                result.unsupported.append(result.condition.unmeasurable(svars));
            }
        }
    }
    // EffectZone$ hosts the line (an emblem in the command zone grants cycling to cards in hand, a spell's own
    // static works from the stack); AffectedZone$ above names the cards it changes.
    if (!effectZonesWalked(ability)) {
        result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:EffectZone")));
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
        const QString family = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
        if (result.stack) {
            // STACK readers: Convoke, Improvise and Delve are read by the cast payment; Affinity:<Valid> and Undaunted
            // by the cast cost; a plain Cascade and Storm are the spell's own cast triggers (STACK-CASCADE /
            // STACK-STORM); Lifelink and Deathtouch by the stack damage planner (which leaves a damaging spell to the
            // players); Blitz is left to the player with a notice at cast. Every other keyword used to be carried as
            // informational and silently did nothing: it is now refused with `zone-keyword:<family>`.
            bool affinity = false;
            const CostModifier mod = CostModifier::fromAffinityKeyword(keyword, &affinity);
            const bool read = keyword == QLatin1String("Convoke") || keyword == QLatin1String("Improvise") ||
                              keyword == QLatin1String("Delve") || keyword == QLatin1String("Lifelink") ||
                              keyword == QLatin1String("Deathtouch") || keyword == QLatin1String("Cascade") ||
                              keyword == QLatin1String("Storm") || keyword == QLatin1String("Undaunted") ||
                              family == QLatin1String("Blitz") || isDamagePreventionSentence(keyword) ||
                              (affinity && mod.isSupported());
            if (!read) {
                result.unsupported.append(QStringLiteral("zone-keyword:") + family);
            }
            continue;
        }
        if (result.graveyard) {
            // GRAVEYARD-KEYWORDS: the keywords the cast path runs from a granted graveyard keyword are kept;
            // `CardManaCost` is the card's own cost. The others used to pass as informational and did nothing.
            QString priced = keyword;
            priced.replace(QStringLiteral("CardManaCost"), QStringLiteral("1"));
            const AltCastSpec grave = AltCastSpec::parse(priced);
            const bool bare = !keyword.contains(QLatin1Char(':'));
            const bool read =
                (family == QLatin1String("Flashback") &&
                 (keyword.trimmed() == QLatin1String("Flashback") ||
                  (grave.kind == AltCastSpec::Flashback && grave.isSupported() && grave.cost.parts.isEmpty() &&
                   grave.cost.mana.xCount() == 0))) ||
                (family == QLatin1String("Unearth") && grave.kind == AltCastSpec::Unearth && grave.isSupported()) ||
                (family == QLatin1String("Escape") && grave.kind == AltCastSpec::Escape && grave.isSupported()) ||
                (family == QLatin1String("Harmonize") &&
                 (keyword.trimmed() == QLatin1String("Harmonize") ||
                  (grave.kind == AltCastSpec::Harmonize && grave.isSupported()))) ||
                (family == QLatin1String("Jump-start") && bare) || (family == QLatin1String("Retrace") && bare) ||
                (family == QLatin1String("Beam me up") &&
                 (keyword.trimmed() == QLatin1String("Beam me up") ||
                  (grave.kind == AltCastSpec::BeamMeUp && grave.isSupported())));
            if (!read) {
                result.unsupported.append(QStringLiteral("zone-keyword:") + family);
            }
            continue;
        }
        const AltCastSpec spec = AltCastSpec::parse(keyword);
        // Plain Cycling and TypeCycling are read when the card is cycled; Miracle when the card is drawn (KW-MIRACLE);
        // Foretell when the card is foretold (Dream Devourer grants a bare one: the cost is the affected card's mana
        // cost reduced by {2}, read by the foretell action).
        bool read = false;
        switch (spec.kind) {
            case AltCastSpec::Cycling:
            case AltCastSpec::TypeCycling:
                read = spec.isSupported();
                break;
            case AltCastSpec::Miracle:
                // The hand reader carries a granted Miracle even when its cost can't be read: it tells the drawer the
                // cost must be paid by hand (miracleKeywordInHand sets `unsure`) instead of dropping the keyword.
                read = true;
                break;
            case AltCastSpec::Foretell:
                read = keyword.section(QLatin1Char(':'), 1).trimmed().isEmpty() || spec.isSupported();
                break;
            default:
                break;
        }
        if (!read) {
            result.unsupported.append(QStringLiteral("zone-keyword:") + keyword.section(QLatin1Char(':'), 0, 0));
        }
    }
    // GRAVE-HIDDEN-KW: the hidden keyword is plain text (`CARDNAME count as Flame Burst.`), not an alt-cast keyword:
    // it is kept for the card-facts keyword list a `hasKeyword` selector reads, never parsed as a cast.
    for (const QString &raw : ability.param(QStringLiteral("AddHiddenKeyword")).split(QLatin1Char('&'))) {
        const QString hidden = raw.trimmed();
        if (result.graveyard && !hidden.isEmpty()) {
            result.hiddenKeywords.append(hidden);
        }
    }
    result.unsupported.removeDuplicates();
    return result;
}

} // namespace rules
