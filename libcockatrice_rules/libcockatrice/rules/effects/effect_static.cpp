// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Effect with static abilities until end of turn: the support side. The resolve side is
// game/effects/effect_static_handler.cpp in the network library. The static is read by the same three computes
// that read a permanent's `S:` lines (P/T, granted keywords, combat restrictions), so only a static one of them
// can evaluate is supported (one or several per link), as are triggers and, FX-REPL, global graveyard-redirect
// replacement lines and damage prevention lines (which may name the remembered cards); everything else (other
// replacement events, other durations, statics that
// act outside combat and P/T) stays manual with a reason.

#include "effect_static.h"

#include "../ability_facts.h"
#include "../ability_grant.h"
#include "../alt_cast_spec.h"
#include "../attack_restrict.h"
#include "../block_restrict.h"
#include "../cant_action_static.h"
#include "../cant_prevent_static.h"
#include "../cant_regenerate.h"
#include "../cant_target.h"
#include "../cast_restriction.h"
#include "../chain_reads.h"
#include "../check_context.h"
#include "../combat_restriction.h"
#include "../control_static.h"
#include "../cost_modifier.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../goad_static.h"
#include "../hand_size_static.h"
#include "../keyword_grant.h"
#include "../land_play_static.h"
#include "../life_static.h"
#include "../link_condition.h"
#include "../lose_abilities.h"
#include "../mana_ability.h"
#include "../mana_convert_spec.h"
#include "../memory_spec.h"
#include "../panharmonicon_static.h"
#include "../play_permission_static.h"
#include "../player_spec.h"
#include "../pt_static.h"
#include "../refusal_reason.h"
#include "../replacement_spec.h"
#include "../rules_primitives.h"
#include "../scoped_value.h"
#include "../script_support.h"
#include "../target_spec.h"
#include "../token_effect.h"
#include "../untap_other_static.h"
#include "../valid_selector.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <utility>

namespace rules
{

namespace
{

bool endOfTurnDuration(const QString &value)
{
    const QString duration = value.trimmed();
    return duration.isEmpty() || duration == QLatin1String("EOT") || duration == QLatin1String("EndOfTurn") ||
           duration == QLatin1String("End of Turn") || duration == QLatin1String("UntilEndOfTurn");
}

/// The player-valued `RememberObjects$` forms an Effect carries: the ones the resolve side can name from the
/// effect's own context (definedresolver reads each).
bool effectRememberPlayerForm(const QString &form)
{
    switch (PlayerSpec::parse(form).kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::TargetedController:
        case PlayerSpec::Kind::IsRemembered:
        case PlayerSpec::Kind::ChosenPlayer:
        // FX-S4-PARTS: the chain's targeted player (a `TargetedPlayer` part), and the offered trigger's activator.
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TriggeredActivator:
        // The player an attack trigger names as attacked (`TriggeredDefendingPlayer`): the resolver reads it from the
        // offer.
        case PlayerSpec::Kind::TriggeredDefendingPlayer:
        // The player a DamageDone trigger's damage went to (Stigma Lasher): the resolver reads it from the offer.
        case PlayerSpec::Kind::TriggeredTarget:
        // The targeted card's owner (Reflector Mage) and "the target or its controller" (Flames of the Blood Hand): the
        // resolver names both from the chain's target (definedresolver::resolvePlayers).
        case PlayerSpec::Kind::TargetedOwner:
        case PlayerSpec::Kind::TargetedOrController:
            return true;
        default:
            return false;
    }
}

/// Whether a selector in @p line reads the number an Effect stamped with `SetChosenNumber$`: `Creature.cmcEQChosen`, or
/// `Creature.powerLEX` with `X:Count$ChosenNumber`. Such a static has a reader the server runs once it binds the
/// number.
bool selectorReadsChosenNumber(const ScriptAbility &line, const QMap<QString, QString> &svars)
{
    for (const auto &[key, value] : line.params) {
        if (key.endsWith(QLatin1String("Description")) || key.startsWith(QLatin1String("AI"))) {
            continue;
        }
        if (ValidSelector::parseWithSVars(value, &svars).readsChosenNumber(svars)) {
            return true;
        }
    }
    return false;
}

/// Whether @p line reads the number an Effect stamped with `SetChosenNumber$`: the word `Chosen` / `ChosenNumber`
/// itself, a selector testing X against it (`cmcEQChosen`), or a helper SVar it names (`Amount$ Num`,
/// `Num:Count$ChosenNumber`) followed transitively. Description text and AI hints are skipped: they talk about the
/// number without reading it.
bool readsChosenNumber(const ScriptAbility &line, const QMap<QString, QString> &svars)
{
    if (selectorReadsChosenNumber(line, svars)) {
        return true;
    }
    static const QRegularExpression word(QStringLiteral("[A-Za-z0-9_]+"));
    static const QRegularExpression chosen(QStringLiteral("(^|[^A-Za-z0-9_])Chosen(Number)?([^A-Za-z0-9_]|$)"));
    QStringList queue;
    for (const auto &[key, value] : line.params) {
        if (!key.endsWith(QLatin1String("Description")) && !key.startsWith(QLatin1String("AI"))) {
            queue.append(value);
        }
    }
    QSet<QString> seen;
    while (!queue.isEmpty()) {
        const QString text = queue.takeFirst();
        if (chosen.match(text).hasMatch()) {
            return true;
        }
        auto it = word.globalMatch(text);
        while (it.hasNext()) {
            const QString token = it.next().captured(0);
            if (seen.contains(token) || !svars.contains(token)) {
                continue;
            }
            seen.insert(token);
            queue.append(svars.value(token));
        }
    }
    return false;
}

/// The text an Effect link's own lines read: the SVars it names, and what their Execute / ReplaceWith / SubAbility
/// name, so an object named inside a helper SVar (`Defined$ EffectSource` in a replacement body) is found too.
QString effectLinesText(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    QStringList texts;
    QStringList queue;
    for (const char *key : {"StaticAbilities", "Triggers", "ReplacementEffects"}) {
        for (const QString &name : link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            queue.append(name.trimmed());
        }
    }
    QSet<QString> seen;
    while (!queue.isEmpty()) {
        const QString name = queue.takeFirst();
        if (name.isEmpty() || seen.contains(name) || !svars.contains(name)) {
            continue;
        }
        seen.insert(name);
        const QString text = svars.value(name);
        texts.append(text);
        const ScriptAbility line = ScriptAbility::parse(text);
        for (const char *key : {"Execute", "ReplaceWith", "SubAbility"}) {
            for (const QString &next :
                 line.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                queue.append(next.trimmed());
            }
        }
    }
    return texts.join(QLatin1Char('\n'));
}

} // namespace

namespace
{

bool isDelayedLine(const ScriptAbility &line)
{
    return line.isValid() && line.kind != QLatin1String("Mode") && line.api == QLatin1String("DelayedTrigger");
}

/// Keys of a DelayedTrigger ability that are not part of the trigger it creates.
bool delayedOnlyKey(const QString &key)
{
    static const QSet<QString> keys = {"Mode",
                                       "ThisTurn",
                                       "NextTurn",
                                       "RememberObjects",
                                       "ConditionDefined",
                                       "ConditionPresent",
                                       "ConditionCompare",
                                       "ConditionZone",
                                       "ConditionCheckSVar",
                                       "ConditionSVarCompare",
                                       "Cost",
                                       "SubAbility",
                                       "SpellDescription",
                                       "StackDescription",
                                       "AILogic",
                                       "Planeswalker",
                                       "Ultimate",
                                       "TgtPrompt"};
    return keys.contains(key);
}

} // namespace

ScriptAbility effectStaticLine(const QString &svarValue)
{
    ScriptAbility line = ScriptAbility::parse(svarValue);
    // I5a: `RememberedPlayerCtrl` is Forge's spelling of "controlled by the player this effect remembered", which the
    // selector reads as `ControlledBy Remembered` (the same facts, set while the effect's own static is judged).
    static const QRegularExpression rememberedPlayerCtrl(QStringLiteral("\\bRememberedPlayerCtrl\\b"));
    for (auto &[key, value] : line.params) {
        if (key == QLatin1String("Affected") || key.startsWith(QLatin1String("Valid"))) {
            value.replace(rememberedPlayerCtrl, QStringLiteral("ControlledBy Remembered"));
        }
    }
    // Only combat statics: `EffectSource` is the card that made the effect, which the combat computes already call
    // `Self` (they judge an effect static with that card as its source).
    static const QRegularExpression effectSource(QStringLiteral("\\bEffectSource\\b"));
    ScriptAbility renamed = line;
    for (auto &[key, value] : renamed.params) {
        if (key == QLatin1String("Affected") || key.startsWith(QLatin1String("Valid"))) {
            value.replace(effectSource, QStringLiteral("Self"));
        }
    }
    if (line.has(QStringLiteral("MayPlay"))) {
        // `EffectZone$ Command` spells out where an effect's own permission applies from: there is nothing to check.
        line.params.removeIf([](const auto &pair) {
            return pair.first == QLatin1String("EffectZone") && pair.second.trimmed() == QLatin1String("Command");
        });
    }
    return CombatRestriction::parse(renamed).kind != CombatRestriction::None ? renamed : line;
}

bool effectStackKeywordGrantSupported(const ZoneKeywordGrant &grant)
{
    // Only a stack keyword the server actually reads (Convoke, Improvise, Delve, Affinity, Undaunted, Cascade, Storm,
    // Lifelink, Deathtouch, Blitz's notice) is accepted here. A keyword the stack readers don't run used to be carried
    // anyway and silently did nothing; ZoneKeywordGrant now names it `zone-keyword:<family>` and the effect is refused.
    return grant.present && grant.stack && !grant.keywords.isEmpty() && grant.unsupported.isEmpty();
}

namespace
{

/// Whether the gate of a stored play permission can be measured later without knowing the effect's source, its
/// remembered cards or its target: only counts of the table and of this turn's events.
bool gateReadsTableOnly(const ScriptAbility &ability,
                        const StaticCondition &condition,
                        const QMap<QString, QString> &svars,
                        bool allowEffectSource = false)
{
    if (condition.presentSelfOnly || !condition.measurable(svars)) {
        return false;
    }
    static const QRegularExpression needsMore(
        QStringLiteral("Self|Remembered|Imprinted|Chosen|Target|Triggered|CardCounters|EffectSource|\\bCount\\$Card"));
    // CantPhaseIn/Out: canPhase runs with the effect's source card, so `EffectSource` can be read there.
    static const QRegularExpression needsMoreWithSource(
        QStringLiteral("Self|Remembered|Imprinted|Chosen|Target|Triggered|CardCounters|\\bCount\\$Card"));
    const QRegularExpression &refused = allowEffectSource ? needsMoreWithSource : needsMore;
    static const QSet<QString> keys = {"CheckSVar",         "SVarCompare", "CheckSecondSVar",
                                       "SecondSVarCompare", "IsPresent",   "PresentCompare"};
    for (const auto &[key, value] : ability.params) {
        if (!keys.contains(key)) {
            continue;
        }
        QString text = value.trimmed();
        for (int hop = 0; hop < 4; ++hop) {
            if (text.contains(refused)) {
                return false;
            }
            // `GE3`, `GEY`, `X`: follow the SVar the value names, with or without a comparison before it.
            const QString name = svars.contains(text) ? text : text.mid(2);
            if (!svars.contains(name)) {
                break;
            }
            text = svars.value(name);
        }
    }
    return true;
}

} // namespace

namespace
{

/// Drops the `IsRemembered` and/or `IsImprinted` properties from @p value when every alternative (a card, or a
/// `Player` / `Opponent`) has the same ones (at least one); sets @p remembered / @p imprinted to which they were.
/// False (value untouched) otherwise. S5b: player alternatives are dropped too, so a line can remember a player.
bool stripHeldSets(QString &value, bool &remembered, bool &imprinted)
{
    QStringList kept;
    bool first = true;
    bool rem = false;
    bool imp = false;
    for (const QString &raw : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString alt = raw.trimmed();
        const int dot = alt.indexOf(QLatin1Char('.'));
        const QString type = alt.left(dot);
        if (dot <= 0) {
            return false;
        }
        QStringList props = alt.mid(dot + 1).split(QLatin1Char('+'));
        const bool hasRem = props.removeAll(QStringLiteral("IsRemembered")) > 0;
        const bool hasImp = props.removeAll(QStringLiteral("IsImprinted")) > 0;
        if ((!hasRem && !hasImp) || (!first && (hasRem != rem || hasImp != imp))) {
            return false;
        }
        first = false;
        rem = hasRem;
        imp = hasImp;
        kept.append(props.isEmpty() ? type : type + QLatin1Char('.') + props.join(QLatin1Char('+')));
    }
    if (kept.isEmpty()) {
        return false;
    }
    value = kept.join(QLatin1Char(','));
    remembered = rem;
    imprinted = imp;
    return true;
}

/// t8-459: drops @p prop from a one-alternative selector @p value. False (value untouched) when it isn't there.
bool stripProperty(QString &value, const QString &prop)
{
    const int dot = value.indexOf(QLatin1Char('.'));
    if (dot <= 0 || value.contains(QLatin1Char(','))) {
        return false;
    }
    QStringList props = value.mid(dot + 1).split(QLatin1Char('+'));
    if (props.removeAll(prop) == 0) {
        return false;
    }
    value = props.isEmpty() ? value.left(dot) : value.left(dot + 1) + props.join(QLatin1Char('+'));
    return true;
}

/// EFFECT-REMEMBERED: whether @p value reads the remembered set only as the `IsRemembered` card property.
bool onlyIsRemembered(const QString &value, const QString &word = QStringLiteral("Remembered"))
{
    const QString prop = QStringLiteral("Is") + word;
    return value.contains(prop) && !QString(value).remove(prop).contains(word);
}

/// T7-025: whether @p value names @p word only to leave it out (`Creature.!IsRemembered`): the set is judged so the
/// subject can be excluded, not so it can be picked.
bool excludesOnly(const QString &value, const QString &word)
{
    const QString prop = QStringLiteral("Is") + word;
    if (!value.contains(QLatin1Char('!') + prop)) {
        return false;
    }
    QString rest = value;
    rest.remove(QLatin1Char('!') + prop);
    return !rest.contains(prop);
}

/// Whether every param of @p trigger that names @p word is an exclusion (and at least one names it).
bool onlyExcludes(const ScriptAbility &trigger, const QString &word)
{
    bool named = false;
    for (const auto &pair : trigger.params) {
        if (pair.first == QLatin1String("TriggerDescription") || !pair.second.contains(word)) {
            continue;
        }
        named = true;
        if (!excludesOnly(pair.second, word)) {
            return false;
        }
    }
    return named;
}

/// FX-S4-PARTS: whether the `Execute$` chain of @p trigger reads the remembered set as a player
/// (`Defined$ Player.IsRemembered`, `ValidPlayer$ ...IsRemembered`), which a remembered player serves.
bool chainReadsRememberedPlayer(const ScriptAbility &trigger, const QMap<QString, QString> &svars)
{
    QStringList pending{trigger.param(QStringLiteral("Execute")).trimmed()};
    QSet<QString> seen;
    while (!pending.isEmpty()) {
        const QString name = pending.takeLast();
        if (seen.contains(name) || !svars.contains(name)) {
            continue;
        }
        seen.insert(name);
        const QString value = svars.value(name);
        if (value.contains(QLatin1String("Player.IsRemembered")) || value.contains(QLatin1String("RememberedPlayer"))) {
            return true;
        }
        for (const auto &pair : ScriptAbility::parse(value).params) {
            for (const QString &next : pair.second.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                pending.append(next.trimmed());
            }
        }
    }
    return false;
}

/// Whether a `DB$ Phases` step of the `Execute$` chain of @p trigger says `Tapped$ True` (what phases in does so
/// tapped).
bool chainPhasesInTapped(const ScriptAbility &trigger, const QMap<QString, QString> &svars)
{
    QStringList pending{trigger.param(QStringLiteral("Execute")).trimmed()};
    QSet<QString> seen;
    while (!pending.isEmpty()) {
        const QString name = pending.takeLast();
        if (seen.contains(name) || !svars.contains(name)) {
            continue;
        }
        seen.insert(name);
        const ScriptAbility step = ScriptAbility::parse(svars.value(name));
        if (step.api == QLatin1String("Phases") &&
            step.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True")) {
            return true;
        }
        const QString next = step.param(QStringLiteral("SubAbility")).trimmed();
        if (!next.isEmpty()) {
            pending.append(next);
        }
    }
    return false;
}

/// Whether anything the `Execute$` chain of @p trigger names mentions the remembered set.
bool chainMentionsRemembered(const ScriptAbility &trigger,
                             const QMap<QString, QString> &svars,
                             const QString &word = QStringLiteral("Remembered"))
{
    QStringList pending{trigger.param(QStringLiteral("Execute")).trimmed()};
    QSet<QString> seen;
    while (!pending.isEmpty()) {
        const QString name = pending.takeLast();
        if (seen.contains(name) || !svars.contains(name)) {
            continue;
        }
        seen.insert(name);
        const QString value = svars.value(name);
        if (value.contains(word)) {
            return true;
        }
        for (const auto &pair : ScriptAbility::parse(value).params) {
            for (const QString &next : pair.second.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                pending.append(next.trimmed()); // SubAbility$, Choices$ and amount SVars alike
            }
        }
    }
    return false;
}

/// EFFECT-REMEMBERED: the modes whose trigger line judges the event's card (or, for Phase, its player) against the
/// remembered set, so the server can mark it as remembered. F3-10: SpellCast (the cast spell), LandPlayed (the land),
/// the DamageDone family (`ValidSource$` / `ValidTarget$`) and Phase (`ValidPlayer$`, a remembered player).
/// T7-025: AttackerBlockedByCreature judges the attacker, ChangesController the permanent whose controller changed.
bool marksRememberedSubject(const QString &mode)
{
    static const QSet<QString> modes = {"Attacks",
                                        "AttackerBlocked",
                                        "AttackerBlockedByCreature",
                                        "AttackerUnblocked",
                                        "Blocks",
                                        "ChangesController",
                                        "ChangesZone",
                                        "SpellCast",
                                        "LandPlayed",
                                        "DamageDone",
                                        "DamageDoneOnce",
                                        "DamageDealtOnce",
                                        "Phase"};
    return modes.contains(mode);
}

/// The params of a @p mode trigger line that may name the remembered set.
QStringList rememberedKeys(const QString &mode)
{
    if (mode.startsWith(QLatin1String("Damage"))) {
        return {QStringLiteral("ValidSource"), QStringLiteral("ValidTarget")};
    }
    return {mode == QLatin1String("Phase") ? QStringLiteral("ValidPlayer") : QStringLiteral("ValidCard")};
}

} // namespace

namespace
{
/// t8-958: whether @p svarName is `DB$ Bookkeeping | ImprintCards$ ReplacedCard` and nothing else.
bool isImprintReplacedBody(const QString &svarValue)
{
    const ScriptAbility body = ScriptAbility::parse(svarValue);
    return body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("Bookkeeping") &&
           body.params.size() == 1 &&
           body.param(QStringLiteral("ImprintCards")).trimmed() == QLatin1String("ReplacedCard");
}
} // namespace

namespace
{
/// RX2: whether @p svarName is `DB$ GainLife | Defined$ You | LifeAmount$ X [| SubAbility$ <self-exile tail>]` with X
/// the prevented damage (`ReplaceCount$DamageAmount`): "you gain life equal to the damage prevented this way".
/// t8-487: the tail is optional (Chant of Vitu-Ghazi's shield lasts the turn); @p retires says whether it is there.
bool isGainLifeBody(const QString &svarName, const QMap<QString, QString> &svars, bool &retires)
{
    retires = false;
    const ScriptAbility body = ScriptAbility::parse(svars.value(svarName.trimmed()));
    if (!body.isValid() || body.kind != QLatin1String("DB") || body.api != QLatin1String("GainLife") ||
        body.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You") ||
        svars.value(body.param(QStringLiteral("LifeAmount")).trimmed()).trimmed() !=
            QLatin1String("ReplaceCount$DamageAmount")) {
        return false;
    }
    const QString tail = body.param(QStringLiteral("SubAbility")).trimmed();
    if (tail.isEmpty()) {
        return body.params.size() == 2;
    }
    retires = detail::isSelfExileTail(svars.value(tail));
    return retires && body.params.size() == 3;
}
} // namespace

ValidSelector counterShieldSelector(const ScriptAbility &line)
{
    const CardFace scratch;
    const ReplacementSpec spec = ReplacementSpec::parse(scratch, line);
    if (spec.kind != ReplacementSpec::GrantedCantBeCountered) {
        return {};
    }
    return spec.counterGrant.spells.isEmpty() ? ValidSelector::parse(QStringLiteral("Card"))
                                              : spec.counterGrant.spells.first();
}

/// The remembered pair `Card.IsRemembered,Player.IsRemembered`: the one card or player the Effect remembered.
static bool namesRememberedCardOrPlayer(const QString &validTarget)
{
    QStringList parts = validTarget.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts);
    parts.sort();
    return parts == QStringList{QStringLiteral("Card.IsRemembered"), QStringLiteral("Player.IsRemembered")};
}

EffectReplacementLine effectReplacementLine(const QString &svarValue, const QMap<QString, QString> &svars)
{
    EffectReplacementLine out;
    out.line = ScriptAbility::parse(svarValue);
    // RX2: "prevent that damage. You gain life equal to the damage prevented this way"; the self-exile tail is
    // optional (t8-487: without it the shield lasts the turn, as Chant of Vitu-Ghazi's does).
    bool retires = false;
    if (out.line.api == QLatin1String("DamageDone") &&
        out.line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True") &&
        !out.line.has(QStringLiteral("Prevent")) && out.line.has(QStringLiteral("ReplaceWith")) &&
        isGainLifeBody(out.line.param(QStringLiteral("ReplaceWith")), svars, retires)) {
        out.line.params.removeIf([](const QPair<QString, QString> &pair) {
            return pair.first == QLatin1String("ReplaceWith") || pair.first == QLatin1String("PreventionEffect");
        });
        out.line.params.append({QStringLiteral("Prevent"), QStringLiteral("True")});
        out.line.params.append({QStringLiteral("GainsLife"), QStringLiteral("True")});
        if (retires) {
            out.line.params.append({QStringLiteral("RetiresEffect"), QStringLiteral("True")});
            out.retiresEffect = true;
        }
        out.gainsLife = true;
    }
    // RX3: "the next time ... that damage is dealt to <player> instead", then the self-exile tail. The line is judged
    // as a once-only prevention that carries where the damage goes; the server redirects instead of preventing.
    if (out.line.api == QLatin1String("DamageDone") && !out.line.has(QStringLiteral("Prevent")) &&
        !out.line.has(QStringLiteral("PreventionEffect")) && out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        const QString to = body.param(QStringLiteral("VarValue")).trimmed();
        const QString damageTarget = out.line.param(QStringLiteral("DamageTarget")).trimmed();
        if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ReplaceEffect") &&
            body.params.size() == 4 && body.param(QStringLiteral("VarName")).trimmed() == QLatin1String("Affected") &&
            body.param(QStringLiteral("VarType")).trimmed() == QLatin1String("Player") &&
            (to == QLatin1String("You") || to == QLatin1String("ReplacedSourceController")) &&
            (damageTarget.isEmpty() || damageTarget == to) &&
            detail::isSelfExileTail(svars.value(body.param(QStringLiteral("SubAbility")).trimmed()))) {
            out.line.params.removeIf([](const QPair<QString, QString> &pair) {
                return pair.first == QLatin1String("ReplaceWith") || pair.first == QLatin1String("DamageTarget");
            });
            out.line.params.append({QStringLiteral("Prevent"), QStringLiteral("True")});
            out.line.params.append({QStringLiteral("RetiresEffect"), QStringLiteral("True")});
            out.line.params.append({QStringLiteral("RedirectTo"), to});
            out.retiresEffect = true;
        }
    }
    // t8-919: "the next 1 damage that would be dealt to CARDNAME this turn is dealt to <the remembered target> instead"
    // (Zhalfirin Crusader): the split body sends one damage on, then the Effect is used up.
    if (out.line.api == QLatin1String("DamageDone") && !out.line.has(QStringLiteral("Prevent")) &&
        out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("ReplaceSplitDamage") &&
            body.param(QStringLiteral("DamageTarget")).trimmed() == QLatin1String("Remembered") &&
            !body.has(QStringLiteral("VarName")) && !body.has(QStringLiteral("DivideShield"))) {
            out.retiresEffect = true;
        }
    }
    // RX1: "the next time ... prevent that damage": the tail only ends the Effect. Judge the line without it, as a
    // plain prevention that retires its Effect once it prevented something.
    if (out.line.api == QLatin1String("DamageDone") &&
        out.line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True") &&
        !out.line.has(QStringLiteral("Prevent")) && out.line.has(QStringLiteral("ReplaceWith")) &&
        detail::isSelfExileTail(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()))) {
        out.line.params.removeIf([](const QPair<QString, QString> &pair) {
            return pair.first == QLatin1String("ReplaceWith") || pair.first == QLatin1String("PreventionEffect");
        });
        out.line.params.append({QStringLiteral("Prevent"), QStringLiteral("True")});
        out.line.params.append({QStringLiteral("RetiresEffect"), QStringLiteral("True")});
        out.retiresEffect = true;
    }
    // D3: a Draw line held by an Effect whose body ends in the self-exile tail (Words of Worship / Words of Wilding):
    // the rules reader stops before the tail, so the body is what runs; the Effect is used up after it.
    // t8-832: so is a GameLoss line (Nira, Stunning Reversal, Puresteel Angel's emblem).
    if ((out.line.api == QLatin1String("Draw") || out.line.api == QLatin1String("DrawCards") ||
         out.line.api == QLatin1String("GameLoss")) &&
        out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (body.isValid() &&
            detail::isSelfExileTail(svars.value(body.param(QStringLiteral("SubAbility")).trimmed()))) {
            out.retiresEffect = true;
        }
        // t8-438d: the tail may close a longer chain of links (Aladdin's Lamp: Dig, Draw, then the tail).
        QSet<QString> walked;
        ScriptAbility link = body;
        while (!out.retiresEffect && link.isValid()) {
            const QString step = link.param(QStringLiteral("SubAbility")).trimmed();
            if (step.isEmpty() || walked.contains(step)) {
                break;
            }
            walked.insert(step);
            if (detail::isSelfExileTail(svars.value(step))) {
                out.retiresEffect = true;
                break;
            }
            link = ScriptAbility::parse(svars.value(step));
        }
    }
    // "the next time" an Effect-held enter line: `Moved | ValidCard$ Creature,Planeswalker | Layer$ Copy` with the body
    // `DB$ Clone | Defined$ Remembered | CloneTarget$ ReplacedCard` then the Imprint tail (Mystic Reflection). The
    // line is marked so the rules reader takes it; any other body keeps the old refusal.
    if (out.line.api == QLatin1String("Moved") &&
        out.line.param(QStringLiteral("Layer")).trimmed() == QLatin1String("Copy") &&
        out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (body.isValid() && body.kind == QLatin1String("DB") && body.api == QLatin1String("Clone") &&
            body.params.size() == 3 && body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
            body.param(QStringLiteral("CloneTarget")).trimmed() == QLatin1String("ReplacedCard") &&
            isImprintReplacedBody(svars.value(body.param(QStringLiteral("SubAbility")).trimmed()))) {
            out.line.params.removeIf(
                [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("ReplaceWith"); });
            out.line.params.append({QStringLiteral("EffectEnterCopy"), QStringLiteral("True")});
            out.line.params.append({QStringLiteral("RetiresEffect"), QStringLiteral("True")});
            out.retiresEffect = true;
        }
    }
    // "If that spell would be put into your graveyard, put it on the bottom of your library instead": the body's
    // self-exile tail ends the Effect once its one remembered card has been replaced.
    if (out.line.api == QLatin1String("Moved") && out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (body.isValid() && body.api == QLatin1String("ChangeZone") &&
            detail::isSelfExileTail(svars.value(body.param(QStringLiteral("SubAbility")).trimmed()))) {
            out.line.params.append({QStringLiteral("RetiresEffect"), QStringLiteral("True")});
            out.retiresEffect = true;
        }
    }
    // t8-487: Soltari Guerrillas: "the next time CARDNAME would deal combat damage to an opponent, it deals that
    // damage to target creature instead". The line filters on the imprinted card and the body deals that damage to
    // the remembered card from the same imprinted source: read it as the Redirect Remembered body damageBody plans.
    if (out.line.api == QLatin1String("DamageDone") && out.line.has(QStringLiteral("ReplaceWith"))) {
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (out.line.param(QStringLiteral("ValidSource")).contains(QLatin1String("IsImprinted")) && body.isValid() &&
            body.kind == QLatin1String("DB") && body.api == QLatin1String("DealDamage") && body.params.size() == 4 &&
            body.param(QStringLiteral("CombatDamage")).trimmed() == QLatin1String("True") &&
            body.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
            body.param(QStringLiteral("DamageSource")).trimmed() == QLatin1String("Imprinted") &&
            svars.value(body.param(QStringLiteral("NumDmg")).trimmed()).trimmed() ==
                QLatin1String("ReplaceCount$DamageAmount")) {
            for (auto &[key, value] : out.line.params) {
                if (key == QLatin1String("ReplaceWith")) {
                    value =
                        QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card");
                }
            }
            out.retiresEffect = true; // "the next time": the script has no self-exile tail that says so
        }
    }
    // t8-902: "the next time a source of your choice would deal damage ..., that damage is dealt to X instead": a
    // redirect body (`ReplaceEffect | VarName$ Affected`) on the chosen source. The chosen card is kept as the Effect's
    // imprinted set, so the line is judged as one that reads `IsImprinted` sources.
    if (out.line.api == QLatin1String("DamageDone") && !out.line.has(QStringLiteral("Prevent")) &&
        !out.line.has(QStringLiteral("PreventionEffect")) && out.line.has(QStringLiteral("ReplaceWith")) &&
        out.line.has(QStringLiteral("ValidSource"))) {
        QStringList parts = out.line.param(QStringLiteral("ValidSource")).trimmed().split(QLatin1Char(','));
        for (QString &part : parts) {
            part = part.trimmed();
        }
        parts.sort();
        const ScriptAbility body =
            ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed()));
        if (parts == QStringList{QStringLiteral("Card.ChosenCardStrict"), QStringLiteral("Emblem.ChosenCard")} &&
            body.isValid() && body.api == QLatin1String("ReplaceEffect") &&
            body.param(QStringLiteral("VarName")).trimmed() == QLatin1String("Affected")) {
            out.line.params.removeIf(
                [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("ValidSource"); });
            out.sourceChosen = true;
            out.sourceImprinted = true;
            // "The next time": the body's self-exile tail only ends the Effect. Read the body without it, as the
            // inline form the damage-body reader takes, and retire the Effect once it replaced the damage.
            const QString tail = body.param(QStringLiteral("SubAbility")).trimmed();
            if (!tail.isEmpty() && detail::isSelfExileTail(svars.value(tail))) {
                QString inlineBody = QStringLiteral("DB$ ReplaceEffect");
                for (const auto &[key, value] : body.params) {
                    if (key != QLatin1String("SubAbility")) {
                        inlineBody += QStringLiteral(" | ") + key + QStringLiteral("$ ") + value;
                    }
                }
                for (auto &[key, value] : out.line.params) {
                    if (key == QLatin1String("ReplaceWith")) {
                        value = inlineBody;
                    }
                }
                out.retiresEffect = true;
            }
        }
    }
    // "That player gains no life instead" held by an Effect (Flames of the Blood Hand): the line reads the remembered
    // players, so the filter is dropped here and the flag tells the server to check the gaining player against them.
    if (out.line.api == QLatin1String("GainLife") &&
        out.line.param(QStringLiteral("ValidPlayer")).trimmed() == QLatin1String("Player.IsRemembered") &&
        out.line.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True") &&
        !out.line.has(QStringLiteral("ReplaceWith"))) {
        out.line.params.removeIf(
            [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("ValidPlayer"); });
        out.line.params.append({QStringLiteral("ActiveZones"), QStringLiteral("Battlefield")}); // the reader's shape
        out.playerRemembered = true;
    }
    // "Prevent the next N damage that would be dealt to any target by a source of your choice" (Healing Grace): the
    // shield sits on the one card or player the link remembers, so the line is read without its victim filter.
    if (out.line.api == QLatin1String("DamageDone") &&
        out.line.param(QStringLiteral("ValidSource")).contains(QLatin1String("ChosenCard")) &&
        namesRememberedCardOrPlayer(out.line.param(QStringLiteral("ValidTarget"))) &&
        ScriptAbility::parse(svars.value(out.line.param(QStringLiteral("ReplaceWith")).trimmed())).api ==
            QLatin1String("ReplaceDamage")) {
        out.line.params.removeIf(
            [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("ValidTarget"); });
        out.line.params.append({QStringLiteral("ShieldsRemembered"), QStringLiteral("True")});
        out.targetRemembered = true;
    }
    // "Damage to that player or a permanent that player controls": the remembered players or their permanents.
    if (out.line.api == QLatin1String("DamageDone")) {
        for (auto &[key, value] : out.line.params) {
            if (key != QLatin1String("ValidTarget")) {
                continue;
            }
            QStringList parts = value.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (QString &part : parts) {
                part = part.trimmed();
            }
            parts.sort();
            if (parts == QStringList{QStringLiteral("Permanent.ControlledBy Player.IsRemembered"),
                                     QStringLiteral("Player.IsRemembered")}) {
                value = QStringLiteral("Player,Permanent");
                out.targetOrControllerRemembered = true;
            }
        }
    }
    // S5b: any DamageDone line may read the held sets in its source / target selector, with or without a body; the
    // flags tell the server to check them against what the Effect remembers. The prevention-only form keeps its
    // meaning (a plain `Prevent$ True` line).
    if (out.line.api == QLatin1String("DamageDone")) {
        const bool prevents = out.line.param(QStringLiteral("Prevent")).trimmed() == QLatin1String("True");
        for (auto &[key, value] : out.line.params) {
            // t8-459: only a plain prevention reads these; the server checks them against the held sets.
            if (prevents && key == QLatin1String("ValidSource")) {
                if (stripProperty(value, QStringLiteral("!IsRemembered"))) {
                    out.sourceNotRemembered = true;
                    continue;
                }
                if (stripProperty(value, QStringLiteral("ControlledBy Player.IsRemembered"))) {
                    out.sourceControllerRemembered = true;
                    continue;
                }
            }
            bool rem = false;
            bool imp = false;
            if (key == QLatin1String("ValidSource") && stripHeldSets(value, rem, imp)) {
                out.sourceRemembered = rem;
                out.sourceImprinted = imp;
            } else if (key == QLatin1String("ValidTarget") && stripHeldSets(value, rem, imp)) {
                out.targetRemembered = rem;
                out.targetImprinted = imp;
            }
        }
    } else if (out.line.api == QLatin1String("Untap")) {
        // C4: `ValidCard$ <selector>.IsRemembered` (the step the line holds is read by ReplacementSpec::UntapBlock).
        out.cardRemembered = onlyIsRemembered(out.line.param(QStringLiteral("ValidCard")));
    } else if (out.line.api == QLatin1String("Moved")) {
        // GraveyardRedirect / RememberedEntersWithCounters: `ValidCard$` (or `ValidLKI$`) judges the moving card
        // itself. Unlike ValidSource$ / ValidTarget$ above, the `.IsRemembered` suffix stays on the line:
        // ReplacementSpec::parse reads it to tell the kind apart (and matches the remembered set itself, at runtime,
        // by card identity). A bare `Remembered` is the same read spelled without the type word.
        const auto readsRememberedCard = [](const QString &value) {
            return onlyIsRemembered(value) || value.trimmed() == QLatin1String("Remembered");
        };
        out.cardRemembered = readsRememberedCard(out.line.param(QStringLiteral("ValidCard"))) ||
                             readsRememberedCard(out.line.param(QStringLiteral("ValidLKI"))) ||
                             readsRememberedCard(out.line.param(QStringLiteral("ValidLKICard")));
    }
    return out;
}

bool isDelayedTriggerLine(const QString &svarValue)
{
    return isDelayedLine(ScriptAbility::parse(svarValue));
}

namespace
{
using Delayed = DelayedTriggerSpec;

/// DELAYED-PARTS: the card forms of `RememberObjects$` the delayed handler gathers (it joins every part into the one
/// remembered set the trigger carries). `Targeted.<filter>` and `Valid <selector>` keep their filter text.
bool isDelayedCardForm(const QString &form)
{
    static const QSet<QString> forms = {"Targeted",
                                        "ParentTarget",
                                        "Self",
                                        "Remembered",
                                        "RememberedCard",
                                        "RememberedLKI",
                                        "Imprinted",
                                        "ImprintedLKI",
                                        "TriggeredCard",
                                        "TriggeredCardLKICopy",
                                        "TriggeredNewCard",
                                        "TriggeredNewCardLKICopy",
                                        "TriggeredAttacker",
                                        "TriggeredAttackerLKICopy",
                                        "TriggeredBlocker",
                                        "TriggeredBlockerLKICopy",
                                        "TriggeredTarget",
                                        "TriggeredTargetLKICopy",
                                        "TriggeredFighter",
                                        "TriggeredFighterLKICopy",
                                        "SacrificedCards",
                                        "ChosenCard"};
    return forms.contains(form) || form.startsWith(QLatin1String("Targeted.")) ||
           form.startsWith(QLatin1String("ParentTarget.")) || form.startsWith(QLatin1String("Valid "));
}

/// DELAYED-REFS: the trigger event's card a `RememberObjects$` form names.
Delayed::TriggeredObject delayedEventForm(const QString &form)
{
    static const QMap<QString, Delayed::TriggeredObject> triggered = {
        {"TriggeredNewCard", Delayed::TriggeredObject::NewCard},
        {"TriggeredNewCardLKICopy", Delayed::TriggeredObject::NewCard},
        {"TriggeredCard", Delayed::TriggeredObject::Card},
        {"TriggeredCardLKICopy", Delayed::TriggeredObject::Card},
        {"TriggeredAttacker", Delayed::TriggeredObject::Attacker},
        {"TriggeredAttackerLKICopy", Delayed::TriggeredObject::Attacker},
        {"TriggeredBlocker", Delayed::TriggeredObject::Blocker},
        {"TriggeredBlockerLKICopy", Delayed::TriggeredObject::Blocker},
        {"TriggeredTarget", Delayed::TriggeredObject::Target},
        {"TriggeredTargetLKICopy", Delayed::TriggeredObject::Target},
        // A Fight event is noted once per fighting creature, with that creature as its subject, so the fighter is
        // the event card the offer record holds.
        {"TriggeredFighter", Delayed::TriggeredObject::Card},
        {"TriggeredFighterLKICopy", Delayed::TriggeredObject::Card}};
    return triggered.value(form, Delayed::TriggeredObject::None);
}

/// DELAYED-PARTS: one `&` part of `RememberObjects$`: a card form first (a `Remembered` card is a card, though
/// PlayerSpec would read it as a player), else a player form (PlayerSpec), else neither.
Delayed::RememberPart delayedPart(const QString &raw)
{
    Delayed::RememberPart part;
    part.form = raw.trimmed();
    // SPAWNER-REF: `Spawner>TriggeredBlocker` names the card of the trigger that spawned this one. That trigger's
    // offer token is the one this link resolves from, so its event record is read like any other event form.
    QString base = part.form;
    if (base.startsWith(QLatin1String("Spawner>"))) {
        // SPAWNER-REF: the card or player of the trigger that spawned this delayed trigger. The form stays as
        // written for the reason text and the player reader (which knows the prefix itself).
        part.spawner = true;
        base = base.mid(8).trimmed();
    }
    if (base == QLatin1String("ThisTargetedCard")) {
        base = QStringLiteral("Targeted");
    }
    if (isDelayedCardForm(base)) {
        part.card = true;
        part.event = delayedEventForm(base);
        return part;
    }
    if (PlayerSpec::parse(part.form).kind != PlayerSpec::Kind::Unsupported) {
        part.player = true;
    }
    return part;
}
} // namespace

bool DelayedTriggerSpec::remembersCards() const
{
    return std::any_of(rememberParts.cbegin(), rememberParts.cend(),
                       [](const RememberPart &part) { return part.card; });
}

bool DelayedTriggerSpec::remembersPlayers() const
{
    return std::any_of(rememberParts.cbegin(), rememberParts.cend(),
                       [](const RememberPart &part) { return part.player; });
}

bool effectTriggerRemembers(const QString &svarValue)
{
    const ScriptAbility line = ScriptAbility::parse(svarValue);
    if (isDelayedLine(line)) {
        // The cards it carries, the number it carries, or the targeted player it carries (Phase.ValidPlayer).
        return line.has(QStringLiteral("RememberObjects")) || line.has(QStringLiteral("RememberNumber")) ||
               line.param(QStringLiteral("DelayedTriggerDefinedPlayer")).trimmed() == QLatin1String("Targeted");
    }
    if (!marksRememberedSubject(line.api)) {
        return false;
    }
    for (const QString &key : rememberedKeys(line.api)) {
        const QString subject = line.param(key);
        if (onlyIsRemembered(subject) || onlyIsRemembered(subject, QStringLiteral("Imprinted"))) {
            return true;
        }
    }
    return false;
}

bool effectTriggerOneOff(const QString &svarValue)
{
    const ScriptAbility line = ScriptAbility::parse(svarValue);
    return !isDelayedLine(line) && line.param(QStringLiteral("OneOff")).trimmed() == QLatin1String("True");
}

ScriptAbility effectTriggerLine(const QString &svarValue, bool oneOffOk)
{
    ScriptAbility line = ScriptAbility::parse(svarValue);
    if (isDelayedLine(line)) {
        ScriptAbility trigger;
        trigger.kind = QStringLiteral("Mode");
        trigger.api = line.param(QStringLiteral("Mode")).trimmed();
        for (const auto &pair : line.params) {
            if (pair.first == QLatin1String("DelayedTriggerDefinedPlayer")) {
                // ACTOR-PARAMS: the delayed trigger is defined for this player. A phase trigger reads the player
                // from ValidPlayer$: `You` is the controller's own turn, `Targeted` the player the link targeted
                // (carried on the entry as a remembered player).
                const QString defined = pair.second.trimmed();
                if (trigger.api == QLatin1String("Phase") && !trigger.has(QStringLiteral("ValidPlayer"))) {
                    if (defined == QLatin1String("You")) {
                        trigger.params.append({QStringLiteral("ValidPlayer"), QStringLiteral("You")});
                    } else if (defined == QLatin1String("Targeted")) {
                        trigger.params.append(
                            {QStringLiteral("ValidPlayer"), QStringLiteral("Player.IsTriggerRemembered")});
                    }
                }
                continue;
            }
            // A bare `ConditionPresent$` (no `ConditionDefined$`, no `ConditionCompare$`) is the delayed trigger's
            // resolution condition, not a gate on the trigger it creates: DelayedTriggerSpec carries it on the entry
            // and judges it when the delayed link resolves (DELAYED-CONDITION), so it is not turned into
            // `IsPresent$` here. Its `ConditionZone$` is carried with it.
            if (!line.has(QStringLiteral("ConditionPresent")) && !line.has(QStringLiteral("ConditionDefined")) &&
                !line.has(QStringLiteral("ConditionCompare")) && pair.first == QLatin1String("ConditionZone")) {
                trigger.params.append({QStringLiteral("PresentZone"), pair.second});
                continue;
            }
            if (delayedOnlyKey(pair.first)) {
                continue;
            }
            QString value = pair.second;
            if (pair.first == QLatin1String("Phase") && value.trimmed() == QLatin1String("End Of Turn")) {
                value = QStringLiteral("End of Turn");
            }
            // DELAYED-TRIGGER: the cards the delayed trigger carries are what `IsRemembered` means for its watcher.
            if (pair.first == QLatin1String("ValidCard")) {
                value.replace(QLatin1String("IsTriggerRemembered"), QLatin1String("IsRemembered"));
                // A delayed trigger's `Self` is the card that registered it, which is also what StrictlySelf names.
                value.replace(QLatin1String("StrictlySelf"), QLatin1String("Self"));
            }
            trigger.params.append({pair.first, value});
        }
        return trigger;
    }
    // Nothing spends a one-shot mana trigger after its tap, so it keeps OneOff$ and the mana path refuses the line.
    oneOffOk = oneOffOk && line.api != QLatin1String("TapsForMana");
    for (int i = line.params.size() - 1; i >= 0; --i) {
        if ((line.params[i].first == QLatin1String("TriggerZones") &&
             line.params[i].second.trimmed() == QLatin1String("Command")) ||
            (oneOffOk && line.params[i].first == QLatin1String("OneOff") &&
             line.params[i].second.trimmed() == QLatin1String("True"))) {
            line.params.removeAt(i);
        }
    }
    return line;
}

ScriptAbility extraTurnDelayedTriggerLine(const QString &svarValue, const QString &executeSvar)
{
    const QString trimmed = svarValue.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    const QString wrapped = isDelayedTriggerLine(trimmed) ? trimmed : QStringLiteral("DB$ DelayedTrigger | ") + trimmed;
    ScriptAbility line = effectTriggerLine(wrapped, true);
    if (!line.isValid() || line.kind != QLatin1String("Mode")) {
        return {};
    }
    const QString exec = executeSvar.trimmed();
    if (!exec.isEmpty()) {
        bool found = false;
        for (auto &pair : line.params) {
            if (pair.first == QLatin1String("Execute")) {
                pair.second = exec;
                found = true;
            }
        }
        if (!found) {
            line.params.append({QStringLiteral("Execute"), exec});
        }
    }
    return line;
}

namespace
{
/// Whether the Execute chain @p execute of an Effect's trigger is only "the Effect exiles itself".
bool executeExilesEffect(const QMap<QString, QString> &svars, const QString &execute)
{
    if (execute.isEmpty() || !svars.contains(execute)) {
        return false;
    }
    const ScriptAbility chain = ScriptAbility::parse(svars.value(execute));
    if (!chain.isValid() || chain.api != QLatin1String("ChangeZone") ||
        chain.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Command") ||
        chain.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
        return false;
    }
    for (const auto &pair : chain.params) {
        const QString &key = pair.first;
        if (key == QLatin1String("Origin") || key == QLatin1String("Destination") ||
            key == QLatin1String("StackDescription") || key == QLatin1String("SpellDescription") ||
            key == QLatin1String("TgtPrompt")) {
            continue;
        }
        if (key == QLatin1String("Defined") && pair.second.trimmed() == QLatin1String("Self")) {
            continue;
        }
        return false; // a SubAbility, a target, a choice: not a plain "the effect exiles itself"
    }
    return true;
}
} // namespace

bool effectExileLink(const ScriptAbility &link)
{
    if (link.api != QLatin1String("ChangeZone") ||
        link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Command") ||
        link.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile")) {
        return false;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    return defined.isEmpty() || defined == QLatin1String("Self");
}

bool effectTriggerEndsEffect(const QMap<QString, QString> &svars, const QString &name)
{
    const ScriptAbility line = ScriptAbility::parse(svars.value(name));
    if (!line.isValid() || line.kind != QLatin1String("Mode") ||
        line.param(QStringLiteral("Static")).trimmed() != QLatin1String("True")) {
        return false;
    }
    // An Effect's triggers sit in the command zone in Forge; TriggerZones$ Command is only written when the
    // script says so, and effectTriggerLine() drops it (any other zone keeps the trigger manual there).
    // A state trigger has no event card to be somewhere else, and Forge makes every Effect trigger active in the
    // command zone whatever is written, so an `Always` line's zone is not read (effectEndsTriggerLine drops it).
    const QString zones = line.param(QStringLiteral("TriggerZones")).trimmed();
    if (line.api != QLatin1String("Always") && !zones.isEmpty() && zones != QLatin1String("Command")) {
        return false;
    }
    return executeExilesEffect(svars, line.param(QStringLiteral("Execute")).trimmed());
}

EffectLeaveEnd effectTriggerEndsOnLeave(const QMap<QString, QString> &svars, const QString &name)
{
    EffectLeaveEnd end;
    const ScriptAbility line = ScriptAbility::parse(svars.value(name));
    if (!line.isValid() || line.kind != QLatin1String("Mode") || line.api != QLatin1String("ChangesZone") ||
        line.param(QStringLiteral("Static")).trimmed() != QLatin1String("True") ||
        line.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield") ||
        (line.has(QStringLiteral("Destination")) &&
         line.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Any")) ||
        (line.has(QStringLiteral("TriggerZones")) &&
         line.param(QStringLiteral("TriggerZones")).trimmed() != QLatin1String("Command")) ||
        !executeExilesEffect(svars, line.param(QStringLiteral("Execute")).trimmed())) {
        return end;
    }
    // Nothing but the keys this form is read by: any other filter (ExcludedDestinations, a count, a condition) is not
    // "the card left the battlefield" and keeps the trigger on the event matcher.
    for (const auto &pair : line.params) {
        const QString &key = pair.first;
        if (key != QLatin1String("Mode") && key != QLatin1String("Origin") && key != QLatin1String("Destination") &&
            key != QLatin1String("ValidCard") && key != QLatin1String("Execute") && key != QLatin1String("Static") &&
            key != QLatin1String("TriggerZones") && key != QLatin1String("TriggerDescription")) {
            return end;
        }
    }
    // `<Type>.IsRemembered` / `<Type>.IsImprinted` alternatives, with nothing else on the selector.
    static const QSet<QString> types = {"Card", "Creature", "Permanent", "Artifact", "Enchantment", "Land"};
    bool any = false;
    for (const QString &raw : line.param(QStringLiteral("ValidCard")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList parts = raw.trimmed().split(QLatin1Char('.'));
        if (parts.size() != 2 || !types.contains(parts[0])) {
            return EffectLeaveEnd{};
        }
        if (parts[1] == QLatin1String("IsRemembered")) {
            end.remembered = true;
        } else if (parts[1] == QLatin1String("IsImprinted")) {
            end.imprinted = true;
        } else {
            return EffectLeaveEnd{};
        }
        any = true;
    }
    return any ? end : EffectLeaveEnd{};
}

ScriptAbility effectEndsTriggerLine(const QString &svarValue)
{
    ScriptAbility line = effectTriggerLine(svarValue, true);
    for (int i = line.params.size() - 1; i >= 0; --i) {
        if (line.params[i].first == QLatin1String("Static") ||
            (line.api == QLatin1String("Always") && line.params[i].first == QLatin1String("TriggerZones"))) {
            line.params.removeAt(i);
        } else if (line.params[i].first == QLatin1String("Execute")) {
            line.params[i].second = QString::fromLatin1(kEndsEffectNoopSvar);
        }
    }
    return line;
}

/// The parameters of a DelayedTrigger link that belong to the ability, not to the trigger it makes: its target,
/// cost, activation and text. The trigger line is judged without them.
const QSet<QString> &delayedTriggerAbilityKeys()
{
    static const QSet<QString> keys = {
        "Cost",           "ValidTgts",       "TgtPrompt",           "TargetMin",        "TargetMax",
        "SubAbility",     "ActivationLimit", "SorcerySpeed",        "Exhaust",          "PowerUp",
        "Activation",     "Boast",           "GameActivationLimit", "ActivationPhases", "ActivationFirstCombat",
        "ActivationZone", "PlayerTurn",      "OpponentTurn",        "Planeswalker",     "Ultimate",
        "PrecostDesc",    "CostDesc",        "SpellDescription",    "StackDescription", "TgtZone"};
    return keys;
}

/// The keys a caller may have stripped from a delayed trigger link before judging it: the resolver's generic gate
/// (LinkGate::without) and the gift / optional-cost / kicked gates. The stored SVar is the line as written, so it may
/// still carry them.
bool delayedGateKey(const QString &key)
{
    static const QSet<QString> keys = {"IsPresent",      "PresentCompare",  "PresentZone",     "PresentDefined",
                                       "IsPresent2",     "PresentCompare2", "PresentZone2",    "PresentPlayer2",
                                       "CheckSVar",      "SVarCompare",     "CheckSecondSVar", "SecondSVarCompare",
                                       "CheckThirdSVar", "ThirdSVarCompare"};
    return key.startsWith(QLatin1String("Condition")) || keys.contains(key);
}

QList<QPair<QString, QString>> withoutDelayedGateKeys(const QList<QPair<QString, QString>> &params)
{
    QList<QPair<QString, QString>> out;
    for (const auto &param : params) {
        if (!delayedGateKey(param.first)) {
            out.append(param);
        }
    }
    return out;
}

/// DELAYED-ABILITY-LINE: the SVar of @p svars holding @p link's trigger line. The gate of a link is measured by the
/// resolver and stripped before the effect is judged, while the SVar is stored from the line as written: a line that
/// differs only in gate keys is the same trigger. The closest one wins.
QString matchingDelayedSvar(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    QString best;
    qsizetype bestExtra = -1;
    for (auto it = svars.constBegin(); it != svars.constEnd(); ++it) {
        const ScriptAbility other = ScriptAbility::parse(it.value());
        if (other.kind != link.kind || other.api != link.api) {
            continue;
        }
        if (other.params == link.params) {
            return it.key();
        }
        if (withoutDelayedGateKeys(other.params) != withoutDelayedGateKeys(link.params)) {
            continue;
        }
        const qsizetype extra = other.params.size() - link.params.size();
        if (best.isEmpty() || extra < bestExtra) {
            best = it.key();
            bestExtra = extra;
        }
    }
    return best;
}

QString delayedAbilityLineText(const ScriptAbility &link)
{
    // AB$ / SP$: an activated or spell line; DB$: a link of a SubAbility chain (the DelayedTrigger may be written in
    // an SVar, with no A: line of its own).
    if ((link.kind != QLatin1String("AB") && link.kind != QLatin1String("SP") && link.kind != QLatin1String("DB")) ||
        link.api != QLatin1String("DelayedTrigger")) {
        return {};
    }
    QStringList parts{QStringLiteral("DB$ DelayedTrigger")};
    for (const auto &pair : link.params) {
        if (!delayedTriggerAbilityKeys().contains(pair.first)) {
            parts << pair.first + QStringLiteral("$ ") + pair.second.trimmed();
        }
    }
    return parts.join(QStringLiteral(" | "));
}

namespace
{
/// DELAYED-REFS: the links of the Execute chain of @p link that act on the remembered card through a handler that does
/// not check it is still the object that was remembered (rule 400.7). Each gives a reason.
QStringList unsafeRememberedReaders(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    // The offer seeds the chain only with the objects the entry still holds (server_card_effects), and these handlers
    // read that set through the shared Defined reader, or only test it: Destroy, ChangeZone, GainControl, Phases,
    // DealDamage and Cleanup; Pump, PutCounter and SacrificeAll (Defined$ via definedresolver), CopyPermanent (one copy
    // of each, last-known values for a card that moved), Token (a ConditionDefined$ test), and a nested DelayedTrigger
    // (its RememberObjects$ is read by this same spec). Bookkeeping is a memory link (its RememberObjects$ goes
    // through the same definedresolver). DestroyAll matches battlefield permanents, so a carried card that moved is
    // simply not one of them. ImmediateTrigger copies the carried objects into its reflexive offer, which re-checks
    // each card by zone-change count when the reflexive chain reads it.
    static const QSet<QString> checked = {
        "Destroy", "ChangeZone",     "GainControl", "Phases",       "DealDamage",
        "Cleanup", "Pump",           "PutCounter",  "SacrificeAll", "CopyPermanent",
        "Token",   "DelayedTrigger", "Bookkeeping", "DestroyAll",   "ImmediateTrigger"};
    QStringList reasons;
    QSet<QString> seen;
    QString name = link.param(QStringLiteral("Execute")).trimmed();
    while (!name.isEmpty() && svars.contains(name) && !seen.contains(name)) {
        seen.insert(name);
        const ScriptAbility step = ScriptAbility::parse(svars.value(name));
        if (!checked.contains(step.api)) {
            for (const auto &pair : step.params) {
                if (!pair.first.endsWith(QLatin1String("Description")) &&
                    pair.second.contains(QLatin1String("Remembered"))) {
                    reasons << QStringLiteral("delayed:RememberObjects.Execute.") + step.api;
                    break;
                }
            }
        }
        name = step.param(QStringLiteral("SubAbility")).trimmed();
    }
    return reasons;
}

/// Whether two written `Defined$` forms name the same set of cards: everything is compared except the written
/// spelling and an LKI suffix (`TriggeredCard` / `TriggeredCardLKICopy`, `Remembered` / `RememberedLKI`), which name
/// the same object. A different filter, plural spelling, `ParentTarget` or stack object names another set.
bool sameDefinedCards(const QString &a, const QString &b)
{
    const DefinedSpec left = DefinedSpec::parse(a);
    const DefinedSpec right = DefinedSpec::parse(b);
    const auto suffix = [](const QString &form) {
        const qsizetype dot = form.indexOf(QLatin1Char('.'));
        return dot < 0 ? QString() : form.mid(dot);
    };
    return left.kind == right.kind && left.parent == right.parent && left.plural == right.plural &&
           left.stackRef == right.stackRef && left.effectSource == right.effectSource && left.zone == right.zone &&
           suffix(a).compare(suffix(b), Qt::CaseInsensitive) == 0;
}
} // namespace

DelayedTriggerSpec DelayedTriggerSpec::parse(const ScriptAbility &line, const QMap<QString, QString> &svars)
{
    DelayedTriggerSpec spec;
    QStringList &r = spec.reasons;
    // DELAYED-ABILITY-LINE: an A: line registers the trigger its SVar copy (made by CardScript::parse) holds.
    const QString abilityText = delayedAbilityLineText(line);
    const ScriptAbility link = abilityText.isEmpty() ? line : ScriptAbility::parse(abilityText);
    if (link.kind != QLatin1String("DB")) {
        r << QStringLiteral("delayed:ability-line"); // the trigger line is read from an SVar; this line has none
    } else {
        spec.svar = matchingDelayedSvar(link, svars);
        if (spec.svar.isEmpty()) {
            r << QStringLiteral("delayed:ability-line");
        }
    }
    static const QSet<QString> known = {"Mode", "Phase", "ValidPlayer", "ValidActivatingPlayer", "Execute", "ThisTurn",
                                        "NextTurn", "RememberObjects", "ConditionDefined", "ConditionPresent",
                                        // The trigger's intervening-if, read by TriggerSpec when the
                                        // delayed trigger is offered (Card.IsTriggerRemembered and kin).
                                        "IsPresent", "PresentCompare", "PresentZone", "SubAbility",
                                        "TriggerDescription", "Origin", "Destination", "ValidCard", "RememberNumber",
                                        "ConditionCompare", "ConditionZone", "DelayedTriggerDefinedPlayer", "Static",
                                        // A marker, not part of the trigger it makes: Secondary$ True says the
                                        // text is printed as a secondary part of the card.
                                        "Secondary",
                                        // Read by the trigger the delayed line creates (TriggerSpec): the spell or
                                        // ability shape, the original controller of a changed permanent, the
                                        // attackers, the damage, and the zones the trigger watches.
                                        "ValidSA", "ValidOriginalController", "AttackingPlayer", "CombatDamage",
                                        "ValidSource", "ValidTarget", "TriggerZones", "UpcomingTurn",
                                        // A second identical delayed trigger from the same source is not made.
                                        "Stackable"};
    // T8-371: OptionalDecider$ You is the trigger's own "you may", asked when its offer is held; another decider
    // is not read.
    if (link.has(QStringLiteral("OptionalDecider")) &&
        link.param(QStringLiteral("OptionalDecider")).trimmed() != QLatin1String("You")) {
        r << QStringLiteral("param:DelayedTrigger.OptionalDecider");
    }
    // T5A-VALIDTGTS-CARRIED: the link's own target is read by the trigger it sets up. RememberObjects$ carries it
    // as `Targeted` (the handler gathers it like any other remembered subject), or DelayedTriggerDefinedPlayer$
    // names it. Only then are ValidTgts$ and its count the ability's, judged here, and left out of the trigger line.
    bool carriesTarget =
        link.param(QStringLiteral("DelayedTriggerDefinedPlayer")).trimmed() == QLatin1String("Targeted");
    for (const QString &raw :
         link.param(QStringLiteral("RememberObjects")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        const QString form = raw.trimmed();
        carriesTarget = carriesTarget || form.startsWith(QLatin1String("Targeted")) ||
                        form.startsWith(QLatin1String("ParentTarget"));
    }
    for (const auto &pair : link.params) {
        const bool targetKey = pair.first == QLatin1String("ValidTgts") || pair.first == QLatin1String("TgtPrompt") ||
                               pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax");
        if (!isIgnoredParam(pair.first) && !known.contains(pair.first) && !(carriesTarget && targetKey) &&
            pair.first != QLatin1String("OptionalDecider")) {
            r << QStringLiteral("param:DelayedTrigger.") + pair.first;
        }
    }
    // #2462: a DB$ link's trigger line (`link`) has its target keys stripped, but they are the link's own: read them
    // from the line as written, as before #2346. An A: line's ValidTgts$ may also be for its SubAbility chain; without
    // one, nothing reads the target.
    const bool ownTarget = line.kind == QLatin1String("DB") || !line.has(QStringLiteral("SubAbility"));
    const ScriptAbility &targetLine = line;
    if (ownTarget && !carriesTarget) {
        for (const char *key : {"ValidTgts", "TgtPrompt", "TargetMin", "TargetMax"}) {
            const QString name = QString::fromLatin1(key);
            if (line.has(name) && !isIgnoredParam(name)) {
                r << QStringLiteral("param:DelayedTrigger.") + name;
            }
        }
    }
    if (targetLine.has(QStringLiteral("ValidTgts")) && carriesTarget) {
        for (const QString &part : TargetSpec::parse(targetLine.param(QStringLiteral("ValidTgts"))).unsupported) {
            r << QStringLiteral("valid:") + part;
        }
        const QString minText = targetLine.param(QStringLiteral("TargetMin")).trimmed();
        const QString maxText = targetLine.param(QStringLiteral("TargetMax")).trimmed();
        // One arrow: the trigger's execute reads the one remembered target.
        if ((!minText.isEmpty() && minText != QLatin1String("0") && minText != QLatin1String("1")) ||
            (!maxText.isEmpty() && maxText != QLatin1String("1"))) {
            r << QStringLiteral("targets:many");
        }
    }
    // ACTOR-PARAMS: DelayedTriggerDefinedPlayer$ is read below (You, or Targeted for the player the link targeted).
    const QString mode = link.param(QStringLiteral("Mode")).trimmed();
    if (mode.isEmpty()) {
        r << QStringLiteral("param:DelayedTrigger.Mode:missing");
    } else if (mode == QLatin1String("ChangesZone")) {
        // DELAYED-TRIGGER: "when that creature dies / leaves the battlefield this turn". Only the cards the link
        // remembers can set it off, and only as they leave the battlefield they were remembered on.
        // The watched card may instead be the link's own source ("when this Aura leaves the battlefield, destroy that
        // creature"): `Card.Self` / `Card.StrictlySelf` fire on the source leaving, and the carried cards are acted on.
        const QString watched = link.param(QStringLiteral("ValidCard")).trimmed();
        const bool sourceLeaves =
            watched == QLatin1String("Card.Self") || watched == QLatin1String("Card.StrictlySelf");
        if (!link.has(QStringLiteral("RememberObjects")) ||
            !(sourceLeaves || watched.startsWith(QLatin1String("Card.IsTriggerRemembered")))) {
            r << QStringLiteral("delayed:ChangesZone.ValidCard");
        }
        // The remembered cards are matched against the zone they were in when remembered, so any single named zone
        // the server tracks works. `Origin$ Any` is the union of them: the offer names the card in either end of the
        // move (server_effect_statics markTriggerRemembered), so it has no one zone to compare and is read the same.
        static const QSet<QString> origins = {"Any", "Battlefield", "Graveyard", "Exile", "Hand"};
        if (!origins.contains(link.param(QStringLiteral("Origin")).trimmed())) {
            r << QStringLiteral("delayed:ChangesZone.Origin");
        }
    }
    // Any other Mode$ is judged as the trigger it makes: TriggerModeRegistry reads the mode and its parameters,
    // and a mode the server does not run keeps its own `trigger:<Mode>` reason. The delayed line adds none of its own.
    // DELAYED-SPELL-CAST: "when you next cast an instant or sorcery spell this turn": the spell filter and the Execute
    // chain are judged by checkTriggerLine like any SpellCast trigger. `ValidActivatingPlayer$` is the caster of such
    // a spell or ability (SpellCast, SpellAbilityCast, AbilityCast); elsewhere it means nothing.
    static const QSet<QString> castModes = {"SpellCast", "SpellAbilityCast", "AbilityCast"};
    if (link.has(QStringLiteral("ValidActivatingPlayer")) && !castModes.contains(mode)) {
        r << QStringLiteral("param:DelayedTrigger.ValidActivatingPlayer");
    }
    const bool runsTrigger = !mode.isEmpty();
    auto isTrueParam = [&](const char *key) {
        return link.param(QString::fromLatin1(key)).trimmed() == QLatin1String("True");
    };
    spec.thisTurn = isTrueParam("ThisTurn");
    spec.nextTurn = isTrueParam("NextTurn");
    // `Stackable$ False`: the handler keeps one identical delayed trigger from the same source; `True` is the default.
    if (link.has(QStringLiteral("Stackable"))) {
        const QString value = link.param(QStringLiteral("Stackable")).trimmed();
        if (value == QLatin1String("False")) {
            spec.stackable = false;
        } else if (value != QLatin1String("True")) {
            r << QStringLiteral("param:DelayedTrigger.Stackable.") + value;
        }
    }
    // DelayedTriggerDefinedPlayer$: whose phase the delayed trigger waits for. Only a Phase trigger has a player.
    if (link.has(QStringLiteral("DelayedTriggerDefinedPlayer"))) {
        const QString defined = link.param(QStringLiteral("DelayedTriggerDefinedPlayer")).trimmed();
        if (mode == QLatin1String("Phase") &&
            (defined == QLatin1String("You") || defined == QLatin1String("Targeted"))) {
            spec.definedPlayer = defined;
        } else {
            r << QStringLiteral("param:DelayedTrigger.DelayedTriggerDefinedPlayer");
        }
    }
    spec.rememberNumber = isTrueParam("RememberNumber");
    if (link.has(QStringLiteral("RememberNumber")) && (!spec.rememberNumber || mode != QLatin1String("Phase"))) {
        r << QStringLiteral("param:DelayedTrigger.RememberNumber");
    }
    if (spec.thisTurn && spec.nextTurn) {
        r << QStringLiteral("delayed:ThisTurn-with-NextTurn");
    }
    spec.rememberObjects = link.param(QStringLiteral("RememberObjects")).trimmed();
    // DELAYED-PARTS: RememberObjects$ is a `&` list of subjects (cards, players, or both). Each part is gathered by
    // the handler into the one remembered set the trigger carries; a part neither side reads keeps the line manual.
    bool anyEventPart = false;
    bool unreadPart = false;
    for (const QString &raw : spec.rememberObjects.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        const RememberPart part = delayedPart(raw);
        if (part.form.isEmpty()) {
            continue;
        }
        spec.rememberParts.append(part);
        if (part.event != TriggeredObject::None) {
            anyEventPart = true;
            // DELAYED-REFS: the event card is carried by a Phase trigger; another mode would read it at the wrong
            // moment (the delayed trigger's own event is not the outer one).
            if (mode != QLatin1String("Phase")) {
                r << QStringLiteral("delayed:RememberObjects.%1.%2").arg(part.form, mode);
            }
            if (spec.triggeredObject == TriggeredObject::None) {
                spec.triggeredObject = part.event;
            }
        } else if (!part.card && !part.player) {
            unreadPart = true;
        } else if (part.card && (part.form.startsWith(QLatin1String("Targeted.")) ||
                                 part.form.startsWith(QLatin1String("ParentTarget.")))) {
            // The filter is judged by the handler at resolve; an unreadable one would only be refused there.
            const QString filter = part.form.mid(part.form.indexOf(QLatin1Char('.')) + 1).trimmed();
            const QString selector =
                filter.startsWith(QLatin1String("You")) ? QStringLiteral("Card.") + filter : filter;
            if (filter.isEmpty() || !ValidSelector::parse(selector).isSupported()) {
                unreadPart = true;
            }
        } else if (part.form.startsWith(QLatin1String("Valid ")) &&
                   !ValidSelector::parse(part.form.mid(6)).isSupported()) {
            unreadPart = true;
        }
    }
    if (anyEventPart) {
        r.append(unsafeRememberedReaders(link, svars));
    }
    if (unreadPart) {
        r << QStringLiteral("delayed:RememberObjects.") + spec.rememberObjects;
    }
    const QString conditionDefined = link.param(QStringLiteral("ConditionDefined")).trimmed();
    if (!conditionDefined.isEmpty() || link.has(QStringLiteral("ConditionPresent"))) {
        // DELAYED-CONDITION: "if that creature is still a Vehicle / creature": the carried cards must match the
        // selector when the link resolves, at least one of them (`ConditionCompare$ GE1`, the default). A bare
        // `ConditionPresent$` (no `ConditionDefined$`) reads the cards in `ConditionZone$` (Battlefield by default),
        // as Forge does: Mana Sculpt's "if you control a Wizard" asks about my battlefield, not the countered spell.
        const QString present = link.param(QStringLiteral("ConditionPresent")).trimmed();
        const QString compare = link.param(QStringLiteral("ConditionCompare")).trimmed();
        const QString zone = link.param(QStringLiteral("ConditionZone")).trimmed();
        const ValidSelector selector = ValidSelector::parse(present);
        const bool compareOk = compare.isEmpty() || compare == QLatin1String("GE1");
        // `ConditionDefined$ Remembered` reads the one remembered set `RememberObjects$` fills (whatever form it
        // names); with no `RememberObjects$` it reads the chain's own remembered cards.
        const bool chainOnly = conditionDefined == QLatin1String("Remembered") && spec.rememberObjects.isEmpty();
        // No `ConditionDefined$`: the condition judges the cards in its zone, whatever the trigger carries.
        const bool zoneOnly = conditionDefined.isEmpty();
        const bool sameSet =
            (!conditionDefined.isEmpty() && conditionDefined == spec.rememberObjects) ||
            (conditionDefined == QLatin1String("Remembered") && link.has(QStringLiteral("RememberObjects")));
        static const QSet<QString> zones = {"Battlefield", "Graveyard", "Exile", "Hand", "Stack", "Library"};
        const bool zoneOk = zone.isEmpty() || zones.contains(zone);
        // The compared set must exist: with neither `ConditionDefined$` nor `RememberObjects$` the compare measures
        // two empty sets and the trigger silently never happens.
        // The same carried set also when the two spellings differ only by an LKI suffix (TriggeredCard against
        // TriggeredCardLKICopy): the one Defined form names the same cards. A different filter, plural spelling or
        // ParentTarget is a different set, which the handler would judge wrongly.
        const bool sameKind = !conditionDefined.isEmpty() && !spec.rememberObjects.isEmpty() &&
                              LinkGate::definedForm(conditionDefined) && LinkGate::definedForm(spec.rememberObjects) &&
                              sameDefinedCards(conditionDefined, spec.rememberObjects);
        if (present.isEmpty() || !(sameSet || sameKind || chainOnly || zoneOnly) || !compareOk || !zoneOk ||
            (present != QLatin1String("Card") && !selector.isSupported())) {
            r << QStringLiteral("delayed:Condition");
        } else if (present != QLatin1String("Card")) {
            spec.conditionSelector = present;
        }
        spec.conditionZone = zone;
        spec.conditionOnChain = chainOnly;
        spec.conditionOnZone = zoneOnly;
        // A zone condition doesn't need the carried cards: the trigger is registered with whatever it carries.
        spec.onlyIfRemembered = !zoneOnly;
    }
    if (runsTrigger && link.param(QStringLiteral("Execute")).trimmed().isEmpty()) {
        r << QStringLiteral("param:DelayedTrigger.Execute:missing");
    } else if (runsTrigger) {
        CardFace scratch; // checkChain reads only the SVars of the face the trigger came from
        scratch.svars = svars;
        const ScriptAbility trigger = effectTriggerLine(QStringLiteral("DB$ DelayedTrigger | ") + [&] {
            QStringList parts;
            for (const auto &pair : link.params) {
                if (delayedTriggerAbilityKeys().contains(pair.first)) {
                    continue; // the ability's own target/cost/text, not the trigger's
                }
                // The link's own generic ConditionCheckSVar$ gate (Howl of the Horde's Raid copy): the resolver
                // measures it before this link sets the trigger up, so the trigger line never sees it.
                if (pair.first == QLatin1String("ConditionCheckSVar") ||
                    pair.first == QLatin1String("ConditionSVarCompare")) {
                    continue;
                }
                parts << pair.first + QStringLiteral("$ ") + pair.second;
            }
            return parts.join(QStringLiteral(" | "));
        }());
        // A defined targeted player is carried by the entry like a remembered player, so the Phase filter reads it.
        // DELAYED-CHAIN-REMEMBERED: with no RememberObjects$ the chain may still read what the setting-up resolve
        // remembered (the handler carries it onto the entry), so the trigger's chain check is told there is a set.
        const bool chainCarriesRemembered =
            !link.has(QStringLiteral("RememberObjects")) && chainMentionsRemembered(trigger, svars);
        r.append(checkEffectTriggerLine(scratch, trigger,
                                        link.has(QStringLiteral("RememberObjects")) || spec.rememberNumber ||
                                            spec.definedPlayer == QLatin1String("Targeted") || chainCarriesRemembered,
                                        true));
        // F3-10: a delayed trigger's `ValidPlayer$ Remembered` filter reads the players it carries: a player part of
        // `RememberObjects$` (ChosenPlayer, TargetedOwner, ...), a `Targeted` part (the target may be a player, as the
        // handler reads it), or DelayedTriggerDefinedPlayer$ Targeted. Without one the filter has nothing to read.
        // Whether a `Targeted` part is a card is only known at resolve (the link's `ValidTgts$` is the parent's), so
        // the handler refuses a remembered-player filter with no carried player there.
        const bool carriesTarget =
            std::any_of(spec.rememberParts.cbegin(), spec.rememberParts.cend(), [](const RememberPart &part) {
                return part.form == QLatin1String("Targeted") || part.form.startsWith(QLatin1String("Targeted.")) ||
                       part.form == QLatin1String("ParentTarget") ||
                       part.form.startsWith(QLatin1String("ParentTarget."));
            });
        if (TriggerSpec::parse(trigger).player == TriggerSpec::PlayerFilter::Remembered && !spec.remembersPlayers() &&
            !carriesTarget && spec.definedPlayer != QLatin1String("Targeted")) {
            r << QStringLiteral("delayed:Phase.ValidPlayer");
        }
    }
    r.removeDuplicates();
    return spec;
}

bool effectMonarchGateEnds(const QMap<QString, QString> &svars, const QString &name)
{
    const ScriptAbility line = effectTriggerLine(svars.value(name), true);
    if (line.api != QLatin1String("Always") ||
        line.param(QStringLiteral("Static")).trimmed() != QLatin1String("True") ||
        line.param(QStringLiteral("SVarCompare")).trimmed() != QLatin1String("EQ0") ||
        !isRememberedMonarchCount(svars.value(line.param(QStringLiteral("CheckSVar")).trimmed())) ||
        !effectTriggerEndsEffect(svars, name)) {
        return false;
    }
    return std::all_of(line.params.cbegin(), line.params.cend(), [](const auto &param) {
        const QString &key = param.first;
        return key == QLatin1String("Mode") || key == QLatin1String("CheckSVar") ||
               key == QLatin1String("SVarCompare") || key == QLatin1String("Execute") ||
               key == QLatin1String("Static") || key == QLatin1String("TriggerZones") ||
               key == QLatin1String("TriggerDescription");
    });
}

EffectStaticSpec EffectStaticSpec::parse(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    EffectStaticSpec spec;
    static const QSet<QString> allowed = {"StaticAbilities",
                                          "Triggers",
                                          "ReplacementEffects",
                                          "IsCurse",
                                          "Duration",
                                          "Name",
                                          "Defined",
                                          "Image",
                                          "RememberObjects",
                                          "ExileOnMoved",
                                          "ForgetOnMoved",
                                          "ForgetOnPhasedIn",
                                          "ValidTgts",
                                          "TargetMin",
                                          "TargetMax",
                                          "EffectOwner",
                                          "Stackable",
                                          "TgtZone",
                                          "ImprintCards",
                                          "ForgetOnCast",
                                          "ForgetCounter",
                                          "SetChosenNumber",
                                          "Boon",
                                          "Abilities",
                                          "sVars",
                                          "SVars", // the SVars the Effect copies are read from the face itself
                                          "AddSVar",
                                          "AtEOT",
                                          "ExileOnLost",
                                          "__StartsOnTurnOf",
                                          "ImprintOnHost"};
    spec.reasons = checkLinkParams(link, allowed, false, &svars);
    // NextTurnForEachPlayer: written by the RepeatEach pass (RepeatEachPlan::instantiate) for the owner's next turn.
    if (link.has(QStringLiteral("__StartsOnTurnOf"))) {
        bool ok = false;
        spec.startsOnTurnOf = link.param(QStringLiteral("__StartsOnTurnOf")).toInt(&ok);
        if (!ok || spec.startsOnTurnOf < 0 || link.has(QStringLiteral("Duration"))) {
            spec.reasons.append(QStringLiteral("param:RepeatEach.NextTurnForEachPlayer"));
        }
    }
    // `ExileOnLost$ True`: the effect object is exiled once it stops applying. Entries here simply lapse (nothing is
    // left on a zone), so only the true form is the same thing.
    if (link.has(QStringLiteral("ExileOnLost")) &&
        link.param(QStringLiteral("ExileOnLost")).trimmed() != QLatin1String("True")) {
        spec.reasons.append(QStringLiteral("param:Effect.ExileOnLost"));
    }
    // `Defined$ You` is validated below (lines 1403-1410); checkAbilityLink strips `defined:Effect.You`, so strip it
    // here too so direct callers of EffectStaticSpec::parse (effect_static_handler.cpp) agree with checkSupport().
    settle(spec.reasons, RefusalReason::defined(QStringLiteral("Effect"), QStringLiteral("You")));
    // `AtEOT$ Exile|Sacrifice|Destroy`: the effect's source permanent is dealt with at the next end step (Dark Maze).
    // The combat and "your" forms stay manual.
    if (link.has(QStringLiteral("AtEOT"))) {
        const QString value = link.param(QStringLiteral("AtEOT")).trimmed();
        if (value == QLatin1String("Exile") || value == QLatin1String("Sacrifice") ||
            value == QLatin1String("Destroy")) {
            spec.atEot = int(TokenEffect::endStepFromName(value));
        } else {
            spec.reasons.append(QStringLiteral("param:Effect.AtEOT"));
        }
    }
    // `Boon$ True`: the effect's trigger is a one-time boon, removed once it resolves. `False` is Forge's default.
    if (link.has(QStringLiteral("Boon"))) {
        const QString value = link.param(QStringLiteral("Boon")).trimmed();
        if (value == QLatin1String("True")) {
            spec.boon = true;
        } else if (value != QLatin1String("False")) {
            spec.reasons.append(QStringLiteral("param:Effect.Boon"));
        }
    }
    // `sVars$ A,B` hands SVars to the effect; the effect's triggers read every line from the casting face's SVars
    // (where they already live), so only a name the face lacks is a refusal. `AddSVar$` is an AI-only hint naming
    // SVars to copy for the AI; nothing runs from it, so it is accepted when the names exist.
    for (const char *key : {"sVars", "AddSVar"}) {
        if (!link.has(QString::fromLatin1(key))) {
            continue;
        }
        for (const QString &raw : link.param(QString::fromLatin1(key)).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString name = raw.trimmed();
            if (!name.isEmpty() && !svars.contains(name)) {
                spec.reasons.append(QStringLiteral("svar-missing:") + name);
            }
        }
    }
    // `ForgetOnCast$ False` is Forge's default (the effect is not dropped when a spell is cast). A selector asks for a
    // "next spell you cast" effect: it binds to the first spell its controller casts that the selector matches (CS6).
    if (link.has(QStringLiteral("ForgetOnCast")) &&
        link.param(QStringLiteral("ForgetOnCast")).trimmed() != QLatin1String("False")) {
        const QString selectorText = link.param(QStringLiteral("ForgetOnCast")).trimmed();
        const ValidSelector selector = ValidSelector::parse(selectorText);
        if (selectorText.contains(QLatin1String("IsRemembered")) ||
            selectorText.contains(QLatin1String("IsImprinted"))) {
            spec.reasons.append(QStringLiteral("param:Effect.ForgetOnCast.IsRemembered"));
        } else if (!selector.isSupported()) {
            spec.reasons.append(QStringLiteral("param:Effect.ForgetOnCast"));
        } else if (link.has(QStringLiteral("ValidTgts")) || link.has(QStringLiteral("RememberObjects")) ||
                   link.has(QStringLiteral("ImprintCards")) ||
                   (link.has(QStringLiteral("Duration")) &&
                    link.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent")) ||
                   link.has(QStringLiteral("Triggers")) || link.has(QStringLiteral("ReplacementEffects"))) {
            // The binding reads the effect's controller and statics only; a remembered set or a longer life stays
            // manual. `Duration$ Permanent` is the same life the effect has until its spell binds (the entry is
            // dropped once that spell resolves), so it is accepted.
            // A player target is the effect's owner (EffectOwner$ Targeted), not a card the effect remembers: the
            // binding reads that owner as the controller, so only a card target stays refused here.
            const TargetSpec forgetTarget = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
            const bool cardTarget = link.has(QStringLiteral("ValidTgts")) &&
                                    (forgetTarget.hasCards || forgetTarget.players == TargetSpec::None ||
                                     !forgetTarget.unsupported.isEmpty());
            if (cardTarget || link.has(QStringLiteral("RememberObjects")) || link.has(QStringLiteral("ImprintCards")) ||
                (link.has(QStringLiteral("Duration")) &&
                 link.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent")) ||
                link.has(QStringLiteral("Triggers")) || link.has(QStringLiteral("ReplacementEffects"))) {
                spec.reasons.append(QStringLiteral("param:Effect.ForgetOnCast.shape"));
            } else {
                spec.forgetOnCast = selectorText;
            }
        } else {
            spec.forgetOnCast = selectorText;
        }
    }
    // `TgtZone$`: the remembered target is a card in another zone; the shared routing list says which zones this
    // API's target pick reads (EffectStaticHandler::targetZonesFor is the resolve side).
    if (link.has(QStringLiteral("TgtZone")) &&
        (!link.has(QStringLiteral("ValidTgts")) || !targetZonesSupported(link))) {
        spec.reasons.append(QStringLiteral("param:Effect.TgtZone"));
    }
    // DEFINED-TARGETED: the effect's source is implicit (`Self`), and `Targeted` is already the set
    // RememberObjects$ builds the effect around. Any other subject is not read.
    const QString effectDefined = link.param(QStringLiteral("Defined")).trimmed();
    const QString effectRemembers = link.param(QStringLiteral("RememberObjects")).trimmed();
    if (link.has(QStringLiteral("Defined")) && effectDefined != QLatin1String("You") &&
        effectDefined != QLatin1String("Self") &&
        !(effectDefined == QLatin1String("Targeted") &&
          (effectRemembers == QLatin1String("Targeted") || effectRemembers == QLatin1String("ThisTargetedCard")))) {
        spec.reasons.append(QStringLiteral("param:Effect.Defined"));
    }

    // `Stackable$ False`: a second identical effect from the same source is not made. `True` is the default.
    if (link.has(QStringLiteral("Stackable"))) {
        const QString value = link.param(QStringLiteral("Stackable")).trimmed();
        if (value == QLatin1String("False")) {
            spec.stackable = false;
        } else if (value != QLatin1String("True")) {
            spec.reasons.append(QStringLiteral("param:Effect.Stackable.") + value);
        }
    }
    // `EffectOwner$ You` is the default owner: the effect's controller is whoever resolved it.
    const bool ownerYou = link.param(QStringLiteral("EffectOwner")).trimmed() == QLatin1String("You") &&
                          !link.has(QStringLiteral("ValidTgts"));

    // FX-S4: the cards the effect remembers, and what happens when one of them moves.
    spec.rememberObjects = link.param(QStringLiteral("RememberObjects")).trimmed();
    // `TargetedSource` is the source of what the link targeted. A targeted card is its own source (a permanent on
    // the battlefield, a spell on the stack), which `Targeted` reads; a target that may be a player keeps the form.
    if (spec.rememberObjects == QLatin1String("TargetedSource") && link.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec sourceTarget = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        if (sourceTarget.hasCards && sourceTarget.players == TargetSpec::None) {
            spec.rememberObjects = QStringLiteral("Targeted");
        }
    }
    spec.exileOnMoved = link.param(QStringLiteral("ExileOnMoved")).trimmed();
    spec.forgetOnMoved = link.param(QStringLiteral("ForgetOnMoved")).trimmed();
    spec.imprintOnHost = link.param(QStringLiteral("ImprintOnHost")).trimmed() == QLatin1String("True");
    // `ThisTargetedCard` is this link's own target, which is what `Targeted` means on a link with ValidTgts.
    if (spec.rememberObjects == QLatin1String("ThisTargetedCard")) {
        spec.rememberObjects = QStringLiteral("Targeted");
    }
    // `TargetedPlayer` / `ThisTargetedPlayer`: the same word for a link whose only target is a player (the player
    // branch below remembers it). On a card target the word stays refused.
    if (spec.rememberObjects == QLatin1String("TargetedPlayer") ||
        spec.rememberObjects == QLatin1String("ThisTargetedPlayer")) {
        const TargetSpec playerTarget = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        if (link.has(QStringLiteral("ValidTgts")) && playerTarget.players != TargetSpec::None &&
            !playerTarget.hasCards && playerTarget.unsupported.isEmpty()) {
            spec.rememberObjects = QStringLiteral("Targeted");
        }
    }
    // F3-7: `ParentTarget` is the parent link's target, which `Targeted` already means on a link with no ValidTgts of
    // its own. With its own ValidTgts it stays `ParentTarget` (the link's target is a different object from the
    // parent's), which the resolver reads from the parent's targets (#1941).
    if (spec.rememberObjects == QLatin1String("ParentTarget") && !link.has(QStringLiteral("ValidTgts"))) {
        spec.rememberObjects = QStringLiteral("Targeted");
    }
    // `Targeted & Self`: the link's targets and its own source, in the one remembered set.
    spec.remembersSelfToo =
        spec.rememberObjects == QLatin1String("Targeted & Self") && link.has(QStringLiteral("ValidTgts"));
    if (spec.remembersSelfToo) {
        spec.rememberObjects = QStringLiteral("Targeted");
    }
    spec.remembersTriggeredAttacker = spec.rememberObjects == QLatin1String("TriggeredAttackerLKICopy");
    // F3-9: `ImprintCards$` keeps the cards as `IsImprinted`: the handler stores them the way `RememberObjects$` does,
    // so the same forms (and the same single-set limit) apply. The other forms stay manual.
    spec.imprintObjects = link.param(QStringLiteral("ImprintCards")).trimmed();
    if (spec.imprintObjects == QLatin1String("ThisTargetedCard") ||
        (spec.imprintObjects == QLatin1String("ParentTarget") && !link.has(QStringLiteral("ValidTgts")))) {
        spec.imprintObjects = QStringLiteral("Targeted");
    }
    // `TargetedSource` on a link whose targets are cards only: a targeted card is its own source (as for
    // RememberObjects).
    if (spec.imprintObjects == QLatin1String("TargetedSource") && link.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec sourceTarget = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        if (sourceTarget.hasCards && sourceTarget.players == TargetSpec::None) {
            spec.imprintObjects = QStringLiteral("Targeted");
        }
    }
    if (link.has(QStringLiteral("ImprintCards"))) {
        static const QSet<QString> imprintForms = {"Targeted", "Self", "Imprinted"};
        // The card forms the shared Defined reader names from the effect's own context (the host the source is
        // attached to, the card a granted ability was printed on, the host of a sacrificed Aura): the server gathers
        // them with the same resolver `RememberObjects$` uses.
        const DefinedSpec imprintDefined = DefinedSpec::parse(spec.imprintObjects);
        const bool imprintContextForm =
            imprintDefined.isSupported() && !spec.imprintObjects.contains(QLatin1Char('&')) &&
            (imprintDefined.kind == DefinedSpec::Enchanted || imprintDefined.kind == DefinedSpec::OriginalHost ||
             imprintDefined.kind == DefinedSpec::AttachedBy || imprintDefined.kind == DefinedSpec::Remembered ||
             (imprintDefined.kind == DefinedSpec::Targeted && imprintDefined.parent) ||
             imprintDefined.kind == DefinedSpec::ValidCards || imprintDefined.kind == DefinedSpec::TriggeredAttacker ||
             imprintDefined.kind == DefinedSpec::ChosenCard);
        if (!imprintForms.contains(spec.imprintObjects) && !imprintContextForm) {
            spec.reasons.append(QStringLiteral("param:Effect.ImprintCards.") + spec.imprintObjects);
        }
    }
    const bool imprintsTargeted = spec.imprintObjects == QLatin1String("Targeted");
    QStringList monarchGateEnds; // GARLAND: the Always triggers read as "the Effect drops when its gate fails"
    spec.remembersTriggered = spec.rememberObjects == QLatin1String("TriggeredCard");
    // Zones an `ExileOnMoved` / `ForgetOnMoved` watch may name: the card is watched where it sits, a spell on the
    // Stack included (an effect that forgets itself once the spell it remembered resolves).
    static const QSet<QString> moveZones = {"Battlefield", "Exile", "Graveyard", "Stack"};
    // FX-S4-PLAYER: `TriggeredPlayer` remembers the triggering event's player, not a card; ExileOnMoved/ForgetOnMoved
    // (a card leaving a zone) and a card target to carry forward (ValidTgts/Targeted) make no sense on it.
    // F3-10: `Targeted` on a link whose only target is a player remembers that player too ("that player's next
    // untap step").
    const TargetSpec rememberedTarget = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
    const bool remembersTargetedPlayer = spec.rememberObjects == QLatin1String("Targeted") &&
                                         link.has(QStringLiteral("ValidTgts")) &&
                                         rememberedTarget.players != TargetSpec::None && !rememberedTarget.hasCards &&
                                         rememberedTarget.unsupported.isEmpty();
    spec.remembersPlayer = spec.rememberObjects == QLatin1String("TriggeredPlayer") || remembersTargetedPlayer;
    // `RememberObjects$ Valid <selector>`: the permanents matching the selector when the effect resolves.
    if (spec.rememberObjects.startsWith(QLatin1String("Valid "))) {
        spec.rememberValid = spec.rememberObjects.mid(6).trimmed();
        const ValidSelector selector = ValidSelector::parse(spec.rememberValid, {.allowCombatRefs = true});
        if (spec.rememberValid.isEmpty() || !selector.isSupported() || selector.usesDefender()) {
            spec.reasons.append(QStringLiteral("param:Effect.RememberObjects.Valid"));
        } else {
            spec.remembersCards = true;
        }
    } else if (link.has(QStringLiteral("RememberObjects")) && !spec.remembersPlayer) {
        // FX-S4: a remembered object is a Defined subject (cards) or a PlayerSpec (players); the server gathers each
        // with the same readers. A form neither reader can name, or one whose zone or cost-paid record only another
        // API resolves, stays manual with the form's own reason. `&` joins both kinds in the one remembered set.
        // `RememberObjects$ TriggeredTarget` names the damaged permanent, or the damaged player when a static of this
        // link reads `Player.IsRemembered` (Stigma Lasher): the server then reads it as the player the trigger hit.
        bool staticsReadPlayer = false;
        bool staticsReadPlayerCtrl = false;
        // A replacement line of the link reads it the same way (Lightning, Army of One's `ValidTarget$
        // Player.IsRemembered`).
        for (const char *key : {"StaticAbilities", "ReplacementEffects"}) {
            for (const QString &name : link.param(QString::fromLatin1(key)).split(QLatin1Char(','))) {
                const QString line = svars.value(name.trimmed());
                staticsReadPlayer = staticsReadPlayer || line.contains(QLatin1String("Player.IsRemembered"));
                staticsReadPlayerCtrl = staticsReadPlayerCtrl || line.contains(QLatin1String("RememberedPlayerCtrl"));
            }
        }
        // A `Targeted` card beside the target's owner/controller (Reflector Mage): the target has already moved (or
        // ceased to exist, for a token) when the Effect snapshots it, and the cast restriction reads only live
        // remembered cards, so the pair stays manual.
        bool targetedCardPart = false;
        bool targetedOwnerPart = false;
        for (const RememberObjectPart &part : rememberObjectParts(spec.rememberObjects)) {
            targetedCardPart = targetedCardPart || (!part.player && part.form == QLatin1String("Targeted"));
            targetedOwnerPart = targetedOwnerPart || part.form == QLatin1String("TargetedOwner") ||
                                part.form == QLatin1String("TargetedOrController");
        }
        // The one readable pair (Reflector Mage): exactly `Targeted & TargetedOwner`, read by a single static that bars
        // the owner from casting spells sharing the target's last-known name. The server keeps that name, not the card.
        const QStringList staticNames = link.param(QStringLiteral("StaticAbilities")).split(QLatin1Char(','));
        const QString nameBarLine = staticNames.size() == 1 ? svars.value(staticNames.first().trimmed()) : QString();
        const bool nameBarStatic = nameBarLine.contains(QLatin1String("Mode$ CantBeCast")) &&
                                   nameBarLine.contains(QLatin1String("sharesNameWith RememberedLKI")) &&
                                   nameBarLine.contains(QLatin1String("Caster$ Player.IsRemembered"));
        QStringList partForms;
        for (const RememberObjectPart &part : rememberObjectParts(spec.rememberObjects)) {
            partForms.append(part.form);
        }
        if (targetedCardPart && targetedOwnerPart && nameBarStatic &&
            partForms == QStringList{QStringLiteral("Targeted"), QStringLiteral("TargetedOwner")}) {
            spec.remembersTargetedNames = true;
        } else if (targetedCardPart && targetedOwnerPart) {
            spec.reasons.append(QStringLiteral("param:Effect.RememberObjects.") + spec.rememberObjects);
        }
        for (RememberObjectPart part : rememberObjectParts(spec.rememberObjects)) {
            if (part.form == QLatin1String("TriggeredTarget") && staticsReadPlayer) {
                part.player = true;
            }
            // T8-770: what a delayed trigger carried is the player when a static of this link reads it as one
            // (Taunt). The resolver refuses if the trigger carried no player.
            if ((part.form == QLatin1String("DelayTriggerRemembered") ||
                 part.form == QLatin1String("DelayTriggerRememberedLKI")) &&
                (staticsReadPlayer || staticsReadPlayerCtrl)) {
                spec.remembersPlayer = true;
                continue;
            }
            if (part.player) {
                // A `TargetedPlayer` part on a link whose own target can only be a card names no player: the
                // resolver refuses a card target for it (DR2c), so the form stays manual.
                const bool targetedPlayerWord =
                    part.form == QLatin1String("TargetedPlayer") || part.form == QLatin1String("ThisTargetedPlayer");
                const bool cardOnlyTarget =
                    link.has(QStringLiteral("ValidTgts")) && rememberedTarget.players == TargetSpec::None;
                if (!effectRememberPlayerForm(part.form) || (targetedPlayerWord && cardOnlyTarget)) {
                    spec.reasons.append(QStringLiteral("param:Effect.RememberObjects.") + spec.rememberObjects);
                }
                spec.remembersPlayer = true;
                continue;
            }
            const DefinedSpec remembered = DefinedSpec::parse(part.form);
            // `TargetedSource` with a card target on this link was read as `Targeted` above; one left here has no
            // target to take the source of.
            if (!part.supported || remembered.targetedSource || remembered.kind == DefinedSpec::ValidGraveyard ||
                remembered.kind == DefinedSpec::DiscardedCards) {
                spec.reasons.append(QStringLiteral("param:Effect.RememberObjects.") + spec.rememberObjects);
            } else {
                spec.remembersCards = true;
            }
        }
    }
    if (spec.remembersPlayer &&
        (link.has(QStringLiteral("ExileOnMoved")) || link.has(QStringLiteral("ForgetOnMoved")))) {
        if (!spec.remembersCards) {
            // A player has no card to watch leaving a zone.
            spec.reasons.append(QStringLiteral("param:Effect.ExileOnMoved.remembers-player"));
        }
    }
    // A `&` set with a `Targeted` part (`ParentTarget & Targeted`, `Self & Targeted`, `Targeted & TriggeredTarget`):
    // the link's own target joins the one remembered set beside the other parts, each read by its own reader.
    bool compoundTargeted = false;
    if (link.has(QStringLiteral("ValidTgts")) && spec.rememberObjects.contains(QLatin1Char('&'))) {
        for (const RememberObjectPart &part : rememberObjectParts(spec.rememberObjects)) {
            compoundTargeted = compoundTargeted || part.form == QLatin1String("Targeted");
        }
    }
    const bool compoundTargetsPlayer = compoundTargeted && rememberedTarget.players != TargetSpec::None &&
                                       !rememberedTarget.hasCards && rememberedTarget.unsupported.isEmpty();
    if (compoundTargetsPlayer) {
        spec.remembersPlayer = true;
    }
    if (compoundTargeted) {
        // A target that is a card or a player alone is read; `Any` (either, per target) stays refused in a set.
        if (rememberedTarget.hasCards && rememberedTarget.players != TargetSpec::None) {
            spec.reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec.rememberObjects == QLatin1String("Targeted") || imprintsTargeted) {
        if (!link.has(QStringLiteral("ValidTgts"))) {
            spec.remembersParentTarget = true; // the parent link's target is kept; the chain check needs one
        } else if (rememberedTarget.players != TargetSpec::None && !remembersTargetedPlayer) {
            // M2-1: `ValidTgts$ Any` remembers whichever was targeted, a card or a player (the server reads which at
            // resolve time). ForgetOnMoved$ only ever drops a remembered card, so it reads either way;
            // ExileOnMoved$ would end the effect with the card, which can't mean a player.
            const bool cardOrPlayer = spec.rememberObjects == QLatin1String("Targeted") && rememberedTarget.hasCards &&
                                      rememberedTarget.unsupported.isEmpty() &&
                                      !link.has(QStringLiteral("ExileOnMoved"));
            if (!cardOrPlayer) {
                spec.reasons.append(QStringLiteral("valid:Player"));
            }
        }
    } else if (link.has(QStringLiteral("ValidTgts")) && !link.has(QStringLiteral("EffectOwner"))) {
        spec.reasons.append(QStringLiteral("param:Effect.ValidTgts")); // a target nothing reads
    }
    // CE7: `EffectOwner$` is a player reference (PlayerSpec), resolved by the server with
    // definedresolver::resolvePlayers. `Targeted` / `TargetedPlayer`: the one targeted player is the effect's "you".
    // The word's own player is the controller, so "until your next turn" reads for that player.
    if (link.has(QStringLiteral("EffectOwner")) && !ownerYou) {
        const TargetSpec target = TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
        const QString ownerWord = link.param(QStringLiteral("EffectOwner")).trimmed();
        const PlayerSpec ownerSpec = PlayerSpec::parse(ownerWord);
        using Kind = PlayerSpec::Kind;
        // Duration$ is judged by the Effect family below (a duration it cannot end stays a reason there), so the
        // owner word does not repeat that check: "your next turn" is read for the owner either way.
        const bool noCounts = !link.has(QStringLiteral("TargetMin")) && !link.has(QStringLiteral("TargetMax"));
        const bool hasTarget = link.has(QStringLiteral("ValidTgts"));
        spec.ownedByTarget = ownerSpec.kind == Kind::TargetedPlayer && hasTarget &&
                             target.players != TargetSpec::None && !target.hasCards && target.unsupported.isEmpty() &&
                             noCounts;
        bool ownerWordOk = false;
        switch (ownerSpec.kind) {
            case Kind::TargetedOwner:
            case Kind::TargetedController:
                // The owner / controller of the one targeted card, or of the parent link's target (no target of its
                // own; the server refuses when it has none).
                ownerWordOk = noCounts && (!hasTarget || (target.hasCards && target.players == TargetSpec::None &&
                                                          target.unsupported.isEmpty()));
                break;
            case Kind::Opponents:
                // One entry per opponent; a remembered set would differ per entry, so that stays manual.
                ownerWordOk = !hasTarget && !link.has(QStringLiteral("RememberObjects")) &&
                              !link.has(QStringLiteral("ImprintCards"));
                break;
            case Kind::TriggeredPlayer:
            case Kind::TriggeredActivator:
            case Kind::TriggeredTarget:
            case Kind::TriggeredDefendingPlayer:
            case Kind::TriggeredCardController:
            case Kind::TriggeredAttackerController:
            case Kind::TriggeredSourceController:
                // The offered trigger's player; the server refuses when the link is not run from an offered trigger.
                ownerWordOk = !hasTarget;
                break;
            case Kind::CardOwner:
                // Always known: the source card's owner.
                ownerWordOk = true;
                break;
            case Kind::RememberedOwner:
            case Kind::RememberedController:
                // The owner / controller of the cards an earlier link remembered; checkChain keeps them to chains
                // with such a producer (or the source's stored memory).
                ownerWordOk = !hasTarget;
                break;
            case Kind::Unsupported:
                // `RememberedOwner.Opponent`: the opponents among the players an earlier link remembered; checkChain
                // keeps it to a chain whose remembered set is players alone.
                ownerWordOk = PlayerSpec::isRememberedOpponentWord(ownerWord) && !hasTarget && noCounts;
                break;
            case Kind::OpponentOf: {
                // `RememberedOwner.Opponent` / `ImprintedOwner.Opponent`: every opponent of the remembered or
                // imprinted cards' owner; the same producer.
                const PlayerSpec inner = PlayerSpec::parse(ownerSpec.innerForm);
                ownerWordOk =
                    !hasTarget && (inner.kind == Kind::RememberedOwner || inner.kind == Kind::RememberedController ||
                                   inner.kind == Kind::ImprintedOwner || inner.kind == Kind::ImprintedController);
                break;
            }
            case Kind::TargetedPlayer:
                // `EffectOwner$ Targeted` on a link with no target of its own (Moonhold's second Effect): the
                // player the chain's earlier link targeted; the server refuses when none did.
                ownerWordOk = !hasTarget && noCounts;
                break;
            case Kind::IsRemembered:
            case Kind::RememberedPlayers:
                // `Player.IsRemembered` (Chandra, Roaring Flame) / bare `Remembered`: the players an earlier link
                // remembered; checkChain keeps them to chains with such a producer.
                ownerWordOk = !hasTarget && noCounts;
                break;
            case Kind::ImprintedOwner:
            case Kind::ImprintedController:
                // The owner / controller of the cards the source imprinted; the server refuses when it has none and
                // checkChain keeps it to chains with an imprinting producer (or the source's stored memory).
                ownerWordOk = !hasTarget;
                break;
            case Kind::RememberedPlayer:
                // A RepeatEach iteration's player (`RepeatEachPlayer[:id]`, rewritten from `Remembered`): the effect
                // belongs to that player, one entry per iteration.
                ownerWordOk = !hasTarget;
                break;
            default:
                break;
        }
        if (ownerWordOk) {
            spec.ownerWord = ownerWord;
        }
        if (!spec.ownedByTarget && !ownerWordOk) {
            spec.reasons.append(QStringLiteral("param:Effect.EffectOwner"));
        }
    }
    // `Stackable$ False` with a remembered set is fine: the handler's duplicate test compares the remembered objects
    // too, so two resolves remembering different cards are two effects (effect_static_handler.cpp).
    static const QSet<QString> exileZones = {"Battlefield", "Exile", "Graveyard", "Stack"};
    QString watchText; // read once, only for a watch with nothing remembered
    for (const auto &[key, zoneText] :
         {std::pair<QString, QString>{QStringLiteral("ExileOnMoved"), spec.exileOnMoved},
          std::pair<QString, QString>{QStringLiteral("ForgetOnMoved"), spec.forgetOnMoved}}) {
        if (!link.has(key)) {
            continue;
        }
        // A comma list watches every zone it names (`ExileOnMoved$ Graveyard,Stack`: the card is watched where it
        // sits, so leaving either zone ends the effect).
        QStringList knownZones;
        for (const QString &raw : zoneText.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString zone = raw.trimmed();
            if ((key == QLatin1String("ExileOnMoved") ? exileZones : moveZones).contains(zone)) {
                knownZones.append(zone);
            } else {
                spec.reasons.append(QStringLiteral("param:Effect.%1.%2").arg(key, zone)); // Hand, Library, ...
            }
        }
        if (link.has(QStringLiteral("RememberObjects"))) {
            continue;
        }
        // `ExileOnMoved` / `ForgetOnMoved` alone watches the card its lines read: `EffectSource` (the effect's source
        // card) or `ChosenCard` (the card the source keeps as chosen). Anything else has no object to watch.
        if (!knownZones.isEmpty()) {
            if (watchText.isEmpty()) {
                watchText = effectLinesText(link, svars);
            }
            if (watchText.contains(QLatin1String("EffectSource"))) {
                spec.watchesEffectSource = true;
                continue;
            }
            if (watchText.contains(QLatin1String("ChosenCard"))) {
                // The chosen card is watched like a remembered one: the handler keeps it in the set.
                spec.rememberObjects = QStringLiteral("ChosenCard");
                spec.remembersCards = true;
                continue;
            }
        }
        spec.reasons.append(QStringLiteral("param:Effect.%1.nothing-remembered").arg(key)); // no object to watch
    }
    // `ForgetCounter$ Type`: the remembered cards are forgotten as they lose that counter. Only for remembered cards
    // (not a player, not a set the effect's own trigger reads after the card moved).
    if (link.has(QStringLiteral("ForgetCounter"))) {
        spec.forgetCounter = link.param(QStringLiteral("ForgetCounter")).trimmed();
        if (spec.forgetCounter.isEmpty() || spec.forgetCounter.contains(QLatin1Char(' ')) ||
            !link.has(QStringLiteral("RememberObjects")) || spec.remembersPlayer) {
            spec.reasons.append(QStringLiteral("param:Effect.ForgetCounter"));
        }
    }
    if (link.has(QStringLiteral("ForgetOnPhasedIn"))) {
        spec.forgetOnPhasedIn = link.param(QStringLiteral("ForgetOnPhasedIn")).trimmed() == QLatin1String("True");
        if (!spec.forgetOnPhasedIn || !link.has(QStringLiteral("RememberObjects")) || spec.remembersPlayer) {
            spec.reasons.append(QStringLiteral("param:Effect.ForgetOnPhasedIn"));
        }
        // What the effect's own trigger phases in tapped, the phase-in it has to make when its source is gone does too.
        if (link.has(QStringLiteral("Triggers"))) {
            for (const QString &name :
                 link.param(QStringLiteral("Triggers")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (chainPhasesInTapped(ScriptAbility::parse(svars.value(name.trimmed())), svars)) {
                    spec.phaseInTapped = true;
                }
            }
        }
    }
    if (link.has(QStringLiteral("ExileOnMoved")) && link.has(QStringLiteral("ForgetOnMoved"))) {
        spec.reasons.append(QStringLiteral("param:Effect.ForgetOnMoved.with-ExileOnMoved"));
    }

    // `SetChosenNumber$ X`: the number is worked out when the link resolves and stamped on the entry; only a reader
    // the server can run reads it back: a cost modifier an effect hosts (`Amount$ Count$ChosenNumber`) or one of the
    // Effect's own replacement lines (an enter-with-counters body, S2a2), or the chain of a trigger it hosts. Any other
    // static that reads the number stays manual, as does a number the server cannot compute.
    if (link.has(QStringLiteral("SetChosenNumber"))) {
        spec.chosenNumber = link.param(QStringLiteral("SetChosenNumber")).trimmed();
        bool literal = false;
        spec.chosenNumber.toInt(&literal);
        if (spec.chosenNumber.isEmpty() ||
            (!literal && !CountExpr::parseAmount(spec.chosenNumber, svars).isSupported())) {
            spec.reasons.append(QStringLiteral("param:Effect.SetChosenNumber.amount"));
        }
        bool readerOk = true;
        bool read = false;
        for (const QString &name : link.param(QStringLiteral("StaticAbilities")).split(QLatin1Char(','))) {
            const QString line = svars.value(name.trimmed());
            const ScriptAbility staticLine = ScriptAbility::parse(line);
            const bool mentions = readsChosenNumber(staticLine, svars);
            // A combat restriction reading the chosen number as its cost (`Cost$ XChosen`) is a reader the server runs.
            const bool combatCost = CombatRestriction::parse(staticLine).costVar.contains(QLatin1String("Chosen"));
            // A selector testing X against the number (`Creature.cmcEQChosen`) is read by the static appliers, which
            // bind the Effect's stamped number.
            const bool selectorReader = selectorReadsChosenNumber(staticLine, svars);
            // An AdjustLandPlays amount SVar that is the chosen number: serverrules::maxLandPlays adds the stamp.
            const bool landPlayReader = LandPlayStatic::forEffect(staticLine, &svars).chosenAmount;
            if (mentions && !CostModifier::isCostModifier(staticLine) && !combatCost && !selectorReader &&
                !landPlayReader) {
                readerOk = false;
            }
            read = read || mentions;
        }
        // A trigger the Effect hosts reads the number in its Execute chain (`NumAtt$ +Count$ChosenNumber`,
        // `NumDmg$ X` with `X:Count$ChosenNumber`); the server carries the stamped number into that trigger's own
        // resolve, so such a trigger is a reader too. A trigger that never reads it is not.
        if (link.has(QStringLiteral("Triggers"))) {
            bool triggerReads = false;
            for (const QString &name : link.param(QStringLiteral("Triggers")).split(QLatin1Char(','))) {
                triggerReads =
                    triggerReads || readsChosenNumber(ScriptAbility::parse(svars.value(name.trimmed())), svars);
            }
            readerOk = readerOk && triggerReads;
            read = read || triggerReads;
        }
        if (link.has(QStringLiteral("ReplacementEffects"))) {
            // The replacement lines and the bodies they name (ReplaceWith / SubAbility) are where a counter amount
            // reads the number; a line without it reads nothing.
            // A body can read it through a helper SVar (`VarValue$ ReplaceCount$DamageAmount/Plus.Y`,
            // `Y:Count$ChosenNumber`), so each line is followed through its SVar names, not searched for the word.
            const QString linesText = effectLinesText(link, svars);
            read = read || linesText.contains(QLatin1String("ChosenNumber"));
            for (const QString &text : linesText.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
                read = read || readsChosenNumber(ScriptAbility::parse(text), svars);
            }
        }
        if (!readerOk || !read) {
            spec.reasons.append(QStringLiteral("param:Effect.SetChosenNumber.reader"));
        }
    }

    // EFFECT-ABILITIES: `Abilities$ A, B` names SVars holding `AB$` lines the effect object itself carries (an emblem
    // with "{T}: ..."). The object lives in its controller's command zone, so a line is read only when it can be
    // activated there, nobody else is its activator, its cost is one the payer reads and its chain runs. Mana
    // abilities are offered by the mana path, not as activated abilities, and stay manual here.
    if (link.has(QStringLiteral("Abilities"))) {
        const QStringList names = link.param(QStringLiteral("Abilities")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        CardFace scratch; // the chain check reads only the SVars of the face the line came from
        scratch.svars = svars;
        if (names.isEmpty() || names.size() > 8) {
            spec.reasons.append(QStringLiteral("param:Effect.Abilities"));
        }
        for (const QString &raw : names) {
            const QString name = raw.trimmed();
            if (name.isEmpty() || name.contains(QLatin1Char(' ')) || spec.effectAbilities.contains(name) ||
                !svars.contains(name)) {
                spec.reasons.append(QStringLiteral("param:Effect.Abilities"));
                continue;
            }
            const ScriptAbility line = ScriptAbility::parse(svars.value(name));
            if (!line.isValid() || line.kind != QLatin1String("AB") || isManaAbility(scratch, line)) {
                spec.reasons.append(QStringLiteral("param:Effect.Abilities"));
                continue;
            }
            bool commandZone = false;
            for (const QString &zone :
                 line.param(QStringLiteral("ActivationZone")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                commandZone = commandZone || zone.trimmed().compare(QLatin1String("Command"), Qt::CaseInsensitive) == 0;
            }
            // The zone is the one thing the activation path reads that a granted line usually forbids: judged here,
            // as the card's zone allows it; every other restriction is grantedActivationRuns' (activator, phases,
            // limit, gate, payable cost).
            ScriptAbility probe = line;
            probe.params.removeIf(
                [](const QPair<QString, QString> &param) { return param.first == QLatin1String("ActivationZone"); });
            // A `Defined$ Remembered` in the ability reads the cards this link keeps. Only `RememberObjects$` is
            // mirrored onto the effect object's card (the imprinted set is not).
            const bool keepsCards = link.has(QStringLiteral("RememberObjects"));
            // GRANTED-COST: the command-zone object is no battlefield receiver for `Q` or own counters.
            if (!commandZone || !grantedActivationRuns(scratch, probe, false) ||
                Cost::parse(line.param(QStringLiteral("Cost"))).hasGrantPaidPart() ||
                !checkGrantedChain(scratch, line, keepsCards).isEmpty()) {
                spec.reasons.append(QStringLiteral("param:Effect.Abilities"));
                continue;
            }
            spec.effectAbilities.append(name);
        }
        // The carried ability lives on the effect object (an emblem card in the command zone). A permanent Effect
        // keeps it; an end-of-turn one (Guardian Angel) has the server take the card away when the effect ends
        // (Server_Game::pruneEffectStatics). Any other duration stays manual.
        if (!spec.effectAbilities.isEmpty() &&
            link.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent") &&
            !endOfTurnDuration(link.param(QStringLiteral("Duration")))) {
            spec.reasons.append(QStringLiteral("param:Effect.Abilities"));
        }
    }
    // Triggers$: each named SVar is a trigger line. A mode the server can't offer, or an Execute chain it can't run,
    // keeps the whole Effect manual (the reason is the trigger's own).
    static thread_local int depth = 0; // a trigger whose chain holds another Effect is read, not recursed forever
    if (link.has(QStringLiteral("Triggers"))) {
        const QStringList names = link.param(QStringLiteral("Triggers")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (names.isEmpty() || names.size() >= kEffectTriggerStride || depth > 2) {
            spec.reasons.append(QStringLiteral("trigger:count"));
        } else {
            CardFace scratch; // checkChain reads only the SVars of the face the trigger came from
            scratch.svars = svars;
            scratch.svars.insert(QString::fromLatin1(kEndsEffectNoopSvar),
                                 QStringLiteral("DB$ Cleanup | ClearRemembered$ True"));
            bool linkHasMayPlay = false;
            QList<PlayPermissionStatic> linkPermissions;
            QStringList linkPermissionLines;
            for (const QString &staticName : link.param(QStringLiteral("StaticAbilities")).split(QLatin1Char(','))) {
                const QString rawLine = svars.value(staticName.trimmed());
                const PlayPermissionStatic permission = PlayPermissionStatic::parse(effectStaticLine(rawLine));
                if (permission.present) {
                    linkHasMayPlay = true;
                    linkPermissions.append(permission);
                    linkPermissionLines.append(rawLine);
                }
            }
            const ScopedIncrement<int> nested(depth);
            for (const QString &raw : names) {
                const QString triggerName = raw.trimmed();
                if (triggerName.isEmpty() || triggerName.contains(QLatin1Char(' ')) ||
                    spec.triggers.contains(triggerName)) {
                    spec.reasons.append(QStringLiteral("trigger:count"));
                    continue;
                }
                if (!svars.contains(triggerName)) {
                    spec.reasons.append(QStringLiteral("svar-missing:") + triggerName);
                    continue;
                }
                // GARLAND: "exile this Effect once the remembered player is no longer the monarch" is the end of the
                // monarch-gated GainControl below, not a trigger the server offers: the server drops the Effect when
                // the gate fails. It is read only on a link that remembers a player and imprints its target.
                if (spec.remembersPlayer && imprintsTargeted && effectMonarchGateEnds(svars, triggerName)) {
                    monarchGateEnds.append(triggerName);
                    continue;
                }
                // CE6: "when the remembered / imprinted card leaves the battlefield, exile this Effect" is a lapse
                // condition of the entry (the set is watched like `ExileOnMoved$`), not a trigger the server offers.
                // Anything the watch can't read (a Self set, a player, a set the link keeps none of) is judged below
                // as an ordinary trigger, which refuses it.
                const EffectLeaveEnd leaveEnd = effectTriggerEndsOnLeave(svars, triggerName);
                if (leaveEnd.any() && !spec.remembersPlayer && !link.has(QStringLiteral("ForgetOnMoved")) &&
                    spec.rememberObjects != QLatin1String("Self") && spec.imprintObjects != QLatin1String("Self") &&
                    (!leaveEnd.remembered || link.has(QStringLiteral("RememberObjects"))) &&
                    (!leaveEnd.imprinted || !spec.imprintObjects.isEmpty())) {
                    spec.endsWhenRememberedLeave = spec.endsWhenRememberedLeave || leaveEnd.remembered;
                    spec.endsWhenImprintedLeave = spec.endsWhenImprintedLeave || leaveEnd.imprinted;
                    continue;
                }
                const bool endsEffect = effectTriggerEndsEffect(svars, triggerName);
                const ScriptAbility trigger = endsEffect ? effectEndsTriggerLine(svars.value(triggerName))
                                                         : effectTriggerLine(svars.value(triggerName), true);
                // `BoonAmount$ N` on a boon's trigger: the boon offers N times before the Effect is spent. The
                // count is the boon's; trigger_spec.cpp reads the key centrally (no mode refuses it), and here it is
                // only kept for the Effect.
                if (spec.boon) {
                    bool ok = false;
                    const int amount = trigger.param(QStringLiteral("BoonAmount")).trimmed().toInt(&ok);
                    if (ok && amount > 0) {
                        spec.boonCount = amount;
                    }
                }
                // STATIC-ENDS: "Play1, Play2 > ExileSelf" on the cards a MayPlay permission was given for is a play
                // limit of one; no trigger runs.
                if (endsEffect && linkHasMayPlay && !spec.rememberObjects.isEmpty() && !spec.remembersPlayer) {
                    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
                    const bool cast =
                        trigger.api == QLatin1String("SpellCast") && valid == QLatin1String("Card.IsRemembered");
                    const bool land =
                        trigger.api == QLatin1String("LandPlayed") && valid == QLatin1String("Land.IsRemembered");
                    bool plain = true;
                    for (const auto &pair : trigger.params) {
                        plain =
                            plain && (pair.first == QLatin1String("Mode") || pair.first == QLatin1String("ValidCard") ||
                                      pair.first == QLatin1String("Execute") ||
                                      pair.first == QLatin1String("TriggerDescription") ||
                                      (pair.first == QLatin1String("ValidActivatingPlayer") &&
                                       pair.second.trimmed() == QLatin1String("You")));
                    }
                    if ((cast || land) && plain) {
                        spec.playLimitOne = true;
                        continue;
                    }
                }
                if (endsEffect && linkHasMayPlay) {
                    // STATIC-ENDS: a permission for cards in a zone the trigger's play takes them out of cannot
                    // outlive the Effect. When the link imprints exactly one card (Self) and every permission grants
                    // only imprinted cards from exile, a cast trigger on it is read as an ordinary ending trigger:
                    // the cast removes the card from exile, and with it the grant.
                    bool grantsLeaveWithTrigger =
                        spec.imprintObjects == QLatin1String("Self") && trigger.api == QLatin1String("SpellCast") &&
                        trigger.param(QStringLiteral("ValidCard")).contains(QLatin1String("IsImprinted"));
                    for (int i = 0; grantsLeaveWithTrigger && i < linkPermissions.size(); ++i) {
                        grantsLeaveWithTrigger = linkPermissions[i].coversZone(QStringLiteral("Exile")) &&
                                                 linkPermissionLines[i].contains(QLatin1String("IsImprinted"));
                    }
                    if (!grantsLeaveWithTrigger) {
                        spec.reasons.append(
                            QStringLiteral("trigger:endsEffect.mayPlay")); // the stored grants would outlive it
                    }
                }
                if (effectTriggerOneOff(svars.value(triggerName))) {
                    // Per trigger, not per Effect: it offers once and is spent on its own, the Effect's other
                    // triggers keep running.
                    spec.oneOffTriggers.append(triggerName);
                }
                // EFFECT-REMEMBERED: a trigger may read the set as `ValidCard$ ...IsRemembered`; its chain may not, as
                // the offer doesn't carry the cards.
                // F3-9: the same for `IsImprinted` on a link that imprints; each kind refuses the other's word.
                const bool linkImprints = !spec.imprintObjects.isEmpty();
                // CE5: a link with both `RememberObjects$` and `ImprintCards$` keeps two sets, and a trigger may read
                // either word; a word the link keeps no set for is refused.
                const bool linkRemembers = link.has(QStringLiteral("RememberObjects"));
                const bool linkKeeps = linkRemembers || linkImprints;
                bool refused = false;
                bool mentions = false;
                bool mentionsRemembered = false;
                bool badMention = false;
                bool chainReadsRemembered = false;
                bool chainReadsPlayers = false;
                const QStringList keys = rememberedKeys(trigger.api);
                for (const QString &word : {QStringLiteral("Remembered"), QStringLiteral("Imprinted")}) {
                    const bool kept = word == QLatin1String("Remembered") ? linkRemembers : linkImprints;
                    // A state trigger that ends the Effect may count a remembered player's counters: the server
                    // reads the Effect's players for it, so the link must keep them.
                    const bool countsPlayers = endsEffect && word == QLatin1String("Remembered") &&
                                               TriggerSpec::parse(trigger).designation ==
                                                   TriggerSpec::DesignationCondition::RememberedPlayerCounters;
                    refused = refused || (countsPlayers && !spec.remembersPlayer);
                    const bool named =
                        std::any_of(trigger.params.cbegin(), trigger.params.cend(), [&](const auto &pair) {
                            return pair.first != QLatin1String("TriggerDescription") &&
                                   !(countsPlayers && pair.first == QLatin1String("CheckDefinedPlayer")) &&
                                   pair.second.contains(word);
                        });
                    if (!kept) {
                        refused = refused || named;
                        continue;
                    }
                    // P3c: a link that remembers cards seeds its trigger's chain with them as `Remembered` (the server
                    // reads the entry's set when the offer resolves), so only the other word, or a remembered player,
                    // stays refused when the chain names the set.
                    const bool chainNames = linkKeeps && chainMentionsRemembered(trigger, svars, word);
                    // FX-S4-PARTS: a chain that names the set as a player reads the player a player part
                    // remembered; the cards are still the only thing a card read may name.
                    const bool chainReadsPlayer = chainNames && word == QLatin1String("Remembered") &&
                                                  spec.remembersPlayer && chainReadsRememberedPlayer(trigger, svars);
                    const bool chainReads = chainNames && word == QLatin1String("Remembered") && spec.remembersCards;
                    chainReadsRemembered = chainReadsRemembered || chainReads;
                    chainReadsPlayers = chainReadsPlayers || chainReadsPlayer;
                    refused = refused || (chainNames && !chainReads && !chainReadsPlayer);
                    if (!named) {
                        continue;
                    }
                    // Every param that names the set must be one the event's subject is judged by, and say it only
                    // as `IsRemembered`. A Phase trigger reads a remembered player, any other trigger a card.
                    mentions = true;
                    mentionsRemembered = mentionsRemembered || word == QLatin1String("Remembered");
                    badMention = badMention ||
                                 std::any_of(trigger.params.cbegin(), trigger.params.cend(), [&](const auto &pair) {
                                     return pair.first != QLatin1String("TriggerDescription") &&
                                            pair.second.contains(word) &&
                                            (!keys.contains(pair.first) || !onlyIsRemembered(pair.second, word));
                                 });
                }
                if (mentions) {
                    // A Phase trigger reads a remembered player; every other mode reads a remembered card. An
                    // imprinted set is always cards (ImprintCards$ keeps no player), so a mode that names only
                    // `IsImprinted` reads what the link keeps; only a `IsRemembered` read needs remembered cards.
                    // A Phase trigger on the player who controls a remembered card reads the cards the link keeps.
                    const TriggerSpec::PlayerFilter phaseWho = TriggerSpec::parse(trigger).player;
                    const bool readsCards = phaseWho == TriggerSpec::PlayerFilter::ControlsRememberedCard ||
                                            phaseWho == TriggerSpec::PlayerFilter::ControlsRememberedCreature;
                    const bool readsPlayer = trigger.api == QLatin1String("Phase") && !readsCards;
                    // t8-931: a combat DamageDone trigger whose victim is exactly `Player.IsRemembered` reads the
                    // player the link remembered (Great Train Heist: a targeted opponent); the server matches the
                    // damaged player against the effect's remembered players.
                    const bool readsDamagedPlayer =
                        trigger.api == QLatin1String("DamageDone") && mentionsRemembered &&
                        trigger.param(QStringLiteral("CombatDamage")).trimmed() == QLatin1String("True") &&
                        trigger.param(QStringLiteral("ValidTarget")).trimmed() ==
                            QLatin1String("Player.IsRemembered") &&
                        !trigger.param(QStringLiteral("ValidSource")).contains(QLatin1String("Remembered"));
                    const bool keepsWhatItReads = readsPlayer || readsDamagedPlayer
                                                      ? spec.remembersPlayer
                                                      : (!mentionsRemembered || spec.remembersCards);
                    refused = refused || !keepsWhatItReads || !marksRememberedSubject(trigger.api) || badMention;
                    if (trigger.api == QLatin1String("ChangesZone")) {
                        // Only leaving the battlefield. A remembered source would take the effect with it, and a
                        // static or replacement would need the set pruned as the card leaves.
                        // T7-025: an exclusion (`Creature.!IsRemembered`) leaves the set out instead of watching it,
                        // so the effect need not end with the remembered source.
                        const bool excludesRemembered = onlyExcludes(trigger, QStringLiteral("Remembered"));
                        // t8-934 (Ugin, the Ineffable): a `MayLookAt$ You` look at the remembered cards is no rules
                        // effect, so the set pruned as a card leaves exile needs no static rework.
                        bool onlyLookStatics =
                            link.has(QStringLiteral("StaticAbilities")) &&
                            link.param(QStringLiteral("ForgetOnMoved")).trimmed() == QLatin1String("Exile");
                        for (const QString &name : link.param(QStringLiteral("StaticAbilities"))
                                                       .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                            const ScriptAbility staticLine = ScriptAbility::parse(svars.value(name.trimmed()));
                            const LookTopStatic look = LookTopStatic::parse(staticLine);
                            onlyLookStatics =
                                onlyLookStatics && look.present && look.isSupported() &&
                                look.show == LookTopStatic::Show::Look &&
                                staticLine.param(QStringLiteral("AffectedZone")).trimmed() == QLatin1String("Exile") &&
                                staticLine.param(QStringLiteral("Affected")).trimmed() ==
                                    QLatin1String("Card.IsRemembered");
                        }
                        // A `Static$` "when this leaves" trigger on the imprinted source alone: the entry
                        // outlives its source, and the server marks the imprinted card as it leaves.
                        const bool staticSourceLeaves =
                            !mentionsRemembered && trigger.param(QStringLiteral("Static")) == QLatin1String("True");
                        refused = refused ||
                                  trigger.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Battlefield") ||
                                  (!excludesRemembered &&
                                   (spec.rememberObjects == QLatin1String("Self") ||
                                    (spec.imprintObjects == QLatin1String("Self") && !staticSourceLeaves) ||
                                    ((link.has(QStringLiteral("ExileOnMoved")) ||
                                      link.has(QStringLiteral("ForgetOnMoved"))) &&
                                     ((link.has(QStringLiteral("StaticAbilities")) && !onlyLookStatics) ||
                                      link.has(QStringLiteral("ReplacementEffects"))))));
                        // t8-934: a trigger on the imprinted token alone does not read the remembered card as it
                        // leaves exile, so the set is pruned then (the look permission lapses with it).
                        const bool prunesSet = onlyLookStatics && !mentionsRemembered;
                        spec.watchesLeaving = spec.watchesLeaving || (!excludesRemembered && !prunesSet);
                    }
                }
                if (refused) {
                    spec.reasons.append(QStringLiteral("trigger:remembered"));
                }
                if (!trigger.isValid() || trigger.kind != QLatin1String("Mode")) {
                    spec.reasons.append(QStringLiteral("trigger:unparsed"));
                    continue;
                }
                // The effect watches from the command zone (effectTriggerLine drops that zone); any zone other than the
                // battlefield names a card the effect object never is, so the trigger stays manual whatever its mode
                // accepts on a printed card.
                for (const QString &zone :
                     trigger.param(QStringLiteral("TriggerZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    if (zone.trimmed() != QLatin1String("Battlefield") && zone.trimmed() != QLatin1String("Command")) {
                        spec.reasons.append(QStringLiteral("trigger-zone:TriggerZones.") + zone.trimmed());
                    }
                }
                spec.reasons.append(checkEffectTriggerLine(scratch, trigger,
                                                           effectTriggerRemembers(svars.value(triggerName)) ||
                                                               chainReadsRemembered || chainReadsPlayers));
                spec.triggers.append(triggerName);
            }
        }
    }
    // A boon is one trigger that fires once: with none (or several) the removal after it has no one moment.
    if (spec.boon && spec.triggers.size() != 1) {
        spec.reasons.append(QStringLiteral("param:Effect.Boon"));
    }

    int untapLines = 0; // C4: the Untap lines among the replacements
    // ReplacementEffects$: each named SVar is a replacement line. Only a global graveyard redirect, Moved body,
    // remembered enter-with-counters, enter-(un)tapped line or token-amount line (the shapes the server applies for
    // an effect) is run; any other event or shape keeps the link manual.
    if (link.has(QStringLiteral("ReplacementEffects"))) {
        const QStringList names =
            link.param(QStringLiteral("ReplacementEffects")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        CardFace scratch;
        scratch.svars = svars;
        // A ProduceMana line this Effect holds (Harvest Mage) is read as the Effect's, not as a Vanguard card's own.
        scratch.abilities.append(link);
        bool chosenShield = false;
        bool amountShield = false;
        bool targetShield = false;      // t8-459: a once-only shield on the link's target
        bool splitToRemembered = false; // t8-919: the line sends part of the damage to the link's remembered target
        if (names.isEmpty() || names.size() > 8) {
            spec.reasons.append(QStringLiteral("replacement:count"));
        }
        for (const QString &raw : names) {
            const QString name = raw.trimmed();
            if (name.isEmpty() || name.contains(QLatin1Char(' ')) || spec.replacements.contains(name)) {
                spec.reasons.append(QStringLiteral("replacement:count"));
                continue;
            }
            if (!svars.contains(name)) {
                spec.reasons.append(QStringLiteral("svar-missing:") + name);
                continue;
            }
            const EffectReplacementLine read = effectReplacementLine(svars.value(name), svars);
            const ScriptAbility &line = read.line;
            if (!counterShieldSelector(line).source.isEmpty()) {
                // "Spells you control can't be countered": the server keeps the line and applies it when a Counter
                // resolves (counterShieldMatch), judging its condition and ValidCause$ then.
                spec.replacements.append(name);
                continue;
            }
            // A prevention line's `ValidSource$` / `ValidTarget$`, a Moved line's `ValidCard$` / `ValidLKI$`, or a
            // redirect destination naming `Remembered` reads the set; anything else naming it keeps the line
            // manual. The destination counts as a read whatever the body's own support: the body keeps its reason.
            const ReplacementSpec preParsed = line.isValid() && line.kind == QLatin1String("Event")
                                                  ? ReplacementSpec::parse(scratch, line)
                                                  : ReplacementSpec();
            const bool redirectsToRemembered =
                line.param(QStringLiteral("DamageTarget")).trimmed() == QLatin1String("Remembered");
            const bool rememberedRedirect = preParsed.kind == ReplacementSpec::DamageBodyLine &&
                                            preParsed.damageBody.api == ReplacementSpec::DamageBody::Redirect &&
                                            preParsed.damageBody.redirectTo == ReplacementSpec::DamageBody::Remembered;
            // T8-402: a redirect to the damage source's controller (Mirror Strike, Reverberation) is planned when
            // the source is the set the Effect remembers: the server reads that player from the damage itself.
            const bool sourceControllerRedirect =
                preParsed.kind == ReplacementSpec::DamageBodyLine &&
                preParsed.damageBody.api == ReplacementSpec::DamageBody::Redirect &&
                preParsed.damageBody.redirectTo == ReplacementSpec::DamageBody::SourceController &&
                read.sourceRemembered;
            // t8-627: a redirect to the Effect's own card (`DamageTarget$ EffectSource`) or to its controller
            // (`DamageTarget$ You`): Daughter of Autumn, Vassal's Duty, Sivvi's Valor, Kjeldoran Royal Guard. The
            // server plans the body with the Effect's card as the holder; the line's own filters judge the damage.
            const QString redirectWhere = line.param(QStringLiteral("DamageTarget")).trimmed();
            const bool ownerRedirect = preParsed.kind == ReplacementSpec::DamageBodyLine &&
                                       preParsed.damageBody.api == ReplacementSpec::DamageBody::Redirect &&
                                       ((preParsed.damageBody.redirectTo == ReplacementSpec::DamageBody::Holder &&
                                         redirectWhere == QLatin1String("EffectSource")) ||
                                        (preParsed.damageBody.redirectTo == ReplacementSpec::DamageBody::Controller &&
                                         redirectWhere == QLatin1String("You")));
            // S5c: an Untap line may hold the remembered player's step (`Player.IsRemembered`, Blinding Beam); the
            // step is the only place that names the set.
            const bool rememberedPlayerStep = line.api == QLatin1String("Untap") &&
                                              line.param(QStringLiteral("ValidStepTurnToController")).trimmed() ==
                                                  QLatin1String("Player.IsRemembered");
            const bool readsRemembered = read.sourceRemembered || read.targetRemembered || read.cardRemembered ||
                                         redirectsToRemembered || rememberedPlayerStep || read.sourceNotRemembered ||
                                         read.sourceControllerRemembered || read.targetOrControllerRemembered;
            const bool otherRemembered = std::any_of(line.params.cbegin(), line.params.cend(), [&](const auto &pair) {
                const bool readCardKey = read.cardRemembered && (pair.first == QLatin1String("ValidCard") ||
                                                                 pair.first == QLatin1String("ValidLKI") ||
                                                                 pair.first == QLatin1String("ValidLKICard"));
                // t8-487: a body rewritten into the Redirect Remembered form names the set there; the server plans it.
                const bool readBodyKey = rememberedRedirect && pair.first == QLatin1String("ReplaceWith");
                return pair.first != QLatin1String("Description") && !readCardKey && !readBodyKey &&
                       !(redirectsToRemembered && pair.first == QLatin1String("DamageTarget")) &&
                       !(rememberedPlayerStep && pair.first == QLatin1String("ValidStepTurnToController")) &&
                       pair.second.contains(QLatin1String("Remembered"));
            });
            // CE5: a `Prevent$ True` line may read the imprinted cards as `IsImprinted` (stripped by
            // effectReplacementLine, like the remembered ones); any other mention of `Imprinted` (a redirect target,
            // a condition) keeps the line manual, as does reading a set the link doesn't keep.
            if (read.sourceChosen) {
                if (spec.imprintObjects.isEmpty() && !link.has(QStringLiteral("ImprintCards"))) {
                    spec.imprintObjects = QStringLiteral("ChosenCard"); // the handler gathers the ChooseSource pick
                } else {
                    spec.reasons.append(QStringLiteral("replacement:chosen-source-imprint"));
                }
            }
            const bool readsImprinted = read.sourceImprinted || read.targetImprinted;
            const bool otherImprinted = std::any_of(line.params.cbegin(), line.params.cend(), [](const auto &pair) {
                return pair.first != QLatin1String("Description") && pair.second.contains(QLatin1String("Imprinted"));
            });
            if (otherImprinted || (readsImprinted && spec.imprintObjects.isEmpty())) {
                spec.reasons.append(QStringLiteral("replacement:imprinted"));
            }
            // A life-gain prevention over the remembered players: the server checks the gaining player against the
            // players the Effect remembered, so the link has to remember some.
            const bool rememberedGainPrevention = read.playerRemembered &&
                                                  preParsed.kind == ReplacementSpec::LifeGainAmountLine &&
                                                  preParsed.lifeGain.prevent && spec.remembersPlayer;
            // S5b: a remembered player is a held set too (`RememberObjects$ Targeted` on a player target).
            const bool hasCards = link.has(QStringLiteral("RememberObjects"));
            // A set the link keeps may serve its trigger, static, lifetime (`ExileOnMoved` / `ForgetOnMoved`) or an
            // earlier link: a replacement line that does not name it is no reason to refuse.
            if (otherRemembered || (readsRemembered && !hasCards)) {
                spec.reasons.append(QStringLiteral("replacement:remembered"));
            }
            if (!line.isValid() || line.kind != QLatin1String("Event")) {
                spec.reasons.append(QStringLiteral("replacement:unparsed"));
                continue;
            }
            // C4: an Untap line reading the remembered cards ("that creature doesn't untap during its controller's
            // untap step"): the server holds the matching tapped permanents through the step (untapRestrictedCards).
            if (line.api == QLatin1String("Untap")) {
                ReplacementSpec::UntapBlock block;
                if (!ReplacementSpec::parseEffectUntapBlock(line, block) || (block.rememberedCards && !hasCards) ||
                    (block.rememberedPlayer && !hasCards) ||
                    (!block.rememberedCards && !block.rememberedPlayer &&
                     link.has(QStringLiteral("RememberObjects")))) {
                    spec.reasons.append(QStringLiteral("replacement:Untap"));
                    continue;
                }
                ++untapLines;
                spec.replacements.append(name);
                continue;
            }
            const ReplacementSpec parsed = ReplacementSpec::parse(scratch, line);
            // D3: a once-only Draw body (self-exile tail) whose links the draw gate can run is kept: the gate plans
            // the body and retires the Effect after it.
            const bool onceOnlyDrawBody = read.retiresEffect && parsed.runChain &&
                                          (parsed.events & ReplacementSpec::DrawEvent) && parsed.bodySupported(scratch);
            // t8-483: an Effect-held DamageDone chain body the damage chain planner can run (Soul Echo's
            // "remove an echo counter instead"). bodySupported() is true for every redirect, so only a chain counts
            // here; the redirects the server applies are the two forms checked below.
            const bool heldDamageBody = parsed.kind == ReplacementSpec::DamageBodyLine &&
                                        parsed.damageBody.api == ReplacementSpec::DamageBody::Chain &&
                                        parsed.bodySupported(scratch);
            // A once-only move body ends its whole Effect, after one card: it must be the only thing the Effect holds
            // and its subject the remembered card.
            if (read.retiresEffect && parsed.kind == ReplacementSpec::MoveBodyLine &&
                (!read.cardRemembered || link.has(QStringLiteral("StaticAbilities")) ||
                 link.has(QStringLiteral("Triggers")) || link.has(QStringLiteral("Abilities")) ||
                 link.param(QStringLiteral("ReplacementEffects")).trimmed() != name)) {
                spec.reasons.append(QStringLiteral("replacement:once-only-move"));
                continue;
            }
            // t8-832: a once-only GameLoss body the loss planner can run (Nira, Stunning Reversal).
            const bool onceOnlyGameLossBody = read.retiresEffect && parsed.runChain &&
                                              (parsed.events & ReplacementSpec::GameLossEvent) &&
                                              parsed.bodySupported(scratch);
            if (onceOnlyDrawBody || heldDamageBody || onceOnlyGameLossBody) {
                // kept below
            } else if (parsed.prevention.present) {
                if (!parsed.prevention.supported()) {
                    spec.reasons.append(QStringLiteral("replacement:") + parsed.prevention.reasons.first());
                    continue;
                }
                // RX1: a chosen-source shield on a card victim reads only the cards the link imprinted. t8-459: or
                // the one target the link remembers (`RememberObjects$ Targeted`), where the shield then sits.
                const bool onTarget =
                    read.targetRemembered && !read.targetImprinted &&
                    link.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("Targeted") &&
                    link.has(QStringLiteral("ValidTgts"));
                targetShield =
                    targetShield || (parsed.prevention.chosenSource && parsed.prevention.hasTargetCard && onTarget);
                if (parsed.prevention.chosenSource && parsed.prevention.hasTargetCard && !onTarget &&
                    (!read.targetImprinted || read.targetRemembered)) {
                    spec.reasons.append(QStringLiteral("replacement:prevent:ValidTarget"));
                    continue;
                }
            } else if (parsed.kind == ReplacementSpec::ManaProduceLine && parsed.manaProduce.replacesMana()) {
                // MANA-PRODUCE-REPLACE: the mana path gathers Effect-held ProduceMana lines and applies the body
                // (server_mana.cpp manareplace::gather). A line that needs a colour choice stays manual below.
            } else if ((parsed.kind != ReplacementSpec::GraveyardRedirect &&
                        parsed.kind != ReplacementSpec::MoveBodyLine &&
                        parsed.kind != ReplacementSpec::RememberedEntersWithCounters &&
                        parsed.kind != ReplacementSpec::EntersTappedLine &&
                        parsed.kind != ReplacementSpec::EntersUntappedLine &&
                        parsed.kind != ReplacementSpec::GameLossShieldLine &&
                        parsed.kind != ReplacementSpec::GameWinShieldLine &&
                        parsed.kind != ReplacementSpec::LifeReducedLine &&
                        parsed.kind != ReplacementSpec::TokenAmountLine &&
                        parsed.kind != ReplacementSpec::DamageAmountLine && !rememberedGainPrevention &&
                        !rememberedRedirect && !sourceControllerRedirect && !ownerRedirect) ||
                       (parsed.kind == ReplacementSpec::GraveyardRedirect && parsed.redirect.selfOnly) ||
                       (parsed.kind == ReplacementSpec::MoveBodyLine && parsed.moveBody.selfOnly)) {
                spec.reasons.append(parsed.reason());
                continue;
            }
            spec.replacements.append(name);
            splitToRemembered =
                splitToRemembered || (parsed.kind == ReplacementSpec::DamageBodyLine && parsed.damageBody.split > 0 &&
                                      parsed.damageBody.redirectTo == ReplacementSpec::DamageBody::Remembered);
            chosenShield = chosenShield || parsed.prevention.chosenSource;
            amountShield = amountShield || parsed.prevention.shieldAmount > 0;
        }
        // CHOOSESOURCE-PREVENT: such a line becomes a shield, not a stored replacement: it can't share the link with
        // anything else, and it lasts the turn (the shield is an end-of-turn buff).
        // An amount shield sits on the one target the link remembers; any other shield remembers nothing new.
        const QString kept = link.param(QStringLiteral("RememberObjects")).trimmed();
        const bool rememberObjectsOk =
            amountShield || targetShield
                ? kept == QLatin1String("Targeted") && link.has(QStringLiteral("ValidTgts"))
                : !link.has(QStringLiteral("RememberObjects")) || kept == QLatin1String("Remembered");
        // t8-459: `ValidTgts$ Any` beside `ExileOnMoved$ Battlefield` (Martyr's Cause): the shield sits on the target
        // object or player and no Effect outlives it, so there is nothing for the leave watch to end.
        if (targetShield && rememberedTarget.hasCards && rememberedTarget.unsupported.isEmpty() &&
            link.param(QStringLiteral("ExileOnMoved")).trimmed() == QLatin1String("Battlefield")) {
            settle(spec.reasons, RefusalReason::fromLegacy(QStringLiteral("valid:Player")));
        }
        // t8-919: `ValidTgts$ Any` beside `ExileOnMoved$ Battlefield` (Zhalfirin Crusader): the line moves damage
        // from the host to the remembered target, a creature or a player. A creature that leaves ends the Effect; a
        // player has no card to watch, and the Effect still ends with its host.
        if (splitToRemembered && rememberedTarget.hasCards && rememberedTarget.unsupported.isEmpty() &&
            link.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("Targeted") &&
            link.param(QStringLiteral("ExileOnMoved")).trimmed() == QLatin1String("Battlefield")) {
            settle(spec.reasons, RefusalReason::fromLegacy(QStringLiteral("valid:Player")));
        }
        if (chosenShield &&
            (spec.replacements.size() != 1 || link.has(QStringLiteral("StaticAbilities")) ||
             link.has(QStringLiteral("Triggers")) || !rememberObjectsOk || link.has(QStringLiteral("Duration")))) {
            spec.reasons.append(QStringLiteral("replacement:chosen-source-shape"));
        }
    }

    const QString duration = link.param(QStringLiteral("Duration")).trimmed();
    if (duration == QLatin1String("Permanent")) {
        spec.permanent = true; // an emblem: the statics, triggers and replacements stay for the rest of the game
    } else if (duration == QLatin1String("UntilYourNextTurn")) {
        spec.untilNextTurn = true; // lapses when its controller's next turn begins (their untap)
    } else if (duration == QLatin1String("UntilTheEndOfYourNextTurn") ||
               duration == QLatin1String("UntilEndOfYourNextTurn")) {
        spec.untilEndOfNextTurn = true; // lasts through its owner's next turn: untilEndOfTurnOf, or a stored permission
    } else if (duration == QLatin1String("UntilYourNextUpkeep")) {
        spec.untilNextUpkeep = true;
    } else if (duration == QLatin1String("UntilTargetedUntaps")) {
        spec.untilTargetedUntaps = true; // read with the remembered cards: checked below
    } else if (duration == QLatin1String("ThisTurnAndNextTurn")) {
        spec.thisTurnAndNextTurn = true; // a stored permission has no such lapse: checked below
    } else if (duration == QLatin1String("UntilTheEndOfYourNextUntap")) {
        spec.untilEndOfNextUntap = true; // only an Untap hold can end this early: checked below
    } else if (duration == QLatin1String("UntilYourNextEndStep")) {
        // Only a play permission can end this late: the guards below keep the reason for anything else.
    } else if (duration == QLatin1String("UntilEndOfCombat")) {
        spec.untilEndOfCombat = true; // dropped as the game leaves the combat phase, or at end of turn without one
    } else if (duration == QLatin1String("UntilEndOfCombatYourNextTurn")) {
        spec.untilEndOfCombatNextTurn = true; // only a play permission can end at that combat: checked below
    } else if (duration == QLatin1String("UntilHostLeavesPlayOrEOT")) {
        spec.untilHostLeaves = true; // an end-of-turn effect that also ends with its source: see EffectStatic
    } else if (duration == QLatin1String("UntilHostLeavesPlayOrEndOfCombat")) {
        // Both ends at once: the host guard of UntilHostLeavesPlayOrEOT plus the end-of-combat lapse.
        spec.untilHostLeaves = true;
        spec.untilEndOfCombat = true;
    } else if (duration == QLatin1String("AsLongAsControl")) {
        spec.whileControlled = true; // tied to its source: a play permission, or an entry that lapses with the source
    } else if (duration == QLatin1String("UntilUntaps")) {
        spec.untilUntaps = true; // lapses when the source untaps or leaves: checked against play permissions below
    } else if (duration == QLatin1String("AsLongAsInPlay") || duration == QLatin1String("UntilHostLeavesPlay")) {
        spec.asLongAsInPlay = true; // lapses when the source leaves the battlefield
    } else if (!endOfTurnDuration(duration)) {
        spec.reasons.append(QStringLiteral("duration:") + duration);
    }

    const QString named = link.param(QStringLiteral("StaticAbilities")).trimmed();
    if (named.isEmpty() && (link.has(QStringLiteral("Triggers")) || link.has(QStringLiteral("ReplacementEffects")) ||
                            link.has(QStringLiteral("Abilities")))) {
        // A link without statics is judged by its triggers, replacements and carried abilities alone: their reasons
        // say what is missing, so `static:count` is not added on top.
        settle(spec.reasons, RefusalReason::fromLegacy(QString()));
        if (spec.triggers.isEmpty() && spec.replacements.isEmpty() && spec.effectAbilities.isEmpty() &&
            spec.reasons.isEmpty()) {
            spec.reasons.append(QStringLiteral("replacement:unparsed"));
        }
        if (spec.untilEndOfNextUntap &&
            (untapLines == 0 || untapLines != spec.replacements.size() || !spec.triggers.isEmpty())) {
            spec.reasons.append(QStringLiteral("duration:UntilTheEndOfYourNextUntap")); // only an Untap hold ends there
        }
        if (untapLines > 0 && spec.untilNextTurn) {
            spec.reasons.append(QStringLiteral("duration:UntilYourNextTurn")); // lapses before that untap step holds
        }
        if (duration == QLatin1String("UntilYourNextEndStep")) {
            spec.reasons.append(QStringLiteral("duration:UntilYourNextEndStep")); // no trigger or replacement lasts so
        }
        if (spec.untilEndOfCombatNextTurn) {
            spec.reasons.append(QStringLiteral("duration:UntilEndOfCombatYourNextTurn")); // nor to that combat
        }
        spec.reasons.removeDuplicates();
        return spec;
    }
    // One or several statics, comma separated; the effect runs only when every one of them is evaluable.
    const QStringList staticNames = named.split(QLatin1Char(','), Qt::SkipEmptyParts);
    // An emblem may hold a dozen clauses in one link; the entry keeps them all, so the cap only guards a runaway
    // script, not a server limit.
    constexpr int kMaxEffectStatics = 32;
    if (staticNames.isEmpty() || staticNames.size() > kMaxEffectStatics) {
        spec.reasons.append(QStringLiteral("static:count"));
        return spec;
    }
    for (const QString &raw : staticNames) {
        const QString name = raw.trimmed();
        if (name.isEmpty() || name.contains(QLatin1Char(' ')) || spec.statics.contains(name)) {
            spec.reasons.append(QStringLiteral("static:count"));
            continue;
        }
        if (!svars.contains(name)) {
            spec.reasons.append(QStringLiteral("svar-missing:") + name);
            continue;
        }
        const ScriptAbility ability = effectStaticLine(svars.value(name));
        if (!ability.isValid() || ability.kind != QLatin1String("Mode")) {
            spec.reasons.append(QStringLiteral("static:unparsed"));
            continue;
        }
        spec.statics.append(name);
        spec.abilities.append(ability);
        const QString &staticSvar = svars.value(name);
        // R3a1: `Caster$ Player.IsRemembered` on a CantBeCast (or `Activator$ Player.IsRemembered` on a
        // CantBeActivated) reads the players this link remembered.
        const CastRestrictionStatic castReader = CastRestrictionStatic::parse(ability);
        bool readsRememberedPlayer =
            spec.remembersPlayer && castReader.rememberedCaster && staticSvar.count(QLatin1String("IsRemembered")) == 1;
        // A combat static reads the remembered player too: `Target$ Player.IsRemembered`, `MustAttack$ ...
        // Player.IsRemembered`, `Permanent.RememberedPlayerCtrl` (rewritten to `ControlledBy Remembered`).
        if (spec.remembersPlayer) {
            for (const auto &[key, value] : ability.params) {
                readsRememberedPlayer =
                    readsRememberedPlayer ||
                    (key != QLatin1String("Description") && (value.contains(QLatin1String("Player.IsRemembered")) ||
                                                             value.contains(QLatin1String("RememberedPlayerCtrl")) ||
                                                             value.contains(QLatin1String("ControlledBy Remembered"))));
            }
        }
        // t8-231 p2: `Activator$ Player.IsRemembered` on a ReduceCost/RaiseCost reads the remembered players. A link
        // with no ValidTgts of its own remembers its parent's target (Will Kenrith's Draw target); whether that is a
        // player is only known at resolve, where the handler refuses a card target.
        const QString staticMode = ability.param(QStringLiteral("Mode"));
        if ((staticMode == QLatin1String("ReduceCost") || staticMode == QLatin1String("RaiseCost")) &&
            ability.param(QStringLiteral("Activator")).trimmed() == QLatin1String("Player.IsRemembered") &&
            staticSvar.count(QLatin1String("IsRemembered")) == 1 &&
            (spec.remembersPlayer ||
             (spec.remembersParentTarget && spec.rememberObjects == QLatin1String("Targeted")))) {
            readsRememberedPlayer = true;
        }
        if ((staticSvar.contains(QLatin1String("IsRemembered")) ||
             staticSvar.contains(QLatin1String("ExiledWithSource"))) &&
            !readsRememberedPlayer && !spec.remembersCards) {
            spec.reasons.append(QStringLiteral("static:remembered")); // reads a remembered card this link never made
        }
        if (staticSvar.contains(QLatin1String("Imprinted")) &&
            (spec.imprintObjects.isEmpty() || !onlyIsRemembered(staticSvar, QStringLiteral("Imprinted")))) {
            spec.reasons.append(QStringLiteral("static:imprinted")); // reads an imprint this link never made
        }
        if ((staticSvar.contains(QLatin1String("ControlledBy Remembered")) ||
             staticSvar.contains(QLatin1String("RememberedPlayerCtrl"))) &&
            !spec.remembersPlayer) {
            spec.reasons.append(QStringLiteral("static:remembered")); // reads a remembered player this link never made
        }
        // IMPULSE: `MayPlay$ True` on the remembered cards (impulse draw). Advisory: it becomes a stored play
        // permission.
        const PlayPermissionStatic permission = PlayPermissionStatic::parse(ability);
        if (permission.present) {
            for (const QString &reason : permission.reasons) {
                spec.reasons.append(QStringLiteral("static:MayPlay:") +
                                    reason); // price, limit and condition variants stay manual
            }
            // A price-only line grants no right to play, so there is nothing to store or list: the price is paid by
            // hand, as for the same line on a card. One that names remembered cards, or adds flash (no listed
            // permission carries it here), has no such reading.
            if (permission.costOnly &&
                (permission.withFlash ||
                 ability.param(QStringLiteral("Affected")).contains(QLatin1String("IsRemembered")) ||
                 ability.param(QStringLiteral("Affected")).contains(QLatin1String("ExiledWithSource")))) {
                spec.reasons.append(QStringLiteral("static:MayPlay:effect-cost-only"));
            }
            // The gate is judged each time the permissions are listed, from the table alone: one that reads the
            // source of the effect, the remembered cards or the target can't be, so it stays manual.
            if (permission.condition.conditional && !gateReadsTableOnly(ability, permission.condition, svars)) {
                spec.reasons.append(QStringLiteral("static:MayPlay:effect-condition"));
            }
            // `ExiledWithSource` names the same remembered cards, from the exiling source's point of view.
            const QString affectedParam = ability.param(QStringLiteral("Affected"));
            const bool namesRemembered = affectedParam.contains(QLatin1String("IsRemembered")) ||
                                         affectedParam.contains(QLatin1String("ExiledWithSource"));
            // A stored grant has no top card to follow; the live form reads the top of the library each time.
            if (permission.zone == QLatin1String("Library") && namesRemembered) {
                spec.reasons.append(QStringLiteral("static:MayPlay:effect-library"));
            }
            // `MayPlayPlayer$ ActivePlayer` follows whose turn it is and `Player` names every player: only the live
            // form can list those per player each time, not one stored grant.
            if (namesRemembered && (permission.who == PlayPermissionStatic::Who::ActivePlayer ||
                                    permission.who == PlayPermissionStatic::Who::AnyPlayer)) {
                spec.reasons.append(QStringLiteral("static:MayPlay:effect-player"));
            }
            if (!namesRemembered) {
                // MAYPLAY-LIVE: a selector over a whole zone ("you may play cards from your graveyard this turn").
                // It is no stored grant: the static stays among the effect's statics and the server lists its
                // permissions from the board each time, so a card that arrives later is covered and the duration,
                // pruning and undo are the effect's own (server_play_permissions.cpp addEffectPermissions).
                continue;
            }
            if (spec.rememberObjects.isEmpty()) {
                spec.reasons.append(QStringLiteral("static:MayPlay:not-remembered")); // nothing this link remembers
            }
            spec.mayPlay.append(name);
            continue;
        }
        // MAYLOOKAT-EFFECT: `MayLookAt$` hosted by an Effect (a look at the cards it exiled, or at face-down
        // permanents). Read by serverrules::applyTopCardStatics beside the printed statics. A look the server
        // cannot show (a hand, a shared look at hidden exile) stays manual with the look's own reason.
        const LookTopStatic look = LookTopStatic::parse(ability);
        if (look.present) {
            if (look.isSupported()) {
                continue;
            }
            spec.reasons.append(QStringLiteral("static:MayLookAt"));
            for (const QString &why : look.reasons) {
                spec.reasons.append(QStringLiteral("static:MayLookAt:") + why);
            }
            continue;
        }
        if (!CostModifier::castAffinityOf(ability).isEmpty()) {
            spec.castKeywords.append(name);
            continue;
        }
        // CAST-FLASH-EFFECT: `Mode$ CastWithFlash` for spells and loyalty abilities, read by
        // serverrules::castTimingRefusal and serverrules::activationHasFlash.
        if (ability.api == QLatin1String("CastWithFlash")) {
            const CastRestrictionStatic flash = CastRestrictionStatic::parse(ability);
            // AffectedZone$ is not read for flash (the timing is the same from every zone), so a line whose only
            // unread part is that zone list is still usable (Winding Canyons names Exile..Command).
            const bool zonesOnly = !flash.reasons.isEmpty() &&
                                   std::all_of(flash.reasons.cbegin(), flash.reasons.cend(), [](const QString &why) {
                                       return why.startsWith(QLatin1String("affected_zone:"));
                                   });
            if ((flash.isSupported() || (zonesOnly && flash.sa == CastRestrictionStatic::SaKind::Spell)) &&
                !flash.everyZone &&
                (flash.sa == CastRestrictionStatic::SaKind::Spell ||
                 flash.sa == CastRestrictionStatic::SaKind::Loyalty ||
                 flash.sa == CastRestrictionStatic::SaKind::Any)) {
                continue;
            }
            spec.reasons.append(QStringLiteral("static:flash"));
            continue;
        }
        // UNTAP-OTHER-EFFECT: `Mode$ UntapOtherPlayer` hosted by an Effect (an emblem's "untap all permanents you
        // control during each opponent's untap step"): the untap step reads it beside the printed statics.
        if (ability.api == QLatin1String("UntapOtherPlayer")) {
            const UntapOtherStatic untap = UntapOtherStatic::parse(ability);
            if (untap.isSupported()) {
                continue;
            }
            spec.reasons.append(QStringLiteral("static:mode.UntapOtherPlayer"));
            for (const QString &why : untap.reasons) {
                spec.reasons.append(QStringLiteral("static:UntapOtherPlayer:") + why);
            }
            continue;
        }
        // R3a1 CAST-RESTRICT-EFFECT: a `CantBeCast` / `CantBeActivated` / `NumLoyaltyAct` static hosted by an effect
        // ("players can't cast noncreature spells this turn", "that creature's activated abilities can't be
        // activated"), read by serverrules beside the printed statics. A form the printed reader can't take stays
        // manual here too; `EffectZone$` has no meaning in the command zone.
        if (ability.api == QLatin1String("CantBeCast") || ability.api == QLatin1String("CantBeActivated") ||
            ability.api == QLatin1String("NumLoyaltyAct")) {
            const CastRestrictionStatic cast = CastRestrictionStatic::forEffect(ability);
            const bool remembersItsPlayer = !cast.rememberedCaster || readsRememberedPlayer;
            if (cast.isSupported() && !cast.everyZone && !cast.commandZone &&
                !ability.has(QStringLiteral("EffectZone")) && remembersItsPlayer) {
                continue;
            }
            spec.reasons.append(QStringLiteral("static:mode.") + ability.api);
            for (const QString &why : cast.reasons) {
                spec.reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + why);
            }
            continue;
        }
        // IGNORE-PROTECTION-EFFECT: `Mode$ IgnoreHexproof | IgnoreShroud` hosted by an effect, read by
        // serverrules::ignoresTargetProtection on every targeting check. A remembered Activator$ needs the players
        // this link remembered.
        if (ability.api == QLatin1String("IgnoreHexproof") || ability.api == QLatin1String("IgnoreShroud")) {
            const IgnoreProtectionStatic ignore = IgnoreProtectionStatic::parse(ability);
            if (ignore.isSupported() && (!ignore.rememberedActivator || readsRememberedPlayer)) {
                continue;
            }
            spec.reasons.append(QStringLiteral("static:mode.") + ability.api);
            for (const QString &why : ignore.reasons) {
                spec.reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + why);
            }
            if (ignore.isSupported()) {
                spec.reasons.append(QStringLiteral("static:") + ability.api + QStringLiteral(":remembered"));
            }
            continue;
        }
        bool usable = false;
        bool anyReason = false;
        // CANT-TARGET-EFFECT: a `Mode$ CantTarget` static hosted by an effect ("spells can't target that creature this
        // turn"), read by serverrules::cantTarget on every targeting beside the board's. The condition is judged when
        // a target is chosen, so only a gate reading the table can be.
        if (ability.api == QLatin1String("CantTarget")) {
            const CantTargetStatic cantTarget = CantTargetStatic::parse(ability);
            if (cantTarget.isSupported() &&
                (!cantTarget.condition.conditional || gateReadsTableOnly(ability, cantTarget.condition, svars))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.CantTarget"));
                for (const QString &why : cantTarget.reasons) {
                    spec.reasons.append(QStringLiteral("static:CantTarget:") + why);
                }
                if (cantTarget.isSupported()) {
                    spec.reasons.append(QStringLiteral("static:CantTarget:condition"));
                }
                anyReason = true;
            }
            continue;
        }
        // CANT-ACTION-EFFECT: `CantSacrifice` / `CantPutCounter` / `IgnoreLegendRule` hosted by an effect. The readers
        // that judge a printed static visit an Effect's lines too (serverrules::anyStatic), so a form they can read is
        // carried; a gate is judged when the action happens, from the table only.
        if (ability.api == QLatin1String("CantSacrifice") || ability.api == QLatin1String("CantPutCounter") ||
            ability.api == QLatin1String("IgnoreLegendRule") || ability.api == QLatin1String("CantPhaseIn") ||
            ability.api == QLatin1String("CantPhaseOut")) {
            QStringList unread;
            StaticCondition condition;
            if (ability.api == QLatin1String("CantSacrifice")) {
                const CantSacrificeStatic cant = CantSacrificeStatic::parse(ability);
                unread = cant.reasons;
                condition = cant.condition;
            } else if (ability.api == QLatin1String("CantPutCounter")) {
                const CantPutCounterStatic cant = CantPutCounterStatic::parse(ability);
                unread = cant.reasons;
                condition = cant.condition;
            } else if (ability.api == QLatin1String("CantPhaseIn") || ability.api == QLatin1String("CantPhaseOut")) {
                const CantPhaseStatic cant = CantPhaseStatic::parse(ability);
                unread = cant.reasons;
                condition = cant.condition;
            } else {
                const IgnoreLegendRuleStatic legend = IgnoreLegendRuleStatic::parse(ability);
                unread = legend.reasons;
                condition = legend.condition;
            }
            if (unread.isEmpty() &&
                (!condition.conditional || gateReadsTableOnly(ability, condition, svars,
                                                              ability.api == QLatin1String("CantPhaseIn") ||
                                                                  ability.api == QLatin1String("CantPhaseOut")))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.") + ability.api);
                for (const QString &why : unread) {
                    spec.reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + why);
                }
                if (unread.isEmpty()) {
                    spec.reasons.append(QStringLiteral("static:") + ability.api + QStringLiteral(":condition"));
                }
                anyReason = true;
            }
            continue;
        }
        // UNSPENT-MANA-EFFECT: "you don't lose unspent mana as steps and phases end", read by
        // Server_Game::unspentManaFor from an Effect's statics too. Only the known shape is carried: a player word the
        // pool reader takes and a single colour (or none).
        if (ability.api == QLatin1String("UnspentMana")) {
            QStringList unread;
            for (const auto &[key, value] : ability.params) {
                if (key == QLatin1String("ValidPlayer")) {
                    if (value != QLatin1String("You") && value != QLatin1String("Player")) {
                        unread.append(QStringLiteral("ValidPlayer$ ") + value);
                    }
                } else if (key == QLatin1String("ManaType")) {
                    if (!isWubrgOrColorlessName(value)) {
                        unread.append(QStringLiteral("ManaType$ ") + value);
                    }
                } else if (key != QLatin1String("Mode") && key != QLatin1String("Secondary") &&
                           !key.startsWith(QLatin1String("AI")) && !key.endsWith(QLatin1String("Description"))) {
                    unread.append(key);
                }
            }
            if (unread.isEmpty()) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.UnspentMana"));
                for (const QString &why : unread) {
                    spec.reasons.append(QStringLiteral("static:UnspentMana:") + why);
                }
                anyReason = true;
            }
            continue;
        }
        // CANT-REGENERATE: `Mode$ CantRegenerate` hosted by an effect ("that creature can't be regenerated this
        // turn"), read by serverrules beside the printed statics. The selector judges the card that would
        // regenerate; the Effect supplies the remembered set.
        // COST-EFFECT: `Mode$ ReduceCost` / `RaiseCost` hosted by an effect ("the next spell you cast this turn costs
        // {2} less"). Priced by the server beside the printed statics (server_mana.cpp costChanges); judged by the
        // same reader, so a form a printed static can't take stays manual here too.
        if (CostModifier::isCostModifier(ability)) {
            for (const QString &reason : CostModifier::staticReasons(ability, svars)) {
                spec.reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
            }
            continue;
        }
        // CANT-REGENERATE: `Mode$ CantRegenerate` hosted by an effect ("that creature can't be regenerated this
        // turn"), read by serverrules beside the printed statics. The selector judges the card that would
        // regenerate; the Effect supplies the remembered set.
        if (ability.api == QLatin1String("CantRegenerate")) {
            const CantRegenerateStatic regenerate = CantRegenerateStatic::parse(ability);
            if (regenerate.isSupported() &&
                (!regenerate.condition.conditional || gateReadsTableOnly(ability, regenerate.condition, svars))) {
                usable = true;
            } else {
                for (const QString &why : regenerate.reasons) {
                    spec.reasons.append(QStringLiteral("static:CantRegenerate:") + why);
                }
                if (regenerate.isSupported()) {
                    spec.reasons.append(QStringLiteral("static:CantRegenerate:condition")); // not judged from the table
                }
                anyReason = true;
            }
        }
        // ATTACK-VIGILANCE: `Mode$ AttackVigilance` hosted by an effect ("attacking doesn't cause creatures you
        // control to tap this combat if EFFECTSOURCE is untapped"), read at the attack tap beside the printed
        // statics. The gate is judged there with the effect's source in hand, so `Card.EffectSource+untapped` is
        // readable; the selector picks the creatures.
        if (ability.api == QLatin1String("AttackVigilance")) {
            const ValidSelector affected = ValidSelector::parse(ability.param(QStringLiteral("ValidCard")));
            const StaticCondition condition = StaticCondition::parseParams(ability);
            const QStringList gateCauses = condition.isSupported() ? condition.unmeasurable(svars) : condition.reasons;
            bool shaped = affected.isSupported() && gateCauses.isEmpty();
            for (const auto &[key, value] : ability.params) {
                Q_UNUSED(value);
                shaped = shaped && (key == QLatin1String("Mode") || key == QLatin1String("ValidCard") ||
                                    key == QLatin1String("Secondary") || StaticCondition::isGateKey(key) ||
                                    key.startsWith(QLatin1String("AI")) || key.endsWith(QLatin1String("Description")));
            }
            if (shaped) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.AttackVigilance"));
                for (const QString &why : affected.unsupported) {
                    spec.reasons.append(QStringLiteral("static:AttackVigilance:valid:") + why);
                }
                for (const QString &why : gateCauses) {
                    spec.reasons.append(QStringLiteral("static:AttackVigilance:") + why);
                }
                anyReason = true;
            }
            continue;
        }
        const PtStatic pt = PtStatic::parse(ability, svars);
        // Additive and Set P/T are both applied by server_pt_statics to an Effect's statics (Set is layer 7b).
        if ((pt.kind == PtStatic::Additive || pt.kind == PtStatic::Set) && !pt.defining && pt.reasons.isEmpty()) {
            usable = true;
        } else if (pt.kind != PtStatic::None) {
            spec.reasons.append(QStringLiteral("static:pt"));
            anyReason = true;
        }
        // EFFECT-TYPES: `AddType$` (with `RemoveLandTypes$ True`) hosted by an effect. Read by
        // serverrules::typeGrantsOf beside the printed type grants. A gate and a chosen type are read there too (the
        // gate is measured on the board, `ChosenType` from the source's choice); a station count or a
        // source-relative `AffectedDefined` selector would read the effect's source card rather than a permanent, so
        // those stay manual.
        if (ability.has(QStringLiteral("AddType")) || TypeRemoval::isOn(ability)) {
            TypeGrant types = TypeGrant::parse(ability, svars);
            if (types.present && TypeGrant::removesLandTypesOf(ability)) {
                settle(types.unsupported,
                       RefusalReason::param(QStringLiteral("Continuous"),
                                            QStringLiteral("RemoveLandTypes"))); // the server runs it beside AddType
            }
            if (types.supported() && types.station == 0 && !ability.has(QStringLiteral("AffectedDefined"))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:types"));
                anyReason = true;
            }
        }
        // PLAYER-HEXPROOF: `Affected$ You | AddKeyword$ Hexproof|Shroud|Protection:...` is read by the server's
        // target-legality check for an Effect's statics too (server_cant_target.cpp playerKeywordRefusal).
        const PlayerKeywordStatic playerKeyword = PlayerKeywordStatic::parse(ability);
        const bool playerKeywordRead = playerKeyword.supported();
        const KeywordGrant grant = KeywordGrant::parse(ability, svars);
        if (grant.present) {
            QStringList grantReasons = grant.unsupported;
            if (playerKeywordRead) {
                // The `You` part of Affected$ is the player's, and the protection keywords are read above; the
                // permanent parts (a mixed `You,Creature.YouCtrl`) keep their own reasons.
                settle(grantReasons, RefusalReason::fromLegacy(QStringLiteral("valid:You")));
                settle(grantReasons, RefusalReason::fromLegacy(QStringLiteral("valid:Player")));
                settleIf(grantReasons, [](const QString &why) {
                    return why.startsWith(QLatin1String("keyword:Protection:")) ||
                           why == QLatin1String("keyword:Protection from everything");
                });
            }
            if (!grantReasons.isEmpty() || grant.keywords.isEmpty()) {
                spec.reasons.append(QStringLiteral("static:keyword"));
                for (const QString &why : grantReasons) {
                    spec.reasons.append(QStringLiteral("static:keyword:") + why);
                }
                anyReason = true;
            } else {
                usable = true;
            }
            for (const QString &why : grant.manualReasons) {
                const QString reason = QStringLiteral("static:keyword:") + why;
                if (!spec.manualReasons.contains(reason)) {
                    spec.manualReasons.append(reason);
                }
            }
        }
        if (ability.api == QLatin1String("AttackRestrict") || ability.api == QLatin1String("BlockRestrict")) {
            // ATTACK-RESTRICT / BLOCK-RESTRICT: the server caps attackers or blockers when they are declared,
            // judging a gate from the board (server_combat_restrictions).
            const QStringList why = ability.api == QLatin1String("AttackRestrict")
                                        ? AttackRestrict::parse(ability).reasons
                                        : BlockRestrict::parse(ability).reasons;
            if (why.isEmpty()) {
                usable = true;
            } else {
                for (const QString &reason : why) {
                    spec.reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
                }
                anyReason = true;
            }
            continue;
        }
        const CombatRestriction restriction = CombatRestriction::parse(ability);
        if (restriction.kind != CombatRestriction::None) {
            // A condition or an `UnlessDefender$` clause is read by the server when it declares the attack; it can be
            // judged here only when it reads the table and the defender, not the Effect's source or remembered cards.
            static const QRegularExpression needsMore(
                QStringLiteral("Self|Remembered|Imprinted|Chosen|Target|Triggered|EffectSource"));
            const bool unlessReadable = restriction.unlessDefender.isEmpty() ||
                                        !ability.param(QStringLiteral("UnlessDefender")).contains(needsMore);
            // A Declares* gate is judged by the declaration override with no face to read its SVars from, so a
            // conditional one never applies: it stays manual here.
            const bool gateReadable =
                !restriction.condition.conditional || (restriction.kind != CombatRestriction::Declares &&
                                                       gateReadsTableOnly(ability, restriction.condition, svars));
            // CAST-RESTRICT: a CantBeActivated part the server enforces is no longer manual (the standalone reader
            // below, with the Effect-hosted provider in server_cast_restrictions).
            QStringList manualModes = restriction.manualModes;
            if (manualModes.contains(QLatin1String("CantBeActivated"))) {
                const CastRestrictionStatic activation = CastRestrictionStatic::forEffect(ability);
                if (activation.kind == CastRestrictionStatic::CantBeActivated && activation.isSupported() &&
                    !activation.everyZone && !activation.commandZone && !ability.has(QStringLiteral("EffectZone"))) {
                    manualModes.removeAll(QLatin1String("CantBeActivated"));
                }
            }
            if (restriction.isSupported() && unlessReadable && gateReadable && manualModes.isEmpty()) {
                usable = true;
            } else if (!manualModes.isEmpty()) {
                for (const QString &mode : manualModes) {
                    spec.reasons.append(QStringLiteral("static:mode.") + mode); // COMBAT-RESTRICT-2: not enforced
                }
                anyReason = true;
            } else {
                spec.reasons.append(QStringLiteral("static:combat"));
                anyReason = true;
            }
        }
        if (const LifeStatic life = LifeStatic::parse(ability); life.supported()) {
            // CANT-CHANGE-LIFE: read by serverrules::canGainLife / canLoseLife. `Player.IsRemembered` is judged
            // against the players this link remembered.
            if (!life.rememberedPlayer || readsRememberedPlayer) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.") + ability.api);
                anyReason = true;
            }
        }
        if (const CantBecomeMonarchStatic monarch = CantBecomeMonarchStatic::parse(ability); monarch.present) {
            // CANT-BECOME-MONARCH: read by serverrules::canBecomeMonarch where the designation is given. A bare line
            // (no ValidPlayer$) stays manual.
            if (monarch.isSupported() && ability.has(QStringLiteral("ValidPlayer"))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:mode.CantBecomeMonarch"));
                anyReason = true;
            }
        }
        // CANT-PREVENT: read by effectsupport::damageCantBePrevented when the damage is dealt.
        if (const CantPreventStatic prevent = CantPreventStatic::parse(ability, &svars); prevent.present) {
            QStringList why = cantPreventEffectReasons(prevent, link, svars);
            if (prevent.affectedRemembered && !spec.remembersCards) {
                why.append(QStringLiteral("param:CantPreventDamage.Affected")); // nothing it could name is remembered
            }
            for (const QString &reason : why) {
                spec.reasons.append(QStringLiteral("static:CantPreventDamage:") + reason);
            }
            usable = why.isEmpty();
            anyReason = !usable;
        }
        // MANA-CONVERT: "until end of turn, you may spend white mana as though it were mana of any color". Read by the
        // server's boardSpendConversion from the effect statics; a line that takes ways to spend away, or names the
        // remembered cards, stays manual.
        if (const ManaConvertStatic convert = ManaConvertStatic::parse(ability); convert.present) {
            // A line about the remembered cards is read from the Effect's remembered set (boardSpendConversion).
            const bool namesRemembered =
                ability.param(QStringLiteral("ValidCard")).contains(QLatin1String("IsRemembered"));
            if (convert.isSupported() && !convert.restricts &&
                (!namesRemembered || (convert.remembered && spec.remembersCards))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:ManaConvert"));
                anyReason = true;
            }
        }
        // PANHARMONICON-EFFECT: "for as long as ..., triggered abilities of that creature trigger an additional time".
        // The server reads it from the effect statics when it builds the offers; the watcher must be a card this link
        // remembers.
        if (const PanharmoniconStatic doubler = PanharmoniconStatic::parse(ability);
            doubler.isPanharmonicon && !doubler.disable) {
            if (doubler.isSupported() && doubler.watcherRemembered && !doubler.condition.conditional &&
                spec.remembersCards) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:Panharmonicon"));
                anyReason = true;
            }
        }
        const LandPlayStatic land = LandPlayStatic::forEffect(ability, &svars);
        if (land.isSupported() && land.chosenAmount && spec.chosenNumber.isEmpty()) {
            spec.reasons.append(QStringLiteral("land-plays:amount.chosen")); // no SetChosenNumber$ to read
            anyReason = true;
        } else if (land.isSupported() && (!land.rememberedPlayer || spec.remembersPlayer)) {
            usable = true; // "you may play an additional land this turn": read by serverrules::maxLandPlays
        } else if (land.rememberedPlayer) {
            spec.reasons.append(QStringLiteral("static:mode.CantPlayLand"));
            if (!spec.remembersPlayer) {
                spec.reasons.append(QStringLiteral("static:remembered")); // names players this link never made
            }
            anyReason = true;
        }
        const HandSizeStatic handSize = HandSizeStatic::parse(ability, svars);
        if (handSize.isSupported()) {
            usable = true; // maximum hand size: read by Server_Game::runCleanupHooks
        } else if (ability.has(QStringLiteral("SetMaxHandSize")) || ability.has(QStringLiteral("RaiseMaxHandSize"))) {
            spec.reasons.append(QStringLiteral("static:handsize")); // some part of it isn't handled: all stays manual
            anyReason = true;
        }
        // EFFECT-ALT-COST: "rather than pay the mana cost of the next spell you cast, ..." (Marshland Bloodcaster). The
        // payment reads it off the spell the effect is bound to (server_mana grantedAltCostsFor), so only a
        // `ForgetOnCast$` effect with an ungated cost for spells runs.
        if (ability.api == QLatin1String("AlternativeCost") && !spec.forgetOnCast.isEmpty()) {
            static const QSet<QString> readParams = {"Mode",        "ValidSA", "ValidCard",
                                                     "ValidPlayer", "Cost",    "Description"};
            const AlternativeCostStatic alt = AlternativeCostStatic::parse(ability, svars);
            const QString validCard = ability.param(QStringLiteral("ValidCard"));
            usable = alt.isSupported() && alt.forOtherSpells &&
                     ability.param(QStringLiteral("ValidSA")).trimmed().startsWith(QLatin1String("Spell")) &&
                     !validCard.contains(QLatin1String("IsRemembered")) &&
                     !validCard.contains(QLatin1String("IsImprinted")) &&
                     std::all_of(ability.params.cbegin(), ability.params.cend(),
                                 [](const auto &param) { return readParams.contains(param.first); });
        }
        // EFFECT-GRANTS: `AddAbility$` / `AddTrigger$` hosted by an effect ("target land gains {T}: add ..."). Read by
        // the grantedAbilitiesOf / grantedManaOf / grantedTriggersOf walks beside the printed grants, keyed by the
        // effect. The named SVars are on the effect's source face. A gate, a source-relative selector, a station or
        // a granted static (AddStaticAbility$) would read the effect's source card rather than a permanent: manual.
        if (ability.has(QStringLiteral("AddAbility")) || ability.has(QStringLiteral("AddTrigger")) ||
            ability.has(QStringLiteral("AddStaticAbility"))) {
            CardFace grantor;
            grantor.svars = svars;
            const AbilityGrant grant = AbilityGrant::parse(ability, grantor);
            if (grant.supported() && grant.runs && grant.statics.isEmpty() && !grant.condition.conditional &&
                !ability.has(QStringLiteral("AffectedDefined")) && !ability.has(QStringLiteral("Station"))) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:grant"));
                for (const QString &why : grant.unsupported) {
                    spec.reasons.append(QStringLiteral("static:grant:") + why);
                }
                anyReason = true;
            }
        }
        // EFFECT-GOAD: `Goad$ True` on remembered creatures; goadedCreatures walks effect sources beside printed ones.
        if (ability.has(QStringLiteral("Goad"))) {
            const GoadStatic goad = GoadStatic::parse(ability, svars);
            if (goad.supported() && !goad.condition.conditional) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:goad"));
                for (const QString &why : goad.unsupported) {
                    spec.reasons.append(QStringLiteral("static:goad:") + why);
                }
                anyReason = true;
            }
        }
        // R5a STACK-GRANTS: `AffectedZone$ Stack | AddKeyword$ ...` gives the spells it names the keyword while they
        // are on the stack (grantedStackKeywordsOf): the cast cost, payment and cast triggers read it.
        const ZoneKeywordGrant zoneGrant = ZoneKeywordGrant::parse(ability, svars);
        if (zoneGrant.present) {
            // A stack grant is judged by the stack readers (effectStackKeywordGrantSupported). Outside the stack the
            // line is carried when the grant reports nothing it can't read: every keyword is then one its zone reader
            // runs (Unearth / Escape in a graveyard, Cycling in hand) or an informational one the player applies by
            // hand (Retrace), exactly as the printed line is treated.
            const bool zoneGrantRuns = zoneGrant.stack
                                           ? effectStackKeywordGrantSupported(zoneGrant)
                                           : !zoneGrant.keywords.isEmpty() && zoneGrant.unsupported.isEmpty();
            if (zoneGrantRuns) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:zone-keyword"));
                for (const QString &why : zoneGrant.unsupported) {
                    spec.reasons.append(QStringLiteral("static:zone-keyword:") + why);
                }
                anyReason = true;
            }
        }
        // R5a UNTAP-HOLD: `AddHiddenKeyword$ This card doesn't untap during your next untap step.` (Exhaustion,
        // Imaginary Threats, Icebreaker Kraken) is held by the untap step (Server_Game::holdUntapRestricted).
        const UntapHoldStatic hold = UntapHoldStatic::parse(ability, svars);
        if (hold.present) {
            if (hold.isSupported()) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:untap-hold"));
                for (const QString &why : hold.reasons) {
                    spec.reasons.append(QStringLiteral("static:untap-hold:") + why);
                }
                anyReason = true;
            }
        }
        // LOSE-ABILITIES: `RemoveAllAbilities$ True` is read from an Effect's statics too (server_lost_abilities).
        const LoseAbilitiesStatic loseAbilities = LoseAbilitiesStatic::parse(ability, svars);
        if (loseAbilities.present) {
            if (loseAbilities.supported()) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:lose-abilities"));
                for (const QString &why : loseAbilities.unsupported) {
                    spec.reasons.append(QStringLiteral("static:lose-abilities:") + why);
                }
                anyReason = true;
            }
        }
        // CONTROL-VOTE: `ControlVote$ True` + `Affected$ You` ("you choose how each player votes this turn", Illusion
        // of Choice). The vote expansion (effects/vote_expand.h) hands every voter's prompt to the controller of such
        // an effect. Anything else on the line stays manual.
        if (ability.has(QStringLiteral("ControlVote"))) {
            const bool shape = ability.api == QLatin1String("Continuous") &&
                               ability.param(QStringLiteral("ControlVote")).trimmed() == QLatin1String("True") &&
                               ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("You") &&
                               std::all_of(ability.params.cbegin(), ability.params.cend(), [](const auto &param) {
                                   const QString &key = param.first;
                                   return key == QLatin1String("Mode") || key == QLatin1String("Affected") ||
                                          key == QLatin1String("ControlVote") || key == QLatin1String("Description") ||
                                          isIgnoredParam(key);
                               });
            if (shape) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:control-vote"));
                anyReason = true;
            }
        }
        // GARLAND: `GainControl$ You` on the imprinted creature, gated on the remembered player being the monarch. The
        // server (syncControlStatics) holds the creature while the gate holds and drops the Effect when it fails, which
        // is what the Effect's `Always` trigger says. Without that trigger, a remembered player and the imprinted
        // target, the line stays manual.
        if (ability.has(QStringLiteral("GainControl"))) {
            if (effectMonarchControlRuns(ability, svars) && spec.remembersPlayer && imprintsTargeted &&
                !monarchGateEnds.isEmpty()) {
                usable = true;
            } else {
                spec.reasons.append(QStringLiteral("static:gain-control"));
                anyReason = true;
            }
        }
        // A Continuous line with only descriptive keys asks for nothing: there is no effect to run.
        if (!usable && !anyReason && ability.api == QLatin1String("Continuous")) {
            usable = std::all_of(ability.params.cbegin(), ability.params.cend(), [](const auto &param) {
                const QString &key = param.first;
                return key == QLatin1String("Mode") || key == QLatin1String("Description") ||
                       key == QLatin1String("Secondary") || key == QLatin1String("Affected") ||
                       key == QLatin1String("AffectedDefined") || key == QLatin1String("AffectedZone") ||
                       key == QLatin1String("EffectZone") || StaticCondition::isGateKey(key) || isIgnoredParam(key);
            });
        }
        if (!usable && !anyReason) {
            spec.reasons.append(QStringLiteral("static:mode.") + ability.api);
        }
    }
    // CAST-AFFINITY: `MayPlaySource` means this link's own permission, and the note beside it lasts for this turn only.
    if (!spec.castKeywords.isEmpty() &&
        (spec.mayPlay.isEmpty() || spec.permanent || spec.untilNextTurn || spec.untilEndOfNextTurn ||
         spec.untilNextUpkeep || spec.tiedToSource() || duration == QLatin1String("UntilYourNextEndStep"))) {
        spec.reasons.append(QStringLiteral("static:CastKeyword"));
    }
    if (spec.untilEndOfNextUntap || (untapLines > 0 && spec.untilNextTurn)) {
        spec.reasons.append(QStringLiteral("duration:") + duration); // an Untap hold shares its link with no static
    }
    if (duration == QLatin1String("UntilYourNextEndStep") &&
        (spec.mayPlay.size() != spec.statics.size() || !spec.triggers.isEmpty() || !spec.replacements.isEmpty())) {
        spec.reasons.append(QStringLiteral("duration:UntilYourNextEndStep")); // only permissions last to the end step
    }
    if (spec.untilEndOfCombatNextTurn &&
        (spec.mayPlay.size() != spec.statics.size() || !spec.triggers.isEmpty() || !spec.replacements.isEmpty())) {
        spec.reasons.append(
            QStringLiteral("duration:UntilEndOfCombatYourNextTurn")); // only permissions last to that combat
    }
    if (spec.whileControlled && !spec.mayPlay.isEmpty() &&
        (spec.mayPlay.size() != spec.statics.size() || !spec.triggers.isEmpty() || !spec.replacements.isEmpty())) {
        spec.reasons.append(QStringLiteral("duration:AsLongAsControl")); // a permission can't share its link
    }
    // A stored permission tied to its host is supported: the grant carries the host and ends when it leaves. An
    // untap-tied one has no lapse, and a host-tied link that also holds a non-permission static keeps the reason.
    const bool permissionsOnly = spec.mayPlay.size() == spec.statics.size() && spec.triggers.isEmpty() &&
                                 spec.replacements.isEmpty() && spec.effectAbilities.isEmpty();
    if ((spec.untilUntaps || (spec.asLongAsInPlay && !permissionsOnly)) && !spec.mayPlay.isEmpty()) {
        spec.reasons.append(QStringLiteral("duration:") + duration);
    }
    if (spec.untilTargetedUntaps && (!spec.remembersCards || spec.remembersPlayer || !spec.mayPlay.isEmpty() ||
                                     !spec.effectAbilities.isEmpty() || !link.has(QStringLiteral("RememberObjects")))) {
        spec.reasons.append(QStringLiteral("duration:UntilTargetedUntaps")); // it needs remembered cards to watch
    }
    if (spec.thisTurnAndNextTurn && !spec.mayPlay.isEmpty()) {
        spec.reasons.append(QStringLiteral("duration:ThisTurnAndNextTurn")); // a stored permission can't last so
    }
    if (spec.untilEndOfCombat && !spec.mayPlay.isEmpty()) {
        spec.reasons.append(QStringLiteral("duration:UntilEndOfCombat")); // a stored permission can't end that early
    }
    if (spec.untilHostLeaves && !spec.mayPlay.isEmpty()) {
        spec.reasons.append(QStringLiteral("duration:") + duration); // nor can a stored permission here
    }
    // `ImprintOnHost$ True`: read only on a link made of stored permissions alone, over remembered cards, that lasts
    // as long as the cards stay exiled (the next exile of the host ends it, see zone.cpp). Anything else is manual.
    if (link.has(QStringLiteral("ImprintOnHost")) &&
        (!spec.imprintOnHost || spec.mayPlay.isEmpty() || !permissionsOnly || !spec.remembersCards || !spec.permanent ||
         spec.remembersPlayer || !spec.effectAbilities.isEmpty())) {
        spec.reasons.append(QStringLiteral("param:Effect.ImprintOnHost"));
    }
    spec.reasons.removeDuplicates();
    return spec;
}

namespace
{

QStringList checkEffect(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    if (!svars) {
        return {QStringLiteral("static:svars")};
    }
    const EffectStaticSpec spec = EffectStaticSpec::parse(ability, *svars);
    QStringList reasons = spec.reasons;
    if (spec.remembersParentTarget) {
        reasons.append(QStringLiteral("targets:none")); // checkAbilityLink drops it behind a targeted link
    }
    return reasons;
}

} // namespace

void registerDelayedTriggerChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool, const QMap<QString, QString> *svars) {
        if (!svars) {
            return QStringList{QStringLiteral("static:svars")};
        }
        return DelayedTriggerSpec::parse(ability, *svars).reasons;
    });
    registry.add(QStringLiteral("DelayedTrigger"), check);
}

namespace
{
/// What an Effect reads from the chain's targets.
void effectInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const bool hasTarget = context.hasTarget;
    const QMap<QString, QString> *svars = context.svars;
    // F1: an Effect that remembers `Targeted` with no ValidTgts of its own keeps the parent link's target (the
    // handler reads the parent's targets); with no earlier target there is nothing to keep.
    // F3-7: `ParentTarget` names the same parent target.
    // t8-023: ImprintCards$ Targeted is the same parent target (EffectStaticSpec::remembersParentTarget).
    const QString keptForm = ability.param(QStringLiteral("RememberObjects")).trimmed();
    const QString imprintedForm = ability.param(QStringLiteral("ImprintCards")).trimmed();
    // t8-601: a head Effect's `Targeted` names the target a LATER link of the chain chose (the trigger's targets
    // are all chosen when it goes on the stack), so a later ValidTgts link keeps it too.
    bool laterLinkTargets = false;
    if (!hasTarget && svars) {
        QString later = ability.param(QStringLiteral("SubAbility")).trimmed();
        for (int depth = 0; !later.isEmpty() && depth < 8 && svars->contains(later); ++depth) {
            const ScriptAbility laterLink = ScriptAbility::parse(svars->value(later));
            if (laterLink.has(QStringLiteral("ValidTgts"))) {
                laterLinkTargets = true;
                break;
            }
            later = laterLink.param(QStringLiteral("SubAbility")).trimmed();
        }
    }
    if ((hasTarget || laterLinkTargets) && !ability.has(QStringLiteral("ValidTgts")) &&
        (keptForm == QLatin1String("Targeted") || keptForm == QLatin1String("ParentTarget") ||
         imprintedForm == QLatin1String("Targeted"))) {
        out.settle(RefusalReason::fromLegacy(QStringLiteral("targets:none")));
    }
}
} // namespace

void registerEffectStaticChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkEffect), effectInContext);
    registry.add(QStringLiteral("Effect"), check);
}

} // namespace rules
