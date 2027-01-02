// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// MakeCard: the support side. The resolve side is game/effects/make_card_handler.cpp in the network library.
// The caster conjures Amount (default 1) copies of the card `Name$` names into their hand, graveyard, exile or
// battlefield. The name is a literal (the server needs its script to know the card exists). `DefinedName$` (a chosen or
// triggering card), `Spellbook$` and `Booster$` stay manual. `Name$ ChosenName` conjures the name a NameCard link of
// the same resolve chose (ChooseSpec::parse accepts it as the only reader of that name). `Zone$ Battlefield` puts
// the card onto the caster's battlefield; `Zone$ Library` puts it into their library at a random place
// (`LibraryPosition$ 0`: on top). `Tapped$ True` makes those battlefield cards enter tapped.

#include "../check_context.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../rules_primitives.h"
#include "../script_support.h"
#include "../zone_move_spec.h"
#include "effect_spec_cache.h"
#include "make_card_spec.h"
#include "seek_make_card.h"

namespace rules
{

MakeCardSpec MakeCardSpec::parse(const ScriptAbility &ability)
{
    MakeCardSpec spec;
    spec.defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.hasName = ability.has(QStringLiteral("Name"));
    spec.name = ability.param(QStringLiteral("Name")).trimmed();
    spec.hasDefinedName = ability.has(QStringLiteral("DefinedName"));
    spec.definedName = ability.param(QStringLiteral("DefinedName")).trimmed();
    spec.zoneRaw = ability.param(QStringLiteral("Zone")).trimmed();
    spec.zone = makeCardZone(spec.zoneRaw);
    spec.conjure = ability.param(QStringLiteral("Conjure")).trimmed();
    spec.rememberMade = ability.param(QStringLiteral("RememberMade")).trimmed();
    spec.hasLibraryPosition = ability.has(QStringLiteral("LibraryPosition"));
    spec.libraryPosition = ability.param(QStringLiteral("LibraryPosition")).trimmed();
    spec.tapped = ability.param(QStringLiteral("Tapped")).trimmed();
    spec.hasAmount = ability.has(QStringLiteral("Amount"));
    spec.amountRaw = ability.param(QStringLiteral("Amount")).trimmed();
    if (spec.hasAmount) {
        bool ok = false;
        const int n = spec.amountRaw.toInt(&ok);
        if (ok) {
            spec.fixedAmount = n;
        }
    }
    spec.spellbook = ability.param(QStringLiteral("Spellbook"));
    spec.hasRememberDrafted = ability.has(QStringLiteral("RememberDrafted"));
    spec.rememberDrafted = ability.param(QStringLiteral("RememberDrafted")).trimmed();
    return spec;
}

std::shared_ptr<const MakeCardSpec> MakeCardSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<MakeCardSpec>(ability, MakeCardSpec::parse);
}

QString makeCardZone(const QString &forgeZone)
{
    // The zones a conjured card can be made in, named by the shared zone-word reader (ZoneMoveSpec): the server's
    // make_card_handler knows these five and nothing else.
    static const QStringList conjurable = {QString::fromLatin1(ZoneNames::HAND), QString::fromLatin1(ZoneNames::GRAVE),
                                           QString::fromLatin1(ZoneNames::EXILE), QString::fromLatin1(ZoneNames::TABLE),
                                           QString::fromLatin1(ZoneNames::DECK)};
    const QString zone = ZoneMoveSpec::serverZoneName(forgeZone);
    return conjurable.contains(zone) ? zone : QString();
}

QStringList seekTypesList(const QString &types)
{
    return splitTrimmed(types, QLatin1Char(','), Qt::KeepEmptyParts);
}

QStringList draftSpellbook(const QString &spellbook);

namespace
{

ScriptAbility linkAfter(const ScriptAbility &from, const QMap<QString, QString> &svars)
{
    const QString name = from.param(QStringLiteral("SubAbility")).trimmed();
    return name.isEmpty() || !svars.contains(name) ? ScriptAbility() : ScriptAbility::parse(svars.value(name));
}

QStringList checkMakeCard(const ScriptAbility &ability,
                          bool playerChosen,
                          const QMap<QString, QString> *svars = nullptr,
                          const TriggerScope &triggerScope = TriggerScope())
{
    static const QSet<QString> allowed = {"Name",    "Amount",          "Zone",   "Conjure",    "RememberMade",
                                          "Defined", "LibraryPosition", "Tapped", "DefinedName"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const MakeCardSpec> spec = MakeCardSpec::cached(ability);
    if (spec->hasValidTgts) {
        reasons.append(QStringLiteral("targets:MakeCard"));
    }
    if (spec->defined != QLatin1String("You")) {
        reasons.append(QStringLiteral("makecard:player"));
    }
    const QString &name = spec->name;
    // `Name$ ChosenName` conjures the name a NameCard link of the same face chose (ChooseSpec stops the name
    // being read in any other way); the server refuses at resolve when no such link ran first.
    bool namedByLink = false;
    if (name == QLatin1String("ChosenName") && svars) {
        for (const QString &text : *svars) {
            const ScriptAbility next = ScriptAbility::parse(text);
            namedByLink = namedByLink || (next.isValid() && next.api == QLatin1String("NameCard"));
        }
    }
    // `DefinedName$ TriggeredCard`: a duplicate of the card whose event set the trigger off (the server reads its name
    // from the offered event and refuses at resolve when the trigger has no live card). Only a trigger whose event
    // records a card (the one that entered, the one in the zone it moved to, or the spell that was cast) can name it.
    // Every other reference (ChosenCard, Imprinted, Remembered, TriggeredCards...) stays manual.
    const bool namedByTrigger =
        !spec->hasName &&
        (triggerScope.hasTriggeredCard || triggerScope.hasTriggeredNewCard || triggerScope.hasTriggeredSpell) &&
        spec->definedName == QLatin1String("TriggeredCard") && spec->rememberMade != QLatin1String("True");
    // `DefinedName$ ChosenCard`: a duplicate of each card a ChooseCard link of the same face chose (the server reads
    // the names from the picks of this resolve and refuses when none was made). RememberMade$ stays manual.
    // The chain check (checkChain) wants the ChooseCard producer, or stored memory.
    const bool namedByChoice = !spec->hasName && spec->definedName == QLatin1String("ChosenCard") &&
                               spec->rememberMade != QLatin1String("True");
    // `DefinedName$ Remembered`: a duplicate of each card an earlier link of the same resolve remembered (Replicating
    // Terror's sacrificed creatures). The chain check (checkChain) wants a remembering producer; the server names the
    // cards from the resolve's remembered set and refuses when it holds none. RememberMade$ stays manual.
    const bool namedByMemory = !spec->hasName && spec->definedName == QLatin1String("Remembered") &&
                               spec->rememberMade != QLatin1String("True");
    // `DefinedName$ Self`: a duplicate of the source permanent (Double team); the server names it from the permanent
    // that runs the effect and refuses at resolve when there is none.
    const bool namedBySelf = !spec->hasName && svars && makeCardDuplicatesSelf(ability, *svars) &&
                             spec->definedName == QLatin1String("Self");
    if (spec->hasDefinedName && !namedByTrigger && !namedByChoice && !namedByMemory && !namedBySelf) {
        reasons.append(QStringLiteral("param:MakeCard.DefinedName"));
    }
    if (!namedByTrigger && !namedByChoice && !namedByMemory && !namedBySelf &&
        (name.isEmpty() || (name == QLatin1String("ChosenName") && !namedByLink))) {
        reasons.append(QStringLiteral("makecard:name"));
    }
    if (spec->conjure != QLatin1String("True")) {
        reasons.append(QStringLiteral("makecard:not-conjure"));
    }
    if (spec->zone.isEmpty()) {
        reasons.append(
            QStringLiteral("zone:MakeCard.%1").arg(ability.param(QStringLiteral("Zone"), QStringLiteral("none"))));
    }
    if (spec->hasLibraryPosition &&
        (spec->zoneRaw != QLatin1String("Library") || spec->libraryPosition != QLatin1String("0"))) {
        reasons.append(QStringLiteral("param:MakeCard.LibraryPosition"));
    }
    // TAPPED: a conjured permanent enters the battlefield tapped. Off the battlefield a tap flag changes nothing,
    // so only the battlefield form is read; the handler taps the cards it makes there.
    if (spec->tapped == QLatin1String("True")) {
        if (spec->zone != QLatin1String(ZoneNames::TABLE)) {
            reasons.append(QStringLiteral("param:MakeCard.Tapped"));
        }
    } else if (!spec->tapped.isEmpty() && spec->tapped != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:MakeCard.Tapped"));
    }
    if (spec->hasAmount && (!spec->fixedAmount || *spec->fixedAmount < 1 || *spec->fixedAmount > 20)) {
        reasons.append(QStringLiteral("expr:MakeCard.Amount"));
    }
    return reasons;
}

// `RememberDrafted$ True` is read only in the one shape the server runs: the next link is a
// `ChangeZone | Origin$ Hand | Destination$ Battlefield|Exile | Defined$ Remembered` (Tapped$ True on the battlefield
// only) and the links after it only clear the memory. The drafted card does not exist while the chain is planned, so
// the Draft conjures it straight into that destination (the handler folds the move in). Any other later reader of
// the remembered card stays manual.
bool draftRememberedChainOk(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    if (!svars) {
        return false;
    }
    const auto next = [&](const ScriptAbility &from) {
        const QString name = from.param(QStringLiteral("SubAbility")).trimmed();
        return name.isEmpty() || !svars->contains(name) ? ScriptAbility() : ScriptAbility::parse(svars->value(name));
    };
    const ScriptAbility move = next(ability);
    if (!move.isValid() || move.api != QLatin1String("ChangeZone")) {
        return false;
    }
    static const QSet<QString> moveKeys = {"Origin", "Destination", "Defined", "Tapped", "SubAbility"};
    for (const auto &pair : move.params) {
        if (!moveKeys.contains(pair.first) && !isIgnoredParam(pair.first)) {
            return false;
        }
    }
    const QString destination = move.param(QStringLiteral("Destination")).trimmed();
    const bool tapped = move.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
    if (move.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Hand") ||
        move.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
        (destination != QLatin1String("Battlefield") && destination != QLatin1String("Exile")) ||
        (move.has(QStringLiteral("Tapped")) && (!tapped || destination != QLatin1String("Battlefield")))) {
        return false;
    }
    ScriptAbility tail = next(move);
    if (move.has(QStringLiteral("SubAbility")) && !tail.isValid()) {
        return false;
    }
    // A drafted card exiled and then playable ("draft a card, exile it, until end of turn you may play it"):
    // an `Effect` that remembers that card and watches the exile, whose one static is the play permission. The server
    // binds the effect to the conjured card once it exists.
    if (tail.isValid() && tail.api == QLatin1String("Effect")) {
        static const QSet<QString> effectKeys = {"RememberObjects", "StaticAbilities", "ExileOnMoved", "SubAbility"};
        for (const auto &pair : tail.params) {
            if (!effectKeys.contains(pair.first) && !isIgnoredParam(pair.first)) {
                return false;
            }
        }
        const QString remembers = tail.param(QStringLiteral("RememberObjects")).trimmed();
        if (destination != QLatin1String("Exile") ||
            (remembers != QLatin1String("RememberedCard") && remembers != QLatin1String("Remembered")) ||
            tail.param(QStringLiteral("ExileOnMoved")).trimmed() != QLatin1String("Exile") ||
            tail.param(QStringLiteral("StaticAbilities")).trimmed().isEmpty()) {
            return false;
        }
        const ScriptAbility after = next(tail);
        if (tail.has(QStringLiteral("SubAbility")) && !after.isValid()) {
            return false;
        }
        tail = after;
    }
    if (tail.isValid()) {
        if (tail.api != QLatin1String("Cleanup") || tail.has(QStringLiteral("SubAbility"))) {
            return false;
        }
        for (const auto &pair : tail.params) {
            if (pair.first != QLatin1String("ClearRemembered") && !isIgnoredParam(pair.first)) {
                return false;
            }
        }
    }
    return true;
}

// Draft (Alchemy): the caster is offered up to three cards drawn at random from `Spellbook$` and conjures the one they
// pick into their hand. `RememberDrafted$` is read only in the chain shape above; every other parameter stays manual.
QStringList checkDraft(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars = nullptr)
{
    static const QSet<QString> allowed = {"Spellbook", "RememberDrafted"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Draft"));
    }
    if (draftSpellbook(ability.param(QStringLiteral("Spellbook"))).isEmpty()) {
        reasons.append(QStringLiteral("param:Draft.Spellbook"));
    }
    if (ability.has(QStringLiteral("RememberDrafted")) &&
        (ability.param(QStringLiteral("RememberDrafted")).trimmed() != QLatin1String("True") ||
         !draftRememberedChainOk(ability, svars))) {
        reasons.append(QStringLiteral("param:Draft.RememberDrafted"));
    }
    return reasons;
}

} // namespace

QStringList draftSpellbook(const QString &spellbook)
{
    QStringList names;
    for (const QString &part : spellbook.split(QLatin1Char(','))) {
        // Forge writes a comma inside a card name as ';' (the list itself is comma-separated).
        const QString name = QString(part).replace(QLatin1Char(';'), QLatin1Char(',')).trimmed();
        if (!name.isEmpty() && !names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

bool makeCardEntersAttacking(const ScriptAbility &make, const QMap<QString, QString> &svars)
{
    if (!make.isValid() || make.api != QLatin1String("MakeCard") ||
        make.param(QStringLiteral("RememberMade")).trimmed() != QLatin1String("True") ||
        make.param(QStringLiteral("Conjure")).trimmed() != QLatin1String("True") ||
        makeCardZone(make.param(QStringLiteral("Zone")).trimmed()) != QLatin1String(ZoneNames::TABLE) ||
        (make.has(QStringLiteral("Amount")) && make.param(QStringLiteral("Amount")).trimmed() != QLatin1String("1")) ||
        make.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You") ||
        make.has(QStringLiteral("ValidTgts")) || make.has(QStringLiteral("DefinedName")) ||
        make.param(QStringLiteral("Name")).trimmed().isEmpty() ||
        make.param(QStringLiteral("Name")).trimmed() == QLatin1String("ChosenName")) {
        return false;
    }
    const ScriptAbility set = linkAfter(make, svars);
    static const QSet<QString> setKeys = {"Defined", "Attacking", "ConditionDefined", "ConditionPresent", "SubAbility"};
    if (!set.isValid() || set.api != QLatin1String("ChangeCombatants") || !detail::onlyKeys(set, setKeys) ||
        set.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
        set.param(QStringLiteral("Attacking")).trimmed() != QLatin1String("True")) {
        return false;
    }
    // The only gate read is "the made card is still yours": the card is made under the caster's control.
    if ((set.has(QStringLiteral("ConditionDefined")) || set.has(QStringLiteral("ConditionPresent"))) &&
        (set.param(QStringLiteral("ConditionDefined")).trimmed() != QLatin1String("Remembered") ||
         set.param(QStringLiteral("ConditionPresent")).trimmed() != QLatin1String("Card.YouCtrl"))) {
        return false;
    }
    const ScriptAbility tail = linkAfter(set, svars);
    if (set.has(QStringLiteral("SubAbility")) && !tail.isValid()) {
        return false;
    }
    if (tail.isValid()) {
        static const QSet<QString> cleanKeys = {"ClearRemembered"};
        if (tail.api != QLatin1String("Cleanup") || tail.has(QStringLiteral("SubAbility")) ||
            !detail::onlyKeys(tail, cleanKeys) ||
            tail.param(QStringLiteral("ClearRemembered")).trimmed() != QLatin1String("True")) {
            return false;
        }
    }
    return true;
}

bool makeCardDuplicatesSelf(const ScriptAbility &make, const QMap<QString, QString> &svars)
{
    if (!make.isValid() || make.api != QLatin1String("MakeCard") ||
        make.param(QStringLiteral("DefinedName")).trimmed() != QLatin1String("Self") ||
        make.param(QStringLiteral("RememberMade")).trimmed() != QLatin1String("True") ||
        make.param(QStringLiteral("Conjure")).trimmed() != QLatin1String("True") ||
        makeCardZone(make.param(QStringLiteral("Zone")).trimmed()) != QLatin1String(ZoneNames::HAND) ||
        (make.has(QStringLiteral("Amount")) && make.param(QStringLiteral("Amount")).trimmed() != QLatin1String("1")) ||
        make.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You") ||
        make.has(QStringLiteral("ValidTgts")) || make.has(QStringLiteral("Name"))) {
        return false;
    }
    // Self is remembered, both cards lose the keyword, then the memory is cleared: nothing else reads the made card.
    const ScriptAbility note = linkAfter(make, svars);
    if (!note.isValid() || note.api != QLatin1String("Bookkeeping") ||
        !detail::onlyKeys(note, {"RememberObjects", "SubAbility"}) ||
        note.param(QStringLiteral("RememberObjects")).trimmed() != QLatin1String("Self")) {
        return false;
    }
    const ScriptAbility lose = linkAfter(note, svars);
    if (!lose.isValid() || lose.api != QLatin1String("Animate") ||
        !detail::onlyKeys(lose, {"Duration", "Defined", "RemoveKeywords", "SubAbility"}) ||
        lose.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Perpetual") ||
        lose.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered")) {
        return false;
    }
    const ScriptAbility tail = linkAfter(lose, svars);
    return tail.isValid() && tail.api == QLatin1String("Cleanup") && !tail.has(QStringLiteral("SubAbility")) &&
           detail::onlyKeys(tail, {"ClearRemembered"}) &&
           tail.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True");
}

bool changeCombatantsAfterMadeCard(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    if (ability.api != QLatin1String("ChangeCombatants")) {
        return false;
    }
    for (const QString &text : svars) {
        const ScriptAbility make = ScriptAbility::parse(text);
        if (!make.isValid() || make.api != QLatin1String("MakeCard")) {
            continue;
        }
        const ScriptAbility next = linkAfter(make, svars);
        if (next.isValid() && next.api == ability.api &&
            LinkGate::without(next).params == LinkGate::without(ability).params &&
            makeCardEntersAttacking(make, svars)) {
            return true;
        }
    }
    return false;
}

void registerMakeCardChecks(EffectRegistry &registry)
{
    EffectCheck makeCard;
    makeCard.check = listCheck(
        [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars,
           const TriggerScope &triggerScope) { return checkMakeCard(ability, playerChosen, svars, triggerScope); });
    makeCard.judgesScope = true;
    makeCard.changesHand = true;
    makeCard.changesBoard = true;
    registry.add(QStringLiteral("MakeCard"), makeCard);

    EffectCheck draft;
    draft.check = listCheck(checkDraft);
    draft.changesHand = true;
    registry.add(QStringLiteral("Draft"), draft);
}

} // namespace rules
