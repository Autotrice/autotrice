// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// A library search: the support side. The resolve side is game/effects/library_search_handler.cpp in the network
// library. An untargeted `ChangeZone` with `Origin$ Library` is the caster searching their own library: they pick
// one card privately among those matching `ChangeType$` (or none, since failing to find is always allowed), it goes
// to the battlefield (`Tapped$` honoured) or the hand (shown when `Reveal$ True`), and the library is shuffled.
// ZONE-S3: `Hidden$ True` and `Mandatory$` are read, `ChangeNum$` may be several cards (an integer, or an SVar /
// `Count$` amount worked out at resolve: "up to", since failing to find is allowed) and the destinations include the
// graveyard and exile. Searching another player's library (`Defined$`, `DefinedPlayer$`), other destinations and
// `Shuffle$ False` (a later link shuffles) stay manual and report `zone:` / `param:` reasons.

#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../refusal_reason.h"
#include "../static_condition.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

#include <QSet>
#include <algorithm>
#include <libcockatrice/rules/link_specs/library_search_link_spec.h>

namespace rules
{

QStringList checkChangeNum(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    if (!ability.has(QStringLiteral("ChangeNum"))) {
        return reasons;
    }
    const QString text = ability.param(QStringLiteral("ChangeNum")).trimmed();
    if (text == QLatin1String("All") || text == QLatin1String("Any")) {
        // T8-599: every card the pick offers. A RepeatEach pass plans its own pick this way when the
        // count is only the size of that pick's pool, and the handler caps the pick at the pool.
        return reasons;
    }
    bool ok = false;
    const int n = text.toInt(&ok);
    if (ok) {
        if (n < 1) {
            reasons.append(QStringLiteral("zone:ChangeZone.ChangeNum"));
        }
        return reasons;
    }
    // X and `Count$...` amounts: worked out from the board when the effect resolves (effectsupport::amountOf).
    const CountExpr expr = svars ? CountExpr::parseAmount(text, *svars) : CountExpr();
    // `TargetedController$CardsIn...` reads the controller of the target an earlier link chose; any other target term
    // (the amount would read this link's own target) stays manual.
    if (!svars || !expr.isSupported() || expr.usesTargetBeyondController()) {
        reasons.append(QStringLiteral("expr:ChangeZone.ChangeNum"));
    }
    return reasons;
}

namespace
{

QStringList selectorReasons(const QString &selector, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    for (const QString &part : ValidSelector::unsupportedWithSVars(selector, svars)) {
        reasons.append(QStringLiteral("valid:") + part);
    }
    return reasons;
}

} // namespace

QStringList checkChangeType(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    if (!ability.has(QStringLiteral("ChangeType"))) {
        return {};
    }
    return selectorReasons(ability.param(QStringLiteral("ChangeType")), svars);
}

QStringList destAltSVarReasons(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    QStringList reasons;
    if (!ability.has(QStringLiteral("DestAltSVar")) && !ability.has(QStringLiteral("DestAltSVarCompare"))) {
        return reasons;
    }
    if (!ability.has(QStringLiteral("DestAltSVar")) || !ability.has(QStringLiteral("DestinationAlternative"))) {
        return {QStringLiteral("param:ChangeZone.DestAltSVar")};
    }
    if (ability.has(QStringLiteral("DestAltSVarCompare"))) {
        ConditionCompare compare;
        if (!ConditionCompare::parse(ability.param(QStringLiteral("DestAltSVarCompare")), compare) ||
            !compare.operandSVar.isEmpty()) {
            reasons.append(QStringLiteral("param:ChangeZone.DestAltSVarCompare"));
        }
    }
    // `[MANDATORY] <expr>`: the prefix only says whether the mover is asked.
    QString text = ability.param(QStringLiteral("DestAltSVar")).trimmed();
    if (text.startsWith(QLatin1String("MANDATORY "))) {
        text = text.mid(10).trimmed();
    }
    // A library search and a targeted return from a graveyard (T8-442: the zone handler picks the destination while
    // planning) run the destination choice; any other origin stays manual.
    const QString origin = ability.param(QStringLiteral("Origin")).trimmed();
    const bool targetedGraveReturn = origin == QLatin1String("Graveyard") && ability.has(QStringLiteral("ValidTgts")) &&
                                     !ability.has(QStringLiteral("Defined")) &&
                                     !ability.has(QStringLiteral("Chooser")) &&
                                     !ability.has(QStringLiteral("DefinedPlayer"));
    if (origin != QLatin1String("Library") && !targetedGraveReturn) {
        reasons.append(QStringLiteral("param:ChangeZone.DestAltSVar"));
        return reasons;
    }
    const CountExpr expr = svars ? CountExpr::parseAmount(text, *svars) : CountExpr();
    // The move reads the expression itself; a target term would read this link's own target, which the planner
    // measures before it picks.
    if (!svars || text.isEmpty() || !expr.isSupported() || expr.usesTarget()) {
        reasons.append(QStringLiteral("param:ChangeZone.DestAltSVar"));
    }
    return reasons;
}

QStringList eachChangeTypes(const QString &changeType)
{
    const QString text = changeType.trimmed();
    if (!text.startsWith(QLatin1String("EACH "))) {
        return {};
    }
    QStringList parts = text.mid(5).split(QLatin1Char('&'));
    for (QString &part : parts) {
        part = part.trimmed();
    }
    return parts;
}

namespace
{

/// The player a Forge player word names, normalized so the same library matches however it is spelled: an absent
/// name is the caster.
QString libraryOwner(const QString &who)
{
    const QString text = who.trimmed();
    if (text.isEmpty() || text == QLatin1String("You") || text == QLatin1String("Caster")) {
        return QStringLiteral("You");
    }
    if (text == QLatin1String("Opponent") || text == QLatin1String("Opponents")) {
        return QStringLiteral("Opponent");
    }
    if (text == QLatin1String("Player") || text == QLatin1String("All")) {
        return QStringLiteral("Player");
    }
    return text;
}

/// The library a link shuffles: the player its `Defined$` names (a `Shuffle`), or the player whose zone a move acts
/// on (`DefinedPlayer$` first, then `Defined$`), else the caster's.
QString shuffledLibrary(const ScriptAbility &link)
{
    const rules::LibrarySearchLinkSpec linkSpec{link};
    const QString player = linkSpec.definedPlayer().trimmed();
    if (!player.isEmpty()) {
        return libraryOwner(player);
    }
    return libraryOwner(linkSpec.defined());
}

/// RAMP-SEARCH: whether every path from @p next to the end of the chain shuffles the searched library (@p searched,
/// the searcher's player word), so a link that says `Shuffle$ False` or `NoShuffle$ True` is safe to automate. A
/// shuffle is `DB$ Shuffle`, a `ChangeZone` / `ChangeZoneAll` that shuffles the searched library (`Shuffle$ True` out
/// of or into it), or a plain library search that does not say `Shuffle$ False` / `NoShuffle$ True` (a search
/// shuffles by default). A `Branch$` shuffles only when both of its branches do; a gated or optional link may be
/// skipped, so its own shuffle does not count, but its `SubAbility` still runs and is walked.
bool chainShuffles(const QString &next, const QMap<QString, QString> &svars, int depth, const QString &searched)
{
    if (next.isEmpty() || depth >= 12 || !svars.contains(next)) {
        return false;
    }
    const ScriptAbility link = ScriptAbility::parse(svars.value(next));
    if (!link.isValid()) {
        return false;
    }
    if (rules::LibrarySearchLinkSpec(link).hasOptional() || rules::LibrarySearchLinkSpec(link).hasUnlessCost() ||
        std::any_of(link.params.cbegin(), link.params.cend(),
                    [](const auto &pair) { return pair.first.startsWith(QLatin1String("Condition")); })) {
        return chainShuffles(rules::LibrarySearchLinkSpec(link).subAbility(), svars, depth + 1, searched);
    }
    if (link.api == QLatin1String("Shuffle") && !rules::LibrarySearchLinkSpec(link).hasValidTgts() &&
        shuffledLibrary(link) == searched) {
        return true;
    }
    if (link.api == QLatin1String("Branch")) {
        return chainShuffles(rules::LibrarySearchLinkSpec(link).trueSubAbility(), svars, depth + 1, searched) &&
               chainShuffles(rules::LibrarySearchLinkSpec(link).falseSubAbility(), svars, depth + 1, searched);
    }
    if ((link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("ChangeZoneAll")) &&
        rules::LibrarySearchLinkSpec(link).shuffle().trimmed() == QLatin1String("True") &&
        (rules::LibrarySearchLinkSpec(link).destination().trimmed() == QLatin1String("Library") ||
         rules::LibrarySearchLinkSpec(link).origin().trimmed() == QLatin1String("Library")) &&
        shuffledLibrary(link) == searched) {
        return true;
    }
    if (link.api == QLatin1String("ChangeZone") && !rules::LibrarySearchLinkSpec(link).hasValidTgts() &&
        !rules::LibrarySearchLinkSpec(link).hasDefined() &&
        rules::LibrarySearchLinkSpec(link).origin().trimmed() == QLatin1String("Library") &&
        rules::LibrarySearchLinkSpec(link).shuffle().trimmed() != QLatin1String("False") &&
        rules::LibrarySearchLinkSpec(link).noShuffle().trimmed() != QLatin1String("True") &&
        shuffledLibrary(link) == searched) {
        return true;
    }
    return chainShuffles(rules::LibrarySearchLinkSpec(link).subAbility(), svars, depth + 1, searched);
}

bool laterLinkShuffles(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    // Only a shuffle of the library the search acted on settles the search's own shuffle.
    return svars && chainShuffles(ability.param(QStringLiteral("SubAbility")), *svars, 0,
                                  libraryOwner(ability.param(QStringLiteral("DefinedPlayer"))));
}

} // namespace

QStringList reorderReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("Reorder"))) {
        return {};
    }
    const QString position = ability.param(QStringLiteral("LibraryPosition"), QStringLiteral("0")).trimmed();
    if (ability.param(QStringLiteral("Reorder")).trimmed() != QLatin1String("True") ||
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Library") ||
        (position != QLatin1String("0") && position != QLatin1String("-1"))) {
        return {QStringLiteral("param:ChangeZone.Reorder")};
    }
    return {};
}

/// B3: `AttachedTo$ Self | ParentTarget` on a search of the caster's library onto the battlefield: the one card found
/// enters attached to the source or to the parent link's target ("search your library for an Aura card and put it onto
/// the battlefield attached to ..."). The server checks that the card can be attached to that host once it is picked.
/// T6: an `OriginAlternative$` (search the library and/or the graveyard) rides along: the host is fixed before the
/// search, so where the found card came from changes nothing. Another host or several cards stay manual.
QStringList attachedToSearchReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AttachedTo"))) {
        return {};
    }
    const QString host = ability.param(QStringLiteral("AttachedTo")).trimmed();
    const QString num = ability.param(QStringLiteral("ChangeNum"), QStringLiteral("1")).trimmed();
    bool ok = (host == QLatin1String("Self") || host == QLatin1String("ParentTarget")) &&
              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
              num == QLatin1String("1");
    for (const char *key : {"DefinedPlayer", "Reorder", "Tapped", "RememberChanged", "DifferentNames", "SameNameAsEach",
                            "ShareLandType", "DifferentPower"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedTo")};
}

/// B5: `AttachedToPlayer$ Targeted` on a search of the caster's library onto the battlefield: the one Curse found
/// enters attached to the player the parent link targeted ("put it onto the battlefield attached to target player").
/// `AttachedToPlayer$ EnchantedPlayer` is the same move for a Curse whose own enchanted player is the host (Curse of
/// Misfortunes): the handler reads it from the source when the search runs.
/// The server checks that every card the search can find is a Curse that can enchant that player. Another host,
/// several cards, another origin, `OriginAlternative$` or `AttachedTo$` too stay manual.
QStringList attachedToPlayerSearchReasons(const ScriptAbility &ability, bool alternatives)
{
    if (!ability.has(QStringLiteral("AttachedToPlayer"))) {
        return {};
    }
    const QString who = ability.param(QStringLiteral("AttachedToPlayer")).trimmed();
    bool ok = (who == QLatin1String("Targeted") || who == QLatin1String("EnchantedPlayer")) && !alternatives &&
              !ability.has(QStringLiteral("AttachedTo")) &&
              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
              ability.param(QStringLiteral("ChangeNum"), QStringLiteral("1")).trimmed() == QLatin1String("1");
    for (const char *key : {"DefinedPlayer", "Reorder", "Tapped", "RememberChanged", "DifferentNames", "SameNameAsEach",
                            "ShareLandType", "DifferentPower"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachedToPlayer")};
}

/// CONNECT: `AttachAfter$ <selector>` on a search of a library onto the battlefield: the one found card enters, then
/// the searcher picks a host among the permanents the selector names and it is attached there (Quest for the Holy
/// Relic, Stonehewer Giant). The host is picked after the card pick, so the search must find exactly one card; the
/// selector is read by the server when the search is planned. Another destination, several cards, a fixed
/// `AttachedTo$`/`AttachedToPlayer$` host or a `GainControl$` (whose controller is not the searcher) stay manual.
QStringList attachAfterSearchReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AttachAfter"))) {
        return {};
    }
    const QString selector = ability.param(QStringLiteral("AttachAfter")).trimmed();
    bool ok = !selector.isEmpty() && ValidSelector::parse(selector).isSupported() &&
              ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
              ability.param(QStringLiteral("ChangeNum"), QStringLiteral("1")).trimmed() == QLatin1String("1") &&
              !ability.has(QStringLiteral("AttachedTo")) && !ability.has(QStringLiteral("AttachedToPlayer")) &&
              !ability.has(QStringLiteral("GainControl")) && !ability.has(QStringLiteral("DefinedPlayer"));
    for (const char *key : {"Reorder", "Tapped", "RememberChanged", "DifferentNames", "SameNameAsEach", "ShareLandType",
                            "DifferentPower"}) {
        ok = ok && !ability.has(QLatin1String(key));
    }
    return ok ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AttachAfter")};
}

/// `AtRandom$ True` on a search: the server takes the found cards itself instead of asking. Only True is read, and a
/// pick a player would shape (an order, a chooser, different names, one per EACH type, a second origin, an attached
/// host) stays manual.
QStringList atRandomSearchReasons(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("AtRandom"))) {
        return {};
    }
    const bool atRandom = ability.param(QStringLiteral("AtRandom")).trimmed() == QLatin1String("True");
    const bool shaped = ability.has(QStringLiteral("Reorder")) || ability.has(QStringLiteral("Chooser")) ||
                        ability.has(QStringLiteral("DifferentNames")) ||
                        ability.has(QStringLiteral("SameNameAsEach")) || ability.has(QStringLiteral("ShareLandType")) ||
                        ability.has(QStringLiteral("DifferentPower")) ||
                        !eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty() ||
                        ability.has(QStringLiteral("OriginAlternative")) || ability.has(QStringLiteral("AttachedTo")) ||
                        ability.has(QStringLiteral("AttachAfter"));
    return atRandom && !shaped ? QStringList() : QStringList{QStringLiteral("param:ChangeZone.AtRandom")};
}

QStringList
checkChangeZoneFromLibrary(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> base = {"Origin",
                                       "Destination",
                                       "ChangeType",
                                       "ChangeNum",
                                       "NumCards",
                                       "Tapped",
                                       "Reveal",
                                       "Shuffle",
                                       "ShuffleNonMandatory",
                                       "Hidden",
                                       "Mandatory",
                                       "SelectPrompt",
                                       "ChangeTypeDesc",
                                       "DefinedPlayer",
                                       "RememberChanged",
                                       "LibraryPosition",
                                       "NoLooking",
                                       "Reorder",
                                       "ForgetOtherRemembered",
                                       "DifferentNames",
                                       "SameNameAsEach",
                                       "ShareLandType",
                                       "DifferentPower",
                                       "NoShuffle",
                                       "NoReveal",
                                       "AttachedTo",
                                       "AttachedToPlayer",
                                       "AttachAfter",
                                       "ExileFaceDown",
                                       "ShuffleChangedPile",
                                       "GainControl",
                                       "ForgetChanged",
                                       "Imprint",
                                       "Optional",
                                       "DestinationAlternative",
                                       "DestAltSVar",
                                       "DestAltSVarCompare",
                                       "AlreadyRevealed",
                                       "WithCountersType",
                                       "WithCountersAmount",
                                       "AtRandom",
                                       "ChooseFromDefined"};
    // ORIGIN-ALT: "search your library and/or graveyard". `Optional$` is covered by picking nothing.
    const bool alternatives = ability.has(QStringLiteral("OriginAlternative"));
    QSet<QString> allowed = base;
    // T6: RememberSearcher$ remembers the found cards, like RememberChanged$ (the handler reads the spec flag).
    allowed.insert(QStringLiteral("RememberSearcher"));
    if (ability.has(QStringLiteral("ValidTgts"))) {
        allowed.unite({QStringLiteral("ValidTgts"), QStringLiteral("TargetMin"), QStringLiteral("TargetMax")});
    }
    if (alternatives) {
        allowed.insert(QStringLiteral("OriginAlternative"));
        allowed.insert(QStringLiteral("Optional"));
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // The search's pool is the top third of the library (Assemble the Team); any other Defined$ pool stays manual.
    if (ability.has(QStringLiteral("ChooseFromDefined")) &&
        topFractionOfLibraryDivisor(ability.param(QStringLiteral("ChooseFromDefined"))) == 0 &&
        // The cards an earlier link remembered (the chosen pile of a TwoPiles): the pick is among those.
        (ability.param(QStringLiteral("ChooseFromDefined")).trimmed() != QLatin1String("Remembered") ||
         // An EACH search under Remembered would search the whole library, not the remembered pile.
         !eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty())) {
        reasons.append(QStringLiteral("param:ChangeZone.ChooseFromDefined"));
    }
    reasons.append(reorderReasons(ability));
    reasons.append(atRandomSearchReasons(ability));
    // Z6: a search may always be declined (failing to find is allowed), so Optional$ True/You adds nothing; another
    // value would name a decider the search doesn't ask.
    if (ability.has(QStringLiteral("Optional"))) {
        const QString optional = ability.param(QStringLiteral("Optional")).trimmed();
        settle(reasons, RefusalReason::param(QStringLiteral("ChangeZone"), QStringLiteral("Optional")));
        if (optional != QLatin1String("True") && optional != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    // Q2d: "search target opponent's library ... put that card onto the battlefield under your control" (Acquire,
    // Bribery). Only the caster taking the found card onto the battlefield is read.
    if (ability.has(QStringLiteral("GainControl"))) {
        // A named single player (`Targeted`, `ParentTarget`...) takes the card too (Yavimaya Dryad): the server
        // resolves it when the search is planned.
        reasons.append(gainControlReasons(ability, ability.param(QStringLiteral("Destination")).trimmed(),
                                          QStringLiteral("ChangeZone"), GainControlForms::NamedTaker));
    }
    if (alternatives) {
        const QString to = ability.param(QStringLiteral("Destination")).trimmed();
        bool zonesOk = true;
        for (const QString &part : ability.param(QStringLiteral("OriginAlternative")).split(QLatin1Char(','))) {
            const QString zone = part.trimmed();
            zonesOk = zonesOk && (zone == QLatin1String("Graveyard") || zone == QLatin1String("Hand") ||
                                  zone == QLatin1String("Sideboard"));
        }
        if (!zonesOk || (to != QLatin1String("Hand") && to != QLatin1String("Battlefield")) ||
            ability.has(QStringLiteral("DefinedPlayer")) ||
            ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChangeZone.OriginAlternative"));
        }
        if (ability.has(QStringLiteral("Optional")) &&
            ability.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZone.Optional"));
        }
    }
    const bool remember = ability.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True");
    if (ability.has(QStringLiteral("RememberChanged")) && !remember) {
        reasons.append(QStringLiteral("param:ChangeZone.RememberChanged"));
    }
    // Q6b: `ForgetChanged$ True` drops the found cards from the remembered set; `Imprint$ True` keeps them on the
    // source permanent. Both are read by planSearchBy after the pick.
    for (const char *key : {"ForgetChanged", "Imprint"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && ability.param(name).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    // Q6b: only the caster's own search imprints the found cards on the source (distant_memories); a search of
    // another player's library by their choice keeps its pick on their side. T6: `Chooser$ You` means the caster
    // picks even when `DefinedPlayer$` names the library's owner (Jace, Architect of Thought), so it imprints.
    const bool casterChooses = ability.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("You");
    if (ability.has(QStringLiteral("Imprint")) && (ability.has(QStringLiteral("ValidTgts")) ||
                                                   (ability.has(QStringLiteral("DefinedPlayer")) && !casterChooses))) {
        reasons.append(QStringLiteral("param:ChangeZone.Imprint"));
    }
    if (ability.has(QStringLiteral("ForgetOtherRemembered")) &&
        (ability.param(QStringLiteral("ForgetOtherRemembered")).trimmed() != QLatin1String("True") || !remember ||
         (ability.has(QStringLiteral("DefinedPlayer")) &&
          ability.param(QStringLiteral("DefinedPlayer")).trimmed() != QLatin1String("You")))) {
        reasons.append(QStringLiteral("param:ChangeZone.ForgetOtherRemembered"));
    }
    // B1: `NoReveal$ True` keeps the found cards private (no implicit "reveal them"); it can't say so beside Reveal$
    // True. T5A-REVEAL-VISIBILITY: NoReveal / AlreadyRevealed / NoLooking are read the same way for every move.
    reasons.append(checkVisibilityParams(ability));
    // A search picks privately: Hidden$ False would name the found card to the table, and planLibrarySearch never
    // reads Hidden.
    if (ability.has(QStringLiteral("Hidden")) &&
        ability.param(QStringLiteral("Hidden")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Hidden"));
    }
    reasons.append(checkChangeNum(ability, svars));
    // T8-297: `NumCards$ 1` is Forge's spelling of the default one-card search (Koth, Liliana of the Dark
    // Realms); the search already takes ChangeNum$ (default 1), so the key is inert. Any other count, or one beside
    // ChangeNum$, would be read wrongly and stays refused.
    if (ability.has(QStringLiteral("NumCards")) &&
        (ability.param(QStringLiteral("NumCards")).trimmed() != QLatin1String("1") ||
         ability.has(QStringLiteral("ChangeNum")))) {
        reasons.append(QStringLiteral("param:ChangeZone.NumCards"));
    }
    reasons.append(destAltSVarReasons(ability, svars)); // T8-131
    reasons.append(attachedToSearchReasons(ability));
    reasons.append(attachedToPlayerSearchReasons(ability, alternatives));
    reasons.append(attachAfterSearchReasons(ability));
    if (ability.has(QStringLiteral("ShuffleNonMandatory"))) {
        const QString val = ability.param(QStringLiteral("ShuffleNonMandatory")).trimmed();
        if (val != QLatin1String("True") && val != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChangeZone.ShuffleNonMandatory"));
        }
    }
    // DIFFERENT-NAMES: "cards with different names" is one pick; EACH (one pick per type) stays manual.
    if (ability.has(QStringLiteral("DifferentNames"))) {
        const QString val = ability.param(QStringLiteral("DifferentNames")).trimmed();
        if ((val != QLatin1String("True") && val != QLatin1String("False")) ||
            (val == QLatin1String("True") && !eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty())) {
            reasons.append(QStringLiteral("param:ChangeZone.DifferentNames"));
        }
    }
    // SET-CONSTRAINT: each of these shapes the one pick as a whole, so an EACH search (one pick per type) stays
    // manual.
    const bool eachSearch = !eachChangeTypes(ability.param(QStringLiteral("ChangeType"))).isEmpty();
    for (const char *key : {"ShareLandType", "DifferentPower"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && (ability.param(name).trimmed() != QLatin1String("True") || eachSearch)) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    if (ability.has(QStringLiteral("SameNameAsEach"))) {
        // The count is one per referenced permanent, so a ChangeNum$ beside it would mean something else.
        const QString value = ability.param(QStringLiteral("SameNameAsEach")).trimmed();
        const bool readable =
            value == QLatin1String("ChosenCard") ||
            (value.startsWith(QLatin1String("Valid ")) &&
             ValidSelector::parse(value.mid(6).trimmed(),
                                  {.allowX = true, .allowY = true, .allowCombatRefs = true, .allowNamedVar = true})
                 .isSupported());
        if (!readable || eachSearch || ability.has(QStringLiteral("ChangeNum"))) {
            reasons.append(QStringLiteral("param:ChangeZone.SameNameAsEach"));
        }
    }
    // NO-SHUFFLE: like `Shuffle$ False`, the shuffle has to come from a later link, unless the pick is random: a
    // random pick reads no order, so it needs no shuffle at all.
    const bool randomPick = ability.param(QStringLiteral("AtRandom")).trimmed() == QLatin1String("True");
    if (ability.has(QStringLiteral("NoShuffle"))) {
        const QString val = ability.param(QStringLiteral("NoShuffle")).trimmed();
        if (val != QLatin1String("True") && val != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChangeZone.NoShuffle"));
        } else if (val == QLatin1String("True") && !randomPick && !laterLinkShuffles(ability, svars)) {
            reasons.append(QStringLiteral("zone:ChangeZone.NoShuffle"));
        }
    }
    // SEARCH-EACH: one pick per listed type. Only a library search reads EACH; elsewhere it stays a `valid:` blocker.
    const QStringList each = eachChangeTypes(ability.param(QStringLiteral("ChangeType")));
    if (each.isEmpty()) {
        reasons.append(checkChangeType(ability, svars));
    } else {
        for (const QString &part : each) {
            reasons.append(part.isEmpty() ? QStringList{QStringLiteral("valid:EACH")} : selectorReasons(part, svars));
        }
        if (ability.has(QStringLiteral("Reorder"))) {
            reasons.append(QStringLiteral("param:ChangeZone.Reorder"));
        }
    }
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    // Q2c: the found cards go face down into exile (known to their owner alone). Only exile reads it.
    if (ability.has(QStringLiteral("ExileFaceDown")) &&
        (destination != QLatin1String("Exile") ||
         ability.param(QStringLiteral("ExileFaceDown")).trimmed() != QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ExileFaceDown"));
    }
    // RAMP-SEARCH: "search, reveal, leave them in the library" remembers the picks for the next links; "put it on top"
    // (LibraryPosition$ 0, or -1 for the bottom) is a search that ends by moving the pick within the library. No
    // position is the same top placement: the picked card goes back on top of the shuffled library (Sterling Grove).
    const bool staysInLibrary = destination == QLatin1String("Library") && !ability.has(QStringLiteral("Tapped"));
    const bool libraryOk = staysInLibrary;
    if (destination != QLatin1String("Battlefield") && destination != QLatin1String("Hand") &&
        destination != QLatin1String("Graveyard") && destination != QLatin1String("Exile") && !libraryOk) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    if (ability.has(QStringLiteral("LibraryPosition")) && destination != QLatin1String("Library")) {
        reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
    }
    // A search that puts the pick on top or at the bottom may also remember it (Sunforger: put it on top, then cast
    // the remembered card). Any other position stays manual; the handler reads only 0 and -1 here.
    if (ability.has(QStringLiteral("LibraryPosition")) && remember) {
        const QString position = ability.param(QStringLiteral("LibraryPosition")).trimmed();
        if (position != QLatin1String("0") && position != QLatin1String("-1")) {
            reasons.append(QStringLiteral("param:ChangeZone.LibraryPosition"));
        }
    }
    for (const QString &key : {QStringLiteral("Tapped"), QStringLiteral("Shuffle")}) {
        if (!ability.has(key)) {
            continue;
        }
        const QString value = ability.param(key).trimmed();
        if (value != QLatin1String("True") && value != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:ChangeZone.") + key);
        } else if (key == QLatin1String("Shuffle") && value == QLatin1String("False")) {
            if (!laterLinkShuffles(ability, svars)) {
                reasons.append(QStringLiteral("zone:ChangeZone.Shuffle")); // the shuffle must come from a later link
            }
        } else if (key == QLatin1String("Tapped") && value == QLatin1String("True") &&
                   destination != QLatin1String("Battlefield")) {
            reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
        }
    }
    // ZONE-MOVE-OPTIONS: `WithCountersType$` / `WithCountersAmount$` on a search that puts the found card onto the
    // battlefield; the shared reader judges the counter names and the amount.
    reasons.append(counterShapeReasons(ability, {QStringLiteral("Library")}, QStringLiteral("Battlefield"), svars));
    // T8-778: `ShuffleChangedPile$ True`: the found cards are exiled as a shuffled pile (Mangara's Tome).
    if (ability.has(QStringLiteral("ShuffleChangedPile")) &&
        (ability.param(QStringLiteral("ShuffleChangedPile")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Exile"))) {
        reasons.append(QStringLiteral("param:ChangeZone.ShuffleChangedPile"));
    }
    return reasons;
}

bool isRandomLibraryBottom(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Library") &&
           ability.param(QStringLiteral("LibraryPosition")).trimmed() == QLatin1String("-1") &&
           ability.param(QStringLiteral("RandomOrder")).trimmed() == QLatin1String("True") &&
           !ability.has(QStringLiteral("Shuffle"));
}

bool movesRememberedFromLibraryIf(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("ChangeZone") && !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Library") &&
           (ability.has(QStringLiteral("ConditionPresent")) || ability.has(QStringLiteral("ConditionCheckSVar")));
}

bool asksRememberedExileMove(const ScriptAbility &ability)
{
    return ability.api == QLatin1String("ChangeZone") && !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile") &&
           ability.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
           ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") &&
           ability.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True");
}

bool asksImprintedExileMove(const ScriptAbility &ability)
{
    const QString to = ability.param(QStringLiteral("Destination")).trimmed();
    return ability.api == QLatin1String("ChangeZone") && !ability.has(QStringLiteral("ValidTgts")) &&
           ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted") &&
           ability.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Exile") &&
           ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") &&
           (to == QLatin1String("Hand") || to == QLatin1String("Battlefield") || to == QLatin1String("Graveyard")) &&
           !ability.has(QStringLiteral("UnlessCost")) && !ability.has(QStringLiteral("OptionalDecider"));
}

/// RAMP-SEARCH: the cards an earlier link remembered move out of the caster's library (`Defined$ Remembered`, as in
/// Archdruid's Charm: "put it onto the battlefield tapped if it's a land card, otherwise into your hand"), to the
/// battlefield (`Tapped$`) or the hand, gated by `ConditionDefined$ Remembered` / `ConditionPresent$`, and
/// `ForgetChanged$ True` drops the moved cards from the remembered set. A move of a known card doesn't shuffle by
/// itself.
QStringList checkChangeZoneRememberedFromLibrary(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Origin",           "Destination",      "Defined",          "Tapped",
                                          "ConditionDefined", "ConditionPresent", "ConditionCompare", "ForgetChanged",
                                          "Shuffle",          "Imprint",          "Mandatory",        "RememberChanged",
                                          "NoShuffle"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // T8-778: "return the chosen cards to your hand or put them onto the battlefield" (Green Sun's Twilight).
    const QString alternative = ability.param(QStringLiteral("DestinationAlternative")).trimmed();
    const QString primary = ability.param(QStringLiteral("Destination")).trimmed();
    if (ability.has(QStringLiteral("DestAltSVar")) &&
        ((primary == QLatin1String("Hand") && alternative == QLatin1String("Battlefield")) ||
         (primary == QLatin1String("Battlefield") && alternative == QLatin1String("Hand")))) {
        for (const char *key : {"DestinationAlternative", "DestAltSVar", "DestAltSVarCompare"}) {
            settle(reasons, RefusalReason::param(QStringLiteral("ChangeZone"), QLatin1String(key)));
        }
    }
    // Z6: `Mandatory$ True` is the default for a move of known cards (nothing is asked); False would ask.
    if (ability.has(QStringLiteral("Mandatory")) &&
        ability.param(QStringLiteral("Mandatory")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZone.Mandatory"));
    }
    settle(reasons, RefusalReason::defined(QStringLiteral("ChangeZone"), QStringLiteral("Remembered"))); // read here
    reasons.append(LinkCondition::parse(ability).reasons);
    for (const char *key : {"ForgetChanged", "Imprint", "RememberChanged"}) {
        const QString name = QLatin1String(key);
        if (ability.has(name) && ability.param(name).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZone.") + name);
        }
    }
    // `Shuffle$ True`: the caster's library is shuffled after the move ("put it into your hand. Then shuffle.").
    if (ability.has(QStringLiteral("Shuffle")) &&
        ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("True") &&
        ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:ChangeZone.Shuffle"));
    }
    // NO-SHUFFLE: a move of known cards never shuffles, so `NoShuffle$ True` only repeats what happens anyway; it
    // can't be combined with `Shuffle$ True`, which does shuffle.
    if (ability.has(QStringLiteral("NoShuffle")) &&
        (ability.param(QStringLiteral("NoShuffle")).trimmed() != QLatin1String("True") ||
         ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:ChangeZone.NoShuffle"));
    }
    const QString destination = ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed();
    if (isRandomLibraryBottom(ability)) {
        settle(reasons, RefusalReason::param(QStringLiteral("ChangeZone"), QStringLiteral("LibraryPosition")));
        settle(reasons, RefusalReason::param(QStringLiteral("ChangeZone"), QStringLiteral("RandomOrder")));
    } else if (destination != QLatin1String("Battlefield") && destination != QLatin1String("Hand") &&
               destination != QLatin1String("Graveyard") && destination != QLatin1String("Exile")) {
        reasons.append(QStringLiteral("zone:ChangeZone.Destination.") + destination);
    }
    const QString tapped = ability.param(QStringLiteral("Tapped"), QStringLiteral("False")).trimmed();
    if ((tapped != QLatin1String("True") && tapped != QLatin1String("False")) ||
        (tapped == QLatin1String("True") && destination != QLatin1String("Battlefield"))) {
        reasons.append(QStringLiteral("param:ChangeZone.Tapped"));
    }
    return reasons;
}

/// RAMP-SEARCH: `DB$ Shuffle | Defined$ You`, the explicit shuffle that ends a search split over several links.
void registerShuffleChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &ability, bool playerChosen) {
        // T6-VALIDTGTS: `ValidTgts$ Player` names the player who shuffles (the handler shuffles that target's
        // library); one player only, and `Defined$` may not name someone else.
        QSet<QString> allowed = {"Defined"};
        if (ability.has(QStringLiteral("ValidTgts"))) {
            allowed.unite({QStringLiteral("ValidTgts"), QStringLiteral("TargetMin"), QStringLiteral("TargetMax"),
                           QStringLiteral("TgtPrompt")});
        }
        QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
        reasons.append(playerOnlyTargetReasons(ability));
        if (ability.has(QStringLiteral("ValidTgts")) && ability.has(QStringLiteral("Defined")) &&
            ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You")) {
            reasons.append(QStringLiteral("param:Shuffle.Defined"));
        }
        return reasons;
    });
    check.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("Shuffle"), check);
}

} // namespace rules
