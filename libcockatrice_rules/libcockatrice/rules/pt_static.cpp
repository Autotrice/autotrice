// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "pt_static.h"

#include "board_overlay.h"
#include "combat_restriction.h"
#include "keyword_grant.h"
#include "lose_abilities.h"
#include "mana_ability.h"
#include "rules_primitives.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

/// An integer, a named SVar (`X`), inline `Count$...` text, or either negated (`-X`). Records why when it can't be
/// used.
bool parseAmount(const ScriptAbility &ability,
                 const QString &key,
                 const QMap<QString, QString> &svars,
                 PtAmount &amount,
                 QStringList &reasons,
                 bool allowAffected = false)
{
    if (!ability.has(key)) {
        return true; // absent means no change
    }
    QString text = ability.param(key).trimmed();
    bool ok = false;
    const int value = text.toInt(&ok);
    if (ok) {
        amount.constant = value;
        return true;
    }
    const bool negate = text.startsWith(QLatin1Char('-'));
    if (negate || text.startsWith(QLatin1Char('+'))) {
        text = text.mid(1).trimmed();
    }
    bool perAffected = false;
    if (text.startsWith(QLatin1String("Affected"))) {
        // Counted from each affected card, not the source. Only a static that changes P/T per card reads it, and only
        // for counts about that card (its counters, colours, mana value, mana symbols, attacks, keyword values, its
        // own types) or the permanents the static's controller sees (`Count$Valid`, with "You" meaning the static's
        // controller and "Other" excluding the affected card). In a `Count$Valid`, `Attached` is attached to *that*
        // card: it is read as `AttachedHere`, which the server marks on the board built for each affected card.
        QString body = svars.value(text);
        static const QStringList heads = {"Count$CardCounters.", "Count$CardNumAttacksThisTurn",
                                          "Count$CardNumColors", "Count$CardManaCost",
                                          "Count$ChromaSource.", "Count$TotalValue ",
                                          "Count$Valid ",        "Count$ValidSelf "};
        bool headOk = false;
        for (const QString &head : heads) {
            headOk = headOk || body.startsWith(head);
        }
        if (body.startsWith(QLatin1String("Count$Valid "))) {
            static const QRegularExpression attachedWord{QStringLiteral("(?<=[.+])Attached(?![A-Za-z])")};
            body.replace(attachedWord, QStringLiteral("AttachedHere"));
        }
        bool attached = QString(body).remove(QLatin1String("AttachedHere")).contains(QLatin1String("Attached"));
        for (auto it = svars.cbegin(); it != svars.cend() && !attached; ++it) {
            if (it.key() != text && body.contains(it.key()) && it.value().contains(QLatin1String("Attached"))) {
                attached = true;
            }
        }
        if (!allowAffected || !headOk || attached) {
            reasons.append(QStringLiteral("count:") + text);
            return false;
        }
        perAffected = true;
    }
    // A named SVar, or inline Count$ text (which Forge also allows where an amount is expected).
    QMap<QString, QString> read = svars;
    if (perAffected) {
        QString &body = read[text];
        if (body.startsWith(QLatin1String("Count$Valid "))) {
            static const QRegularExpression attachedWord{QStringLiteral("(?<=[.+])Attached(?![A-Za-z])")};
            body.replace(attachedWord, QStringLiteral("AttachedHere"));
        }
    }
    const CountExpr expr = CountExpr::parseAmount(text, read);
    if (!expr.isSupported()) {
        reasons.append(expr.unsupported);
        return false;
    }
    // A count over the cards of the controller's own library (`Count$ValidLibrary Creature.YouOwn`) is read by the
    // server, which lists that library for the static (server_pt_statics populateSourceBoard); only the number leaves.
    // A selector that looks at another player's library never parses (count_expr), and a board without the listing
    // reads the count as unknown, so the cards stay manual.
    amount.negate = negate;
    amount.expr = expr;
    amount.perAffected = perAffected;
    return true;
}

/// The zone words `AffectedZone$` may name, as Forge writes them.
const QStringList &knownZoneWords()
{
    static const QStringList known = {
        QStringLiteral("Battlefield"), QStringLiteral("Stack"), QStringLiteral("Graveyard"), QStringLiteral("Library"),
        QStringLiteral("Hand"),        QStringLiteral("Exile"), QStringLiteral("Command")};
    return known;
}

} // namespace

AffectedZones AffectedZones::parse(const ScriptAbility &ability)
{
    AffectedZones result;
    if (!ability.has(QStringLiteral("AffectedZone"))) {
        // CR 604.3: a characteristic-defining ability functions in every zone. A line that restricts where it is
        // hosted (`EffectZone$ Battlefield`) or excludes a zone still names only what it says.
        const bool cda = ability.param(QStringLiteral("CharacteristicDefining")).trimmed() == QLatin1String("True");
        const QString effectZone = ability.param(QStringLiteral("EffectZone")).trimmed();
        if (cda && (effectZone.isEmpty() || effectZone == QLatin1String("All"))) {
            if (!ability.has(QStringLiteral("ExcludeZone"))) {
                result.all = true;
                return result;
            }
            // `ExcludeZone$ Battlefield`: every zone but the ones named (Grist, the Hunger Tide). An unknown word is
            // kept as a zone so the line stays unsupported.
            QStringList excluded =
                splitTrimmed(ability.param(QStringLiteral("ExcludeZone")), QLatin1Char(','), Qt::KeepEmptyParts);
            for (const QString &known : knownZoneWords()) {
                const bool skip = std::any_of(excluded.cbegin(), excluded.cend(), [&](const QString &word) {
                    return word.compare(known, Qt::CaseInsensitive) == 0;
                });
                if (!skip) {
                    result.words.append(known);
                }
            }
            for (const QString &word : excluded) {
                const bool known =
                    std::any_of(knownZoneWords().cbegin(), knownZoneWords().cend(),
                                [&](const QString &k) { return word.compare(k, Qt::CaseInsensitive) == 0; });
                if (!known) {
                    result.words.append(word);
                }
            }
            return result;
        }
        result.words.append(QStringLiteral("Battlefield"));
        return result;
    }
    for (const QString &raw : ability.param(QStringLiteral("AffectedZone")).split(QLatin1Char(','))) {
        const QString part = raw.trimmed();
        if (part.compare(QLatin1String("All"), Qt::CaseInsensitive) == 0) {
            result.all = true;
            continue;
        }
        QString canonical = part;
        for (const QString &known : knownZoneWords()) {
            if (known.compare(part, Qt::CaseInsensitive) == 0) {
                canonical = known;
                break;
            }
        }
        result.words.append(canonical);
    }
    return result;
}

bool AffectedZones::isSupported() const
{
    for (const QString &word : words) {
        if (!knownZoneWords().contains(word)) {
            return false;
        }
    }
    return true;
}

bool AffectedZones::names(const QString &zoneWord) const
{
    if (all) {
        return true;
    }
    for (const QString &word : words) {
        if (word.compare(zoneWord, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool AffectedZones::battlefieldOnly() const
{
    return !all && words.size() == 1 && words.first() == QLatin1String("Battlefield");
}

QString AffectedZones::text() const
{
    if (all) {
        return words.isEmpty() ? QStringLiteral("All") : QStringLiteral("All,") + words.join(QLatin1Char(','));
    }
    return words.join(QLatin1Char(','));
}

PtStatic PtStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    PtStatic result;
    if (!ability.isValid() || ability.api != QLatin1String("Continuous")) {
        return result;
    }
    const QStringList ptKeys = {QStringLiteral("AddPower"), QStringLiteral("AddToughness"), QStringLiteral("SetPower"),
                                QStringLiteral("SetToughness")};
    bool touchesPt = false;
    for (const QString &key : ptKeys) {
        touchesPt = touchesPt || ability.has(key);
    }
    if (!touchesPt) {
        return result;
    }
    // A static that works only on cards in another zone does not change what is on the battlefield. `All` (or a list
    // naming Battlefield) does, so its battlefield half is read; P/T in the other zones is not applied.
    if (!AffectedZones::parse(ability).names(QStringLiteral("Battlefield"))) {
        return result;
    }

    result.kind = Unsupported;
    // A characteristic-defining static only ever defines its own card, whether or not the server can
    // evaluate it. Without an Affected$ any other static can't say which cards it changes, so assume all.
    result.defining = ability.param(QStringLiteral("CharacteristicDefining")).trimmed() == QLatin1String("True");
    // `AffectedDefined$ Self` alone means the same as `Affected$ Card.Self`; any other use is unsupported.
    // `Enchanted` / `Equipped` mean the card the source is attached to (see continuousAffectedSelector).
    const bool hasDefined = ability.has(QStringLiteral("AffectedDefined"));
    QStringList definedWhy;
    const QString definedSelector =
        hasDefined && !result.defining ? continuousAffectedSelector(ability, definedWhy) : QString();
    result.affected =
        ValidSelector::parse(result.defining                           ? QStringLiteral("Card.Self")
                             : hasDefined                              ? definedSelector
                             : ability.has(QStringLiteral("Affected")) ? ability.param(QStringLiteral("Affected"))
                                                                       : QStringLiteral("Card"),
                             {.allowAttackingRefs = true});
    // CanBlock*, AddType, Add{Ability,Trigger}: other readers. Gate keys are StaticCondition's.
    static const QSet<QString> additiveKeys = {
        "Affected", "AffectedDefined", "AddPower", "AddToughness", "AddKeyword", "AffectedZone", "AddType",
        "CanBlockAmount", "CanBlockAny", "Station", "AddAbility", "AddTrigger", "AddSVar", "EffectZone", "SetColor",
        // AddColor$ is the colour layer's; a line that changes P/T and colour applies both.
        "AddColor", "Goad", "Secondary", "TopCardOfLibraryIs"}; // SetColor$: ColorStatic's, Goad$: GoadStatic's
    static const QSet<QString> definingKeys = {"CharacteristicDefining", "EffectZone", "Affected",          "SetPower",
                                               "SetToughness",           "SetColor",   "TopCardOfLibraryIs"};
    // A non-defining SetPower$/SetToughness$ sets the base P/T of the cards it affects (layer 7b). It
    // can't also add (AddPower$ belongs to 7c, a later sublayer of the same line) and may be gated by `Station$ N`.
    const bool sets =
        !result.defining && (ability.has(QStringLiteral("SetPower")) || ability.has(QStringLiteral("SetToughness")));
    static const QSet<QString> setKeys = {
        "Affected", "AffectedDefined", "SetPower", "SetToughness", "AddKeyword", "AffectedZone", "AddType", "Station",
        "EffectZone", "AddAbility", "AddTrigger", "AddSVar", "SetColor", "Goad", "Secondary", "TopCardOfLibraryIs",
        // AddColor$ is the colour layer's, read beside a base P/T set ("is a blue 0/4 Wall").
        "AddColor",
        // A granted replacement rides beside base P/T: AbilityGrant judges it, the P/T half is still read.
        "AddReplacementEffect", "AddReplacementEffects"};
    if (sets && (ability.has(QStringLiteral("AddPower")) || ability.has(QStringLiteral("AddToughness")))) {
        return result;
    }
    const QSet<QString> &allowed = result.defining ? definingKeys : sets ? setKeys : additiveKeys;
    for (const auto &[key, value] : ability.params) {
        // AddStaticAbility$ is AbilityGrant's to judge (never on a defining static).
        const bool stationGrant = key == QLatin1String("AddStaticAbility") && !result.defining;
        // `Secondary$ True` is a text marker on any P/T static.
        const bool marker = key == QLatin1String("Secondary") && value.trimmed() == QLatin1String("True");
        // A defining static may also carry a `Condition$` gate, read the same as an additive one.
        const bool gate = StaticCondition::isGateKey(key, ability);
        // The Remove keys are TypeGrant's; a line it refuses changes no P/T either.
        const bool typeRemoval =
            TypeRemoval::isKey(key) && !result.defining && TypeGrant::parse(ability, svars).supported();
        // AddAllCreatureTypes$ (layer 4) is TypeGrant's too; the P/T half still applies.
        const bool allCreatureTypes = key == QLatin1String("AddAllCreatureTypes") && !result.defining &&
                                      TypeGrant::parse(ability, svars).supported();
        // RemoveAllAbilities$ True shares a line with P/T when LoseAbilitiesStatic supports it.
        const bool loseAbilities = key == QLatin1String("RemoveAllAbilities") && !result.defining &&
                                   LoseAbilitiesStatic::parse(ability, svars).supported();
        // A combat hidden keyword beside additive P/T ("gets +3/+0 and can only attack alone") is
        // CombatRestriction's to read; any other hidden keyword text keeps the line manual.
        const bool combatKeyword =
            key == QLatin1String("AddHiddenKeyword") && !result.defining && !sets &&
            CombatRestriction::fromHiddenKeyword(value, ValidSelector()).kind != CombatRestriction::None;
        // A defining static may share its line with another layer's keys (a type, keyword or ability
        // grant): those readers judge their own keys, and the P/T half is still read here.
        const bool otherLayer =
            result.defining &&
            (key == QLatin1String("AddKeyword") || key == QLatin1String("AddType") ||
             key == QLatin1String("AddAbility") || key == QLatin1String("AddTrigger") ||
             key == QLatin1String("AddSVar") || key == QLatin1String("AddStaticAbility") ||
             key == QLatin1String("AddReplacementEffect") || key == QLatin1String("AddReplacementEffects") ||
             key == QLatin1String("AddColor") || key == QLatin1String("RemoveCardTypes") ||
             key == QLatin1String("RemoveCreatureTypes") || key == QLatin1String("RemoveArtifactTypes") ||
             key == QLatin1String("RemoveType") || key == QLatin1String("RemoveLandTypes"));
        if (!isIgnoredParam(key) && !allowed.contains(key) && !gate && !stationGrant && !typeRemoval &&
            !allCreatureTypes && !loseAbilities && !combatKeyword && !otherLayer && !marker &&
            !(key == QLatin1String("SetName") && NameStatic::parse(ability).supported)) {
            return result;
        }
    }
    // "as long as the top card of your library is a creature card" (Mul Daya Channelers). The server
    // matches the selector against the controller's live top card.
    if (ability.has(QStringLiteral("TopCardOfLibraryIs"))) {
        result.hasTopCard = true;
        result.topCard = ValidSelector::parse(ability.param(QStringLiteral("TopCardOfLibraryIs")).trimmed());
        if (!result.topCard.unsupported.isEmpty()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:TopCardOfLibraryIs")));
            return result;
        }
    }
    if (result.defining) {
        const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("All")).trimmed();
        if ((zone != QLatin1String("All") && zone != QLatin1String("Battlefield")) ||
            (ability.has(QStringLiteral("Affected")) &&
             ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.Self"))) {
            return result;
        }
        // `Condition$ PlayerTurn | SetPower$ X ... ` and a second line with `Condition$
        // NotPlayerTurn` are how Forge writes "X/X during your turn, 2/2 otherwise"; the server reads each
        // line's gate the same way as an additive static's.
        result.condition = StaticCondition::parse(ability);
        if (result.condition.conditional) {
            result.reasons.append(result.condition.reasons);
            if (!result.condition.isSupported()) {
                return result;
            }
            const QStringList unmeasurable = result.condition.unmeasurable(svars);
            if (!unmeasurable.isEmpty()) {
                result.reasons.append(unmeasurable);
                return result;
            }
        }
        result.setsPower = ability.has(QStringLiteral("SetPower"));
        result.setsToughness = ability.has(QStringLiteral("SetToughness"));
        if (!parseAmount(ability, QStringLiteral("SetPower"), svars, result.power, result.reasons, true) ||
            !parseAmount(ability, QStringLiteral("SetToughness"), svars, result.toughness, result.reasons, true)) {
            return result;
        }
        result.kind = Cda;
        return result;
    }
    if ((hasDefined && !definedWhy.isEmpty()) || (!hasDefined && !ability.has(QStringLiteral("Affected")))) {
        return result;
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.reasons.append(result.condition.reasons);
        if (!result.condition.isSupported()) {
            return result;
        }
        const QStringList unmeasurable = result.condition.unmeasurable(svars);
        if (!unmeasurable.isEmpty()) {
            result.reasons.append(unmeasurable);
            return result;
        }
    }
    // EffectZone$ Battlefield is the default zone; Command is where a vanguard, plane or commander static
    // applies from (the server hosts those, see recomputePtStatics). Any other zone is not evaluated here.
    if (ability.has(QStringLiteral("EffectZone"))) {
        const QString zone = ability.param(QStringLiteral("EffectZone")).trimmed();
        if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
            return result;
        }
    }
    if (sets) {
        result.setsPower = ability.has(QStringLiteral("SetPower"));
        result.setsToughness = ability.has(QStringLiteral("SetToughness"));
        // `SetPower$ AffectedX` (Opalescence, March of the Machines) is read per affected card.
        if (!result.affected.isSupported() ||
            !parseAmount(ability, QStringLiteral("SetPower"), svars, result.power, result.reasons, true) ||
            !parseAmount(ability, QStringLiteral("SetToughness"), svars, result.toughness, result.reasons, true)) {
            return result;
        }
        result.kind = Set;
        return result;
    }
    if (!result.affected.isSupported() ||
        !parseAmount(ability, QStringLiteral("AddPower"), svars, result.power, result.reasons, true) ||
        !parseAmount(ability, QStringLiteral("AddToughness"), svars, result.toughness, result.reasons, true)) {
        return result;
    }
    result.kind = Additive;
    return result;
}

ColorStatic ColorStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    ColorStatic result;
    if (!ability.isValid() || ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("SetColor"))) {
        return result;
    }
    // A static that works only on cards in another zone does not change what is on the battlefield. `All` (or a list
    // naming Battlefield) does, so its battlefield half is read; the server also applies it in the other zones.
    result.present = true;
    result.zones = AffectedZones::parse(ability);
    if (!result.zones.isSupported() || !result.zones.names(QStringLiteral("Battlefield"))) {
        result.unsupported.append(QStringLiteral("zone:Continuous.AffectedZone.") + result.zones.text());
        return result;
    }
    const QString text = ability.param(QStringLiteral("SetColor")).trimmed();
    if (text == QLatin1String("All")) {
        result.all = true;
    } else if (text == QLatin1String("ChosenColor")) {
        result.chosen = true;
    } else if (text != QLatin1String("Colorless")) {
        for (const QString &part : text.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            const QString name = part.trimmed();
            if (!isWubrgName(name)) {
                result.unsupported.append(QStringLiteral("color:") + name);
            } else if (!result.colors.contains(name)) {
                result.colors.append(name);
            }
        }
        if (result.colors.isEmpty() && result.unsupported.isEmpty()) {
            result.unsupported.append(QStringLiteral("color:"));
        }
    }
    result.defining = ability.param(QStringLiteral("CharacteristicDefining")).trimmed() == QLatin1String("True");
    if (result.defining) {
        const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("All")).trimmed();
        result.cdaBattlefieldOnly = (zone == QLatin1String("Battlefield"));
        if (zone != QLatin1String("All") && zone != QLatin1String("Battlefield")) {
            result.unsupported.append(QStringLiteral("cda:param.EffectZone"));
        }
        if (ability.has(QStringLiteral("AffectedDefined"))) {
            result.unsupported.append(QStringLiteral("cda:param.AffectedDefined"));
        } else if (ability.has(QStringLiteral("Affected")) &&
                   ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.Self")) {
            result.unsupported.append(QStringLiteral("cda:param.Affected"));
        }
        result.affected = ValidSelector::parse(QStringLiteral("Card.Self"));
    } else {
        // The server's colour walk (applyColorStatics) hosts a non-defining colour static from the battlefield
        // and from the effects in the command zone only. `All` still applies while its card is on the battlefield, and
        // `Command` on an effect's line; as a printed line either would do nothing from the zones it names.
        const QString hostZone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
        if (hostZone != QLatin1String("Battlefield")) {
            const QString reason = QStringLiteral("zone:Continuous.EffectZone.") + hostZone;
            // `EffectZone$ All` on a line that changes only its own card (CR 113.6b: it works in all zones,
            // Fallaji Wayfarer). The server reads it on the battlefield through the colour walk and from every other
            // zone, and the stack, as the card's own colour (selfAllZones), like a defining one.
            const bool selfAllZones = hostZone == QLatin1String("All") && result.zones.battlefieldOnly() &&
                                      !ability.has(QStringLiteral("AffectedDefined")) &&
                                      ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("Card.Self");
            result.selfAllZones = selfAllZones;
            if (selfAllZones) {
                // hosted by the server from every zone
            } else if (hostZone == QLatin1String("All") || hostZone == QLatin1String("Command")) {
                result.hostZoneReason = reason;
            } else {
                result.unsupported.append(reason);
            }
        }
        QStringList why;
        const bool hasDefined = ability.has(QStringLiteral("AffectedDefined"));
        if (hasDefined) {
            result.affected = ValidSelector::parse(continuousAffectedSelector(ability, why));
        } else if (ability.has(QStringLiteral("Affected"))) {
            result.affected = ValidSelector::parse(ability.param(QStringLiteral("Affected")));
        } else {
            why.append(QStringLiteral("static:Continuous.no-Affected"));
        }
        result.unsupported.append(why);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        if (!result.condition.isSupported()) {
            result.unsupported.append(result.condition.reasons);
        } else {
            result.unsupported.append(result.condition.unmeasurable(svars));
        }
    }
    return result;
}

AddColorStatic AddColorStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    AddColorStatic result;
    if (!ability.isValid() || ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("AddColor"))) {
        return result;
    }
    // Layer 5 is applied on its own: the other keys of the line are read by their own readers (P/T, types, keywords,
    // grants), so a line that changes several layers still adds its colour. Only a defining colour (layer 5a) or a
    // second SetColor$ (taken by the branch above) is not this reader's.
    static const QSet<QString> forbidden = {QStringLiteral("SetColor"), QStringLiteral("CharacteristicDefining")};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (forbidden.contains(key)) {
            return result;
        }
    }
    result.present = true;
    result.zones = AffectedZones::parse(ability);
    if (!result.zones.isSupported() || !result.zones.names(QStringLiteral("Battlefield"))) {
        return result; // the battlefield reader, and the cross-zone one reads All on the card's facts
    }
    if (!effectZoneNames(ability, QStringLiteral("Battlefield"))) {
        return result;
    }
    const QStringList &known = wubrgNames();
    const QString text = ability.param(QStringLiteral("AddColor")).trimmed();
    if (text == QLatin1String("All")) {
        result.all = true;
    } else if (text == QLatin1String("ChosenColor")) {
        result.chosen = true;
    } else {
        for (const QString &name : splitTrimmed(text, QLatin1Char('&'))) {
            if (!known.contains(name)) {
                return result;
            }
            if (!result.colors.contains(name)) {
                result.colors.append(name);
            }
        }
        if (result.colors.isEmpty()) {
            return result;
        }
    }
    QStringList why;
    if (ability.has(QStringLiteral("AffectedDefined"))) {
        result.affected = ValidSelector::parse(continuousAffectedSelector(ability, why));
    } else if (ability.has(QStringLiteral("Affected"))) {
        result.affected = ValidSelector::parse(ability.param(QStringLiteral("Affected")));
    } else {
        return result;
    }
    if (!why.isEmpty() || !result.affected.isSupported()) {
        return result;
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional && !result.condition.measurable(svars)) {
        return result;
    }
    result.supported = true;
    return result;
}

std::optional<int> PtAmount::evaluate(const BoardOverlay &board) const
{
    if (!expr) {
        return constant;
    }
    const std::optional<int> value = expr->evaluate(board);
    return value ? std::optional<int>(negate ? -*value : *value) : std::nullopt;
}

} // namespace rules
