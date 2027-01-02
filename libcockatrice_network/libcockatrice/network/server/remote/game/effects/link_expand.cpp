#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_repeat.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_token_planner.h"
#include "../effect_support_utils.h"
#include "../server_buff_store.h"
#include "../server_trigger_event.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/effect_limits.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/guarded_effect_link_spec.h>
#include <libcockatrice/rules/link_specs/link_expand_link_spec.h>
#include <libcockatrice/rules/link_specs/repeat_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace resolveinternal;

namespace linkexpand
{

bool ExpansionState::ask(const PromptSpec &spec, QStringList &keys)
{
    if (prompts->ask(spec, keys)) {
        ++answersTaken;
        return true;
    }
    halted = true;
    if (!canAsk && prompts->refusal.isEmpty()) {
        prompts->refusal = QStringLiteral("this spell needs a choice, which this command can't ask");
    }
    return false;
}

QList<Server_Player *> ExpansionState::definedPlayers(const QString &defined)
{
    EffectPlanContext playersContext;
    playersContext.game = game;
    playersContext.caster = caster;
    playersContext.spell = card;
    playersContext.sourcePermanent = sourcePermanent; // EnchantedController and kin read the host
    playersContext.players = players;
    playersContext.plannedAscend = spellAscends;
    playersContext.chosenPlayer = chosenPlayer;
    playersContext.remembered = &expansionRemembered;
    playersContext.targetedController = targetedController;
    playersContext.targetedOwner = targetedOwner;
    playersContext.parentTargets = parentTargets;
    playersContext.parentTargetCard = parentTargetCard;
    playersContext.parentTargetController = parentTargetController;
    playersContext.library = &library; // the board scans (ControlsCreature, ControlsPermanent) read card scripts
    QList<Server_Player *> result;
    const QString refusal = definedresolver::resolvePlayers(rules::PlayerSpec::parse(defined), playersContext, result);
    if (!refusal.isEmpty() && definedRefusal.isEmpty()) {
        definedRefusal = refusal;
    }
    return result;
}

bool ExpansionState::takeLeftoverRetryAnswers(const PromptSpec &spec,
                                              const QString &costText,
                                              Server_Player *payer,
                                              int question,
                                              QStringList &keys)
{
    const QString repay = unlessRetryKey(true, question, payer->getPlayerId());
    const QString redecline = unlessRetryKey(false, question, payer->getPlayerId());
    PromptSpec retry = spec;
    retry.options = {{repay, QStringLiteral("Pay %1").arg(costText)}, {redecline, QStringLiteral("Don't pay")}};
    for (;;) {
        const QStringList *next = prompts->peekNext();
        if (next == nullptr || next->size() != 1 || (next->first() != repay && next->first() != redecline)) {
            return true;
        }
        QStringList taken;
        if (!ask(retry, taken)) {
            return false;
        }
        keys = QStringList{taken.first() == repay ? QStringLiteral("pay") : QStringLiteral("decline")};
    }
}

bool ExpansionState::takeUnlessMana(const PromptSpec &spec,
                                    const rules::Cost &owedCost,
                                    const QString &costText,
                                    Server_Player *payer,
                                    int question,
                                    bool mayAskAgain,
                                    QStringList &keys,
                                    bool &paid)
{
    if (!unlessPoolLeft.contains(payer->getPlayerId())) {
        unlessPoolLeft.insert(payer->getPlayerId(), CostPayer::poolOf(payer));
    }
    rules::ManaPool &pool = unlessPoolLeft[payer->getPlayerId()];
    const rules::ManaConversion conversion = unlessConv(payer, library);
    const auto spendNow = [&]() {
        rules::ManaPool spend = unlessPayment(owedCost, pool, conversion);
        if (spend.isEmpty()) {
            // The plan left the choice open (several types could pay the generic part,
            // or the announced X): take the fixed shards first, generic from what is left.
            spend = unlessChosenSpend(owedCost, pool, conversion);
        }
        return spend;
    };
    // A "pay" the server can't take is not a dead end: ask again so they may tap mana first,
    // or decline. The re-ask has its own answer keys, and every resolve re-plans from the
    // stored answers with the pool as it is now. So the answers to earlier re-asks are taken
    // first, in order, and only the last one counts: an old "pay" is never judged against mana
    // tapped after it, and no re-ask answer is left over for a later question.
    const QString repay = unlessRetryKey(true, question, payer->getPlayerId());
    const QString redecline = unlessRetryKey(false, question, payer->getPlayerId());
    PromptSpec retry = spec;
    retry.options = {{repay, QStringLiteral("Pay %1").arg(costText)}, {redecline, QStringLiteral("Don't pay")}};
    const auto isRetryAnswer = [&](const QStringList *stored) {
        return stored != nullptr && stored->size() == 1 && (stored->first() == repay || stored->first() == redecline);
    };
    // After an X question the answers are a pay then an amount: re-asking the pay alone would
    // put the amount question out of step, so that case keeps the plain fallback below.
    while (mayAskAgain && isRetryAnswer(prompts->peekNext())) {
        keys.clear();
        if (!ask(retry, keys)) {
            return false;
        }
        paid = keys.first() == repay;
    }
    rules::ManaPool spend = paid ? spendNow() : rules::ManaPool{};
    while (paid && mayAskAgain && spend.isEmpty() && owedCost.mana.manaValue() > 0) {
        const bool shortPool =
            rules::planPayment(owedCost, pool, 0, {}, conversion).status == rules::PaymentPlan::Insufficient;
        retry.text = shortPool ? QStringLiteral("Not enough mana is floating to pay %1; tap your mana first, "
                                                "then pay again, or decline.")
                                     .arg(costText)
                               : QStringLiteral("The server can't pay %1 from the floating mana (it never pays "
                                                "life or snow mana for you); tap mana that pays it, then pay "
                                                "again, or decline.")
                                     .arg(costText);
        keys.clear();
        if (!ask(retry, keys)) {
            return false;
        }
        paid = keys.first() == repay;
        spend = paid ? spendNow() : rules::ManaPool{};
    }
    if (!spend.isEmpty()) {
        for (int i = 0; i < rules::ManaPool::TypeCount; ++i) {
            pool.at(i) -= spend.at(i);
        }
        unlessPayments.append({payer, spend});
    } else if (owedCost.mana.manaValue() > 0) {
        paid = false; // never run the effect when the mana was not taken
    }
    return true;
}

void ExpansionState::recordTriggeredSourceGap(const rules::UnlessSpec &unless, const Server_Player *payer) const
{
    for (const rules::CostPart &each : unless.allParts()) {
        const QString why = unlessTriggeredSourceReason(each, payer, offerEvent);
        if (!why.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, why,
                                   QStringLiteral("resolve"));
        }
    }
}

/// Whether @p link, or a link that runs after it, names the card a payment sacrificed (`ConditionDefined$ Sacrificed`,
/// `RememberObjects$ Sacrificed`). An amount (`X:Sacrificed$CardPower`) reads the facts recorded with the cost instead,
/// so only the links themselves count.
static bool chainNamesSacrificed(const rules::ScriptAbility &link, const QMap<QString, QString> &svars)
{
    static const QRegularExpression word(QStringLiteral("\\bSacrificed(Cards)?\\b(?!\\$)"));
    QList<rules::ScriptAbility> open{link};
    QSet<QString> seen;
    while (!open.isEmpty()) {
        const rules::ScriptAbility each = open.takeLast();
        for (const auto &param : each.params) {
            if (param.first.endsWith(QLatin1String("Description")) || param.first.endsWith(QLatin1String("Desc"))) {
                continue;
            }
            if (word.match(param.second).hasMatch()) {
                return true;
            }
            for (const QString &name : rules::splitTrimmed(param.second, QLatin1Char(','))) {
                const QString text = svars.value(name);
                if (!text.startsWith(QLatin1String("DB$")) || seen.contains(name)) {
                    continue;
                }
                seen.insert(name);
                const rules::ScriptAbility next = rules::ScriptAbility::parse(text);
                if (next.isValid()) {
                    open.append(next);
                }
            }
        }
    }
    return false;
}

/// CR 608.2c: @p link is a plain Choices$ vote and an earlier link of @p chain may ask its question when the
/// chain runs (rules::voteWaitsFor), so the vote has to be asked after it, not while the chain is planned. Card and
/// player votes and EachVote$ passes keep asking at plan time.
bool voteWaitsForEarlierQuestion(const rules::ScriptAbility &link, const QList<rules::ScriptAbility> &chain)
{
    const rules::ExpandLinkSpec linkSpec{link};
    if (link.api != QLatin1String("Vote") || linkSpec.hasVoteCard() || linkSpec.hasVotePlayer() ||
        linkSpec.hasEachVote()) {
        return false;
    }
    return std::any_of(chain.cbegin(), chain.cend(),
                       [](const rules::ScriptAbility &earlier) { return rules::voteWaitsFor(earlier); });
}

namespace
{

struct ExpandHooks
{
    std::function<void(const QString &)> queueRandomCharmNote;
    std::function<void(int)> setUnlessXPaid;
    std::function<int(const EffectPlanContext &, Server_Player *)> countPlannedEnergy;
};

// DEMONSTRATE: a link gated on "a card is remembered" (the copy the optional link before it makes).
bool isRememberedCardGate(const rules::ScriptAbility &gated)
{
    return rules::ExpandLinkSpec(gated).conditionDefined().trimmed() == QLatin1String("Remembered") &&
           rules::ExpandLinkSpec(gated).conditionPresent().trimmed() == QLatin1String("Card");
}

// True when that gate can no longer be met: a "may" was declined and no remembering copy link is left in the chain.
bool isPickGatedOnCopy(const ExpansionState &state, const rules::ScriptAbility &gated)
{
    return isRememberedCardGate(gated) && state.choiceResolvedToNoOp &&
           !std::any_of(state.chain.cbegin(), state.chain.cend(), [](const rules::ScriptAbility &earlier) {
               return earlier.api == QLatin1String("CopySpellAbility") &&
                      rules::ExpandLinkSpec(earlier).rememberCopies().trimmed() == QLatin1String("True");
           });
}

QMap<QString, QString> svarsWithProduced(const ExpansionState &state)
{
    QMap<QString, QString> all = state.face->svars;
    for (auto it = state.producedSvars.cbegin(); it != state.producedSvars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    for (auto it = state.splicedSvars.cbegin(); it != state.splicedSvars.cend(); ++it) {
        if (!all.contains(it.key())) {
            all.insert(it.key(), it.value());
        }
    }
    return all;
}

void tagRepeatPass(ExpansionState &state, int from, int to, int group, int pass)
{
    for (int i = from; i < to; ++i) {
        state.repeatPass.insert(i, {group, pass});
    }
}

// A player stat a RepeatEach iteration (or an EachVote$ vote) reads for player @p p: a count of their cards (read
// with them as the targeted player), their life total or a zone's size. @p countSvars is the plan's rewritten
// SVar map: a count's named operand then reads the per-iteration form the support check judged, not chain state.
int repeatPlayerStat(ExpansionState &state,
                     Server_Player *p,
                     const QString &name,
                     const QMap<QString, QString> *countSvars = nullptr)
{
    if (name.contains(QLatin1Char('$'))) {
        // A count of this player's cards, read with them as the targeted player.
        EffectPlanContext countContext;
        countContext.game = state.game;
        countContext.caster = state.caster;
        countContext.library = &state.library;
        countContext.spell = state.card;
        countContext.svars = countSvars && !countSvars->isEmpty() ? countSvars : &state.face->svars;
        countContext.resolveCardOwners = true; // the rewritten selector may read who owns the pass player's cards
        countContext.sourcePermanent = state.sourcePermanent;
        countContext.players = state.players;
        countContext.plannedAscend = state.spellAscends;
        countContext.targetPlayer = p;
        rules::ScriptAbility counted;
        counted.params.append({QStringLiteral("Amount"), name});
        int value = 0;
        if (!effectsupport::amountOf(counted, QStringLiteral("Amount"), countContext, &value)) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("can't count the cards of %1 this effect asks about; "
                                                    "resolve it by hand")
                                         .arg(QString::fromStdString(p->getUserInfo()->name()));
        }
        return qMax(0, value);
    }
    if (name == QLatin1String("LifeTotal")) {
        return p->getLifeTotal();
    }
    const char *zoneName = name == QLatin1String("CardsInHand")      ? ZoneNames::HAND
                           : name == QLatin1String("CardsInLibrary") ? ZoneNames::DECK
                                                                     : ZoneNames::GRAVE;
    const Server_CardZone *zone = p->getZones().value(zoneName);
    return zone ? int(zone->getCards().size()) : 0;
}

// The cards one voter may vote for, judged as the effect's controller sees them ("you" is the
// controller, not the voter, CR 701.38): the battlefield, or the zone `Zone$` names (a graveyard). A card the
// selector can't judge refuses the vote rather than leaving it out.
bool collectVotePool(const ExpansionState &state,
                     Server_Player *,
                     const rules::ScriptAbility &link,
                     QList<Server_Card *> &pool,
                     QString &why)
{
    const rules::ExpandLinkSpec linkSpec{link};
    const rules::ValidSelector selector =
        rules::ValidSelector::parseWithSVars(linkSpec.voteCard(), &state.expandedSvars);
    if (!selector.isSupported()) {
        why = QStringLiteral("this vote's cards can't be read; resolve it by hand");
        return false;
    }
    const QString zoneWord = linkSpec.zone().trimmed();
    // No Zone$ is the battlefield. Only these two: a vote's cards in any other zone are read by hand.
    const QString zoneName = rules::forgeZoneToServerZoneIn(
        zoneWord.isEmpty() ? QStringLiteral("Battlefield") : zoneWord, {"Battlefield", "Graveyard"});
    if (zoneName.isEmpty()) {
        why = QStringLiteral("this vote reads cards from a zone the server does not read; resolve it by hand");
        return false;
    }
    const bool battlefield = zoneName == QLatin1String(ZoneNames::TABLE);
    for (Server_Player *player : std::as_const(state.players)) {
        Server_CardZone *zone = player->getZones().value(zoneName);
        const bool yours = player == state.caster;
        for (Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(each)) {
                continue; // CR 702.26b: a phased-out permanent is treated as though it doesn't exist
            }
            rules::CardFacts facts = serverrules::factsOf(state.library, each, battlefield && yours,
                                                          each == state.sourcePermanent, false, state.sourcePermanent);
            if (!battlefield) {
                facts.ownerKnown = true; // a graveyard (like a hand or exile) belongs to its owner
                facts.ownerId = player->getPlayerId();
                facts.youOwn = yours;
            }
            const rules::Match match = selector.matches(facts);
            if (match == rules::Match::Unknown) {
                why = QStringLiteral("can't tell whether %1 may be voted for; resolve it by hand").arg(nameOf(each));
                return false;
            }
            if (match == rules::Match::Yes) {
                pool.append(each);
            }
        }
    }
    return true;
}

// Whether @p choice is a GenericChoice that follows a PeekAndReveal of this chain and can be
// asked after it ran: every picked branch is a straight run of untargeted, plain links.
bool choiceWaitsForReveal(const ExpansionState &state, const rules::ScriptAbility &choice)
{
    if (state.tempChooser.active ||
        !std::any_of(state.chain.cbegin(), state.chain.cend(), [](const rules::ScriptAbility &earlier) {
            return earlier.api == QLatin1String("PeekAndReveal") &&
                   rules::ExpandLinkSpec(earlier).noReveal().trimmed() != QLatin1String("True");
        })) {
        return false;
    }
    for (const char *unsupported : {"ValidTgts", "FallbackAbility", "NumRandomChoices", "AtRandom", "SetChosenMode",
                                    "ConditionCheckSVar", "Optional", "UnlessCost"}) {
        if (choice.has(QString::fromLatin1(unsupported))) {
            return false;
        }
    }
    const QStringList names = rules::splitTrimmed(rules::ExpandLinkSpec(choice).choices(), ',');
    if (names.isEmpty() || rules::ExpandLinkSpec(choice).defined().trimmed().isEmpty()) {
        return false;
    }
    for (const QString &name : names) {
        QString key = name;
        for (int depthLeft = 8; !key.isEmpty(); --depthLeft) {
            const rules::ScriptAbility branch = rules::ScriptAbility::parse(state.expandFace->svars.value(key));
            if (depthLeft == 0 || !branch.isValid() || rules::ExpandLinkSpec(branch).hasValidTgts() ||
                !rules::plainBeforePause(branch.api) ||
                !rules::checkAbilityLink(branch, state.playerWasChosen, &state.expandedSvars, state.triggerScope,
                                         state.expandedHasTarget)
                     .isEmpty()) {
                return false;
            }
            key = rules::ExpandLinkSpec(branch).subAbility().trimmed();
        }
    }
    return true;
}

// A mode that is a RepeatEach starts with an empty remembered set when no sibling mode of @c link
// remembers or imprints anything (the support check judges the same).
rules::ScriptAbility charmModeLink(const ExpansionState &state, const rules::ScriptAbility &rawLink, const QString &key)
{
    rules::ScriptAbility parsed = rules::ScriptAbility::parse(state.expandFace->svars.value(key));
    if (rawLink.api == QLatin1String("Charm") && parsed.api == QLatin1String("RepeatEach")) {
        bool siblingRemembers = false;
        for (const QString &other : rules::splitTrimmed(rules::ExpandLinkSpec(rawLink).choices(), ',')) {
            siblingRemembers = siblingRemembers || (other != key.trimmed() &&
                                                    rules::chainProducesRemembered(other, state.expandFace->svars));
        }
        if (!siblingRemembers) {
            parsed.params.append({QString::fromLatin1(rules::kCharmModeFirst), QStringLiteral("True")});
        }
    }
    return parsed;
}

void followSubAbility(ExpansionState &state, int depth, const rules::ScriptAbility &fromLink)
{
    // A RepeatEach whose SubAbility$ is its own RepeatSubAbility$ ran it in the passes; nothing follows the loop.
    const QString sub =
        rules::trailingSubAbilityIsLoopBody(fromLink) ? QString() : rules::ExpandLinkSpec(fromLink).subAbility();
    if (!sub.isEmpty() && !state.halted && !state.noFollowSubs) {
        // SPLICE: a link of a spliced card reads that card's SVars too.
        const QString subText =
            state.expandFace->svars.contains(sub) ? state.expandFace->svars.value(sub) : state.splicedSvars.value(sub);
        if (subText.isEmpty()) {
            state.skippedWarnings.append(QStringLiteral("missing SubAbility %1").arg(sub));
            return;
        }
        rules::ScriptAbility next = rules::ScriptAbility::parse(subText);
        if (!next.isValid()) {
            state.skippedWarnings.append(QStringLiteral("unparsed SubAbility %1").arg(sub));
            return;
        }
        if (state.tempChooser.active) {
            next = rules::bindTempRememberedChooser(next, state.tempChooser.playerId, state.tempChooser.bare);
        }
        // A link after a player loop whose passes cleared the memory that reads only the remembered
        // players names nobody (Incendiary Command's trailing Draw), so it is left out of the plan; what follows
        // it still runs.
        if (rules::playerLoopClearsRemembered(fromLink, state.expandFace->svars) &&
            rules::readsOnlyRememberedPlayers(next, state.expandFace->svars)) {
            followSubAbility(state, depth, next);
            return;
        }
        expandLink(state, next, depth + 1);
    }
}

bool handlePreLinkGates(ExpansionState &state,
                        const rules::ScriptAbility &rawLink,
                        int depth,
                        bool unlessPerPass,
                        rules::ScriptAbility &link)
{
    if (state.stoppedExpand) {
        state.chain.append(rawLink);
        followSubAbility(state, depth, rawLink);
        return true;
    }
    // GIFT: `ConditionPresent$ Card.Self+PromisedGift` runs (EQ1) or skips (EQ0) the link by the recorded promise.
    if (const rules::GiftGate giftGate = rules::giftGateOf(rawLink); giftGate != rules::GiftGate::None) {
        const bool promised = state.card->getGiftPromisedTo() >= 0;
        if (giftGate == rules::GiftGate::Unreadable || state.card->getGiftPromisedTo() == -2) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("whether the gift was promised isn't known (gift:unknown); resolve it by hand");
            return true;
        }
        if (promised != (giftGate == rules::GiftGate::IfPromised)) {
            followSubAbility(state, depth, rawLink);
            return true;
        }
        state.unlessPerPassNext = unlessPerPass;
        expandLink(state, rules::withoutGiftGate(rawLink), depth);
        return true;
    }
    // `Condition$ OptionalCost | ConditionOptionalPaid$ True|False` runs the link by the
    // answer the caster gave as the spell resolved; an unanswered one is manual.
    if (const rules::OptionalPaidGate paidGate = rules::optionalPaidGateOf(rawLink);
        paidGate != rules::OptionalPaidGate::None) {
        // A trigger's token stands for its source card (the answer was given when that card was cast).
        const Server_Card *paidSource = state.card->isOfferedTrigger() && state.card->getOfferedTriggerSource()
                                            ? state.card->getOfferedTriggerSource()
                                            : state.card;
        if (paidGate == rules::OptionalPaidGate::Unreadable || paidSource->getOptionalCostPaid() < 0) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("whether this spell's additional cost was paid isn't known "
                                                    "(optionalcost:unknown); resolve it by hand");
            return true;
        }
        if ((paidSource->getOptionalCostPaid() > 0) != (paidGate == rules::OptionalPaidGate::IfPaid)) {
            // The skipped link's target was still chosen as the spell was cast (CR 601.2c): a TargetOnly link keeps it
            // for the later links that read Defined$ Targeted.
            const QString ownValid = rules::ExpandLinkSpec(rawLink).validTgts().trimmed();
            if (!ownValid.isEmpty()) {
                rules::TargetOnlyLink carrier{.validTgts = ownValid};
                for (const QString &key : {QStringLiteral("TargetMin"), QStringLiteral("TargetMax")}) {
                    if (rawLink.has(key)) {
                        const QString value = rawLink.param(key).trimmed();
                        if (key == QLatin1String("TargetMin")) {
                            carrier.targetMin = value;
                        } else {
                            carrier.targetMax = value;
                        }
                    }
                }
                state.chain.append(carrier.toAbility());
                state.expandedHasTarget = true;
            }
            followSubAbility(state, depth, rawLink);
            return true;
        }
        state.unlessPerPassNext = unlessPerPass;
        expandLink(state, rules::withoutOptionalPaidGate(rawLink), depth);
        return true;
    }
    // `Condition$ Kicked` runs the link only when the server recorded a kick; an unknown count is manual.
    const bool kickedGate = rules::hasKickedCondition(rawLink);
    link = kickedGate || rules::hasEvokedCondition(rawLink) || rules::hasSurgedCondition(rawLink) ||
                   rules::hasBlitzedCondition(rawLink)
               ? rules::withoutKickedCondition(rawLink)
               : rawLink;
    if (kickedGate) {
        if (state.card->getTimesKicked() < 0) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("whether this spell was kicked isn't known (kicked:unknown); resolve it by hand");
            return true;
        }
        if (state.card->getTimesKicked() == 0) {
            followSubAbility(state, depth, rawLink);
            return true;
        }
    }
    // `Condition$ Evoked` runs the link only when the permanent was cast for its evoke cost. A trigger's
    // token stands for its source card.
    if (rules::hasEvokedCondition(rawLink)) {
        const Server_Card *evokeSource = state.card->isOfferedTrigger() && state.card->getOfferedTriggerSource()
                                             ? state.card->getOfferedTriggerSource()
                                             : state.card;
        if (evokeSource->castAs().mode != CastMode::Evoke) {
            followSubAbility(state, depth, rawLink);
            return true;
        }
    }
    // `Condition$ Surge` runs the link only when the spell was cast for its surge cost.
    if (rules::hasSurgedCondition(rawLink)) {
        const Server_Card *surgeSource = state.card->isOfferedTrigger() && state.card->getOfferedTriggerSource()
                                             ? state.card->getOfferedTriggerSource()
                                             : state.card;
        if (surgeSource->castAs().mode != CastMode::Surge) {
            followSubAbility(state, depth, rawLink);
            return true;
        }
    }
    // `Condition$ Blitzed` runs the link only when the card was cast for its blitz cost.
    if (rules::hasBlitzedCondition(rawLink)) {
        const Server_Card *blitzSource = state.card->isOfferedTrigger() && state.card->getOfferedTriggerSource()
                                             ? state.card->getOfferedTriggerSource()
                                             : state.card;
        if (blitzSource->castAs().mode != CastMode::Blitz) {
            followSubAbility(state, depth, rawLink);
            return true;
        }
    }
    // An Effect's static trigger that exiles the Effect itself retires it instead of moving a card; the
    // retirement is planned as a step after the chain.
    if (state.card->isOfferedTrigger() && rules::isEffectTriggerOffer(state.card->getOfferedTrigger()) &&
        rules::effectExileLink(link)) {
        state.retireOfferedEffect = true;
        followSubAbility(state, depth, link);
        return true;
    }
    return false;
}

// A Repeat gated on the number an earlier ChooseNumber link picks (Squee's Revenge): the number is only
// known when the plan reaches the Repeat, so it stays whole in the chain, recorded as late, and is expanded then.
// The gate, the loop count (MaxRepeat$) or the loop check (RepeatCheckSVar$) may be the one
// reading the pick.
bool repeatReadsPick(const ExpansionState &state, const rules::ScriptAbility &link)
{
    const QStringList keys{rules::GuardedEffectLinkSpec(link).conditionCheckSVar(),
                           rules::RepeatLinkSpec(link).repeatCheckSVar(), rules::RepeatLinkSpec(link).maxRepeat()};
    return std::any_of(keys.cbegin(), keys.cend(), [&](const QString &key) {
        return !key.trimmed().isEmpty() &&
               state.expandedSvars.value(key.trimmed()).contains(QLatin1String("Count$ChosenNumber"));
    });
}

bool checkLoopOrChoiceGates(ExpansionState &state, const rules::ScriptAbility &link, int depth, bool &deferLoopGate)
{
    if (link.api == QLatin1String("Repeat") && state.lateUnlessAllowed && repeatReadsPick(state, link) &&
        std::any_of(state.chain.cbegin(), state.chain.cend(),
                    [](const rules::ScriptAbility &each) { return each.api == QLatin1String("ChooseNumber"); })) {
        resolvesegment::setLateLink(state.lateLinks, int(state.chain.size()),
                                    resolvesegment::LateLink::Why::RepeatGateReadsPick);
        state.chain.append(link);
        followSubAbility(state, depth, link);
        return true;
    }
    // A RepeatEach or GenericChoice splices other links in (and a GenericChoice asks first), so its own
    // ConditionCheckSVar$ is measured here, before either happens; a condition that fails runs nothing of it.
    if ((link.api == QLatin1String("RepeatEach") || link.api == QLatin1String("GenericChoice") ||
         link.api == QLatin1String("Repeat") || link.api == QLatin1String("TwoPiles")) &&
        rules::ExpandLinkSpec(link).hasConditionCheckSVar()) {
        EffectPlanContext gateContext;
        gateContext.game = state.game;
        gateContext.caster = state.caster;
        gateContext.library = &state.library;
        gateContext.spell = state.card;
        gateContext.svars = &state.expandedSvars;
        gateContext.sourcePermanent = state.sourcePermanent;
        gateContext.players = state.players;
        gateContext.plannedAscend = state.spellAscends;
        if (state.lateRepeatGate) {
            gateContext.remembered = &state.expansionRemembered; // the number an earlier ChooseNumber picked
        }
        int left = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("ConditionCheckSVar"), gateContext, &left)) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            return true;
        }
        const std::optional<bool> holds = guardedeffect::svarGateResult(link, left, gateContext);
        if (!holds) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            return true;
        }
        if (!*holds) {
            // The failed link does nothing, but the spell still counts as automated; its SubAbility$ goes on.
            rules::NothingLink nothing;
            if (rules::ExpandLinkSpec(link).hasSubAbility()) {
                nothing.subAbility = rules::ExpandLinkSpec(link).subAbility();
            }
            expandLink(state, nothing.toAbility(), depth + 1);
            return true;
        }
    }

    // A loop's ConditionPresent$ / ConditionDefined$ gate is measured here too: the passes don't carry it.
    if (link.api == QLatin1String("RepeatEach") && rules::LinkGate::parse(link).present) {
        EffectPlanContext gateContext;
        gateContext.game = state.game;
        gateContext.caster = state.caster;
        gateContext.library = &state.library;
        gateContext.spell = state.card;
        gateContext.svars = &state.expandedSvars;
        gateContext.sourcePermanent = state.sourcePermanent;
        gateContext.players = state.players;
        gateContext.plannedAscend = state.spellAscends;
        if (state.card->isOfferedTrigger()) {
            gateContext.triggeredCard = state.card->getOfferedEventCard();
            gateContext.triggeredSpell = state.card->getOfferedEventSpell();
        }
        QList<rules::ScriptAbility> gates = state.chain;
        gates.append(link);
        // A gate on the remembered list an earlier link of this chain fills can't be measured while planning: the
        // list isn't filled yet. It is measured when the loop is reached.
        const rules::RepeatEachPlan gatedPlan = rules::RepeatEachPlan::parse(link, state.expandFace->svars);
        deferLoopGate =
            !gatedPlan.deferred && gatedPlan.over != rules::RepeatEachPlan::Over::Types &&
            rules::ExpandLinkSpec(link).conditionDefined().trimmed().startsWith(QLatin1String("Remembered")) &&
            std::any_of(state.chain.cbegin(), state.chain.cend(), [](const rules::ScriptAbility &earlier) {
                return std::any_of(earlier.params.cbegin(), earlier.params.cend(),
                                   [](const auto &pair) { return pair.first.startsWith(QLatin1String("Remember")); });
            });
        // The targets aren't read yet, so a gate on them can't be measured.
        const QString gateSubject = rules::ExpandLinkSpec(link).conditionDefined().trimmed();
        const QString gate =
            gateSubject.startsWith(QLatin1String("Targeted")) || gateSubject.startsWith(QLatin1String("ParentTarget"))
                ? QStringLiteral("this effect's condition reads its target; resolve it by hand")
            : deferLoopGate ? QString()
                            : linkgate::check(gates, int(gates.size()) - 1, gateContext);
        if (gate == linkgate::skip()) {
            rules::NothingLink nothing;
            if (rules::ExpandLinkSpec(link).hasSubAbility()) {
                nothing.subAbility = rules::ExpandLinkSpec(link).subAbility();
            }
            expandLink(state, nothing.toAbility(), depth + 1);
            return true;
        }
        if (!gate.isEmpty()) {
            state.halted = true;
            state.prompts->refusal = gate;
            return true;
        }
    }
    return false;
}

// A token-fight pass body (`Token | RememberTokens$ True` then `Fight | Defined$ Imprinted & Remembered`,
// as in Ezuri's Predation) can hit a refusal that does not depend on the order: check it before asking
// the caster to order the cards, so a refused resolve asks nothing. The real plan runs the same checks
// again with its exact state.
QString tokenFightPreflight(ExpansionState &state,
                            const rules::RepeatEachPlan &plan,
                            const QList<std::pair<Server_Card *, Server_Player *>> &eachCard)
{
    const auto isImprintedRememberedFight = [](const rules::ScriptAbility &candidate) {
        QStringList pieces =
            rules::splitTrimmed(rules::ExpandLinkSpec(candidate).defined(), QStringLiteral(" & "), Qt::KeepEmptyParts);
        pieces.sort();
        return candidate.api == QLatin1String("Fight") &&
               pieces == QStringList{QStringLiteral("Imprinted"), QStringLiteral("Remembered")};
    };
    const auto findTokenFight = [&](const QList<rules::ScriptAbility> &links, const rules::ScriptAbility **tokenLink,
                                    const rules::ScriptAbility **fightLink) {
        *tokenLink = nullptr;
        *fightLink = nullptr;
        int tokens = 0;
        int fights = 0;
        for (const rules::ScriptAbility &candidate : links) {
            if (candidate.api == QLatin1String("Cleanup")) {
                continue;
            }
            if (rules::ExpandLinkSpec(candidate).hasConditionCheckSVar() ||
                rules::ExpandLinkSpec(candidate).hasConditionDefined()) {
                return false;
            }
            if (candidate.api == QLatin1String("Token") &&
                rules::ExpandLinkSpec(candidate).rememberTokens().trimmed() == QLatin1String("True")) {
                *tokenLink = &candidate;
                ++tokens;
            } else if (isImprintedRememberedFight(candidate)) {
                *fightLink = &candidate;
                ++fights;
            } else {
                return false;
            }
        }
        return tokens == 1 && fights == 1;
    };
    if (eachCard.isEmpty() || !plan.useImprinted) {
        return {};
    }
    const QList<rules::ScriptAbility> firstLinks = plan.instantiateCard(eachCard.first().second->getPlayerId());
    const rules::ScriptAbility *firstToken = nullptr;
    const rules::ScriptAbility *firstFight = nullptr;
    if (!findTokenFight(firstLinks, &firstToken, &firstFight)) {
        return {};
    }
    EffectPlanContext tokenCtx;
    tokenCtx.game = state.game;
    tokenCtx.caster = state.caster;
    tokenCtx.library = &state.library;
    tokenCtx.spell = state.card;
    tokenCtx.svars = &state.expandedSvars;
    tokenCtx.sourcePermanent = state.sourcePermanent;
    tokenCtx.players = state.players;
    tokenCtx.plannedAscend = state.spellAscends;
    tokenCtx.remembered = &state.expansionRemembered;
    bool quietAsked = false;
    tokenCtx.ask = [&quietAsked](const PromptSpec &, QStringList &) {
        quietAsked = true;
        return false;
    };
    effectsupport::TokenPlan tokenPlan;
    if (const QString tokenReason = effectsupport::planTokens(state.library, *firstToken, tokenPlan, &tokenCtx, true);
        !tokenReason.isEmpty()) {
        return tokenReason;
    }
    if (tokenPlan.chosenType || tokenPlan.chosenColor) {
        return {};
    }
    QList<Server_Player *> tokenOwners;
    if (!definedresolver::resolvePlayers(tokenPlan.owner, tokenCtx, tokenOwners).isEmpty() || tokenOwners.isEmpty()) {
        return {};
    }
    QList<rules::CardFacts> tokenFactsList;
    int tokenCount = 0;
    bool hasCounters = false;
    for (Server_Player *plannedOwner : tokenOwners) {
        effectsupport::TokenPlan perOwner = tokenPlan;
        int batch = 0;
        for (const auto &made : perOwner.tokens) {
            batch += made.second;
        }
        perOwner.total = tokenCount + batch;
        bool asking = false;
        Server_Player *movedTo = nullptr;
        Server_Card *copied = nullptr;
        const QString replacementReason = effectsupport::applyTokenReplacements(
            state.library, state.players, plannedOwner, perOwner, tokenCtx.ask, &asking, &movedTo, &copied);
        if (asking || quietAsked) {
            return {}; // a replacement question: let the real plan ask it in order
        }
        if (!replacementReason.isEmpty()) {
            return replacementReason;
        }
        if (copied) {
            return {}; // a copy-token shape: let the real plan decide
        }
        Server_Player *tokenOwner = movedTo ? movedTo : plannedOwner;
        for (const auto &made : perOwner.tokens) {
            for (int n = 0; n < made.second; ++n) {
                rules::CardFacts facts = effectsupport::plannedTokenFacts(
                    state.library, made.first, tokenOwner == state.caster, perOwner.tapped, perOwner.pt);
                facts.controllerId = tokenOwner->getPlayerId();
                tokenFactsList.append(facts);
                ++tokenCount;
            }
        }
        if (perOwner.counterAmount > 0 && !perOwner.counterType.isEmpty()) {
            hasCounters = true;
        }
    }
    if (tokenFactsList.isEmpty()) {
        return {};
    }
    for (const auto &entry : eachCard) {
        const QList<rules::ScriptAbility> passLinks = plan.instantiateCard(entry.second->getPlayerId());
        const rules::ScriptAbility *passToken = nullptr;
        const rules::ScriptAbility *passFight = nullptr;
        if (!findTokenFight(passLinks, &passToken, &passFight)) {
            return {};
        }
        EffectPlanContext checkCtx = tokenCtx;
        checkCtx.tokenFightDeathModeled = true; // the exact shape is the deferred group
        if (const QString reason = effecthandlers::tokenFightRefusal(checkCtx, *passFight, entry.first, entry.second,
                                                                     tokenFactsList.last(), tokenCount, hasCounters);
            !reason.isEmpty()) {
            return reason;
        }
    }
    return {};
}

bool expandRepeatEachCards(ExpansionState &state,
                           const rules::ScriptAbility &link,
                           int depth,
                           const rules::RepeatEachPlan &plan,
                           bool deferLoopGate)
{
    // The chain once for each card, its controller standing in for RememberedController.
    QList<std::pair<Server_Card *, Server_Player *>> eachCard;
    if (plan.over == rules::RepeatEachPlan::Over::DefinedCards) {
        Server_Card *selfCard = state.sourcePermanent ? state.sourcePermanent : state.card;
        Server_Player *owner =
            selfCard->getZone() ? dynamic_cast<Server_Player *>(selfCard->getZone()->getPlayer()) : nullptr;
        if (!owner) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("%1 has no controller to repeat for; resolve it by hand").arg(nameOf(selfCard));
            return true;
        }
        eachCard.append({selfCard, owner});
    } else {
        // The pool may name combat words (`Creature.attacking Player`,
        // `Creature.attackingYouOrYourPW`): parse them as a board that fills them does, fill each card's
        // combat facts below, and refuse rather than skip an Unknown answer.
        const rules::ValidSelector selector = rules::ValidSelector::parse(plan.cardsValid, {.allowCombatRefs = true});
        for (Server_Player *p : state.players) {
            // Zone$ may name several zones (Scythe Specter's discarded card is
            // looked for in every zone): scan each of them, in the script's order.
            for (const QString &zoneName : plan.zones) {
                const Server_CardZone *zone = p->getZones().value(zoneName);
                for (Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(each)) {
                        continue; // PHASING
                    }
                    rules::CardFacts facts = factsOf(state.library, each, p == state.caster,
                                                     state.sourcePermanent && each == state.sourcePermanent);
                    if (state.caster->getGame()) {
                        serverrules::fillCombatRelations(facts, each, state.sourcePermanent, nullptr,
                                                         state.caster->getGame()->getCombat(), state.caster);
                    }
                    const rules::Match m = selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        state.halted = true;
                        state.prompts->refusal = QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                                     .arg(nameOf(each), plan.cardsValid);
                        return true;
                    }
                    if (m == rules::Match::Yes) {
                        eachCard.append({each, p});
                    }
                }
            }
        }
    }
    if (eachCard.size() * plan.chain.size() > effectsupport::kMaxRepeatLinks) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this repeats too many effects to plan; resolve it by hand");
        return true;
    }
    if (plan.damageFromCard) {
        // The damage is dealt by each iteration's card; its keywords are read live by the damage planner.
        // A card whose keywords can't be read stays manual.
        for (const auto &entry : eachCard) {
            const rules::CardFacts facts = factsOf(state.library, entry.first, entry.second == state.caster, false);
            if (!facts.keywordsKnown) {
                state.halted = true;
                state.prompts->refusal =
                    QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(entry.first));
                return true;
            }
        }
    }
    if (plan.chooseOrder && eachCard.size() > 1) {
        if (const QString reason = tokenFightPreflight(state, plan, eachCard); !reason.isEmpty()) {
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                                   QStringLiteral("Fight"), reason, QStringLiteral("resolve"));
            state.halted = true;
            state.prompts->refusal = reason;
            return true;
        }
        PromptSpec spec;
        spec.kind = PromptSpec::OrderCards;
        spec.min = int(eachCard.size());
        spec.max = int(eachCard.size());
        spec.text = QStringLiteral("Choose the order to repeat the effect for these cards (first happens first)");
        for (const auto &entry : eachCard) {
            PromptOption o;
            o.key = QStringLiteral("c%1_%2")
                        .arg(entry.second->getPlayerId())
                        .arg(entry.first->getId()); // ids repeat across players
            o.label = nameOf(entry.first);
            o.playerId = entry.second->getPlayerId();
            o.zoneName = plan.zones.isEmpty() ? QString(ZoneNames::TABLE) : plan.zones.first();
            o.cardId = entry.first->getId();
            spec.options.append(o);
        }
        QStringList order;
        if (!state.ask(spec, order)) {
            return true;
        }
        QList<std::pair<Server_Card *, Server_Player *>> ordered;
        for (const QString &key : order) {
            for (const auto &entry : eachCard) {
                if (key == QStringLiteral("c%1_%2").arg(entry.second->getPlayerId()).arg(entry.first->getId())) {
                    ordered.append(entry);
                }
            }
        }
        if (ordered.size() != eachCard.size()) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("the order given doesn't cover every card; resolve it by hand");
            return true;
        }
        eachCard = ordered;
    }
    const int repeatGroup = state.repeatGroups++;
    if (deferLoopGate) {
        state.repeatLoopGates.insert(repeatGroup, link);
    }
    if (plan.clearRememberedBeforePasses) {
        // ClearRemembered$ on a loop that is not over the remembered set: the set is cleared once before
        // the first pass (the subjects are already taken above), so the chain's own Remember writes
        // accumulate across the passes.
        state.chain.append(rules::CleanupLink{.clearRemembered = true}.toAbility());
    }
    int pass = 0;
    for (const auto &entry : eachCard) {
        const int passFrom = int(state.chain.size());
        rules::CardFacts cardFacts;
        bool wantsPower = false;
        bool wantsCmc = false;
        for (const rules::RepeatEachPlan::Amount &amount : plan.amounts) {
            if (amount.card) {
                (amount.stat == QLatin1String("CardManaCost") ? wantsCmc : wantsPower) = true;
            }
        }
        if (wantsPower || wantsCmc) {
            // The amount reads this iteration's card (Remembered$CardPower and kin).
            cardFacts = factsOf(state.library, entry.first, entry.second == state.caster, false);
            if ((wantsPower && !cardFacts.powerKnown) || (wantsCmc && !cardFacts.cmcKnown)) {
                state.halted = true;
                state.prompts->refusal = QStringLiteral("can't tell the power or mana value of %1; resolve it by hand")
                                             .arg(nameOf(entry.first));
                return true;
            }
        }
        const auto cardStat = [&cardFacts](const QString &stat) {
            return stat == QLatin1String("CardPower")       ? cardFacts.power
                   : stat == QLatin1String("CardToughness") ? cardFacts.toughness
                                                            : cardFacts.cmc;
        };
        for (const rules::ScriptAbility &each_link : plan.instantiateCard(entry.second->getPlayerId(), cardStat)) {
            expandLink(state, each_link, depth + 1);
            if (state.halted) {
                return true;
            }
        }
        tagRepeatPass(state, passFrom, int(state.chain.size()), repeatGroup, pass++);
        state.repeatPassCards[repeatGroup].append(entry.first);
        if (plan.useImprinted) {
            state.repeatPassImprinted.insert(repeatGroup);
        }
        if (plan.clearRemembered) {
            state.repeatPassClear.insert(repeatGroup);
        }
    }
    return false;
}

bool expandRepeatEachPlayers(ExpansionState &state,
                             const rules::ScriptAbility &link,
                             int depth,
                             const rules::RepeatEachPlan &plan,
                             bool deferLoopGate)
{
    if (plan.amountFromVotes && !state.playerVoted) {
        // No earlier vote over players kept the counts this loop reads.
        gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                               QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.votes-unknown"),
                               QStringLiteral("resolve"));
        state.halted = true;
        state.prompts->refusal =
            QStringLiteral("the votes this effect repeats for can't be worked out; resolve it by hand");
        return true;
    }
    QList<Server_Player *> each;
    int defendingId = -1;
    if (plan.who == rules::RepeatEachPlan::Who::OpponentsExceptDefender) {
        // MYRIAD: every opponent but the one the attacker is attacking. The attack event carries that
        // player; a trigger copied with no event of its own has none, so it stays manual.
        defendingId = state.card && state.card->isOfferedTrigger() ? state.card->getOfferedEvent().defendingPlayer : -1;
        if (defendingId < 0) {
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                                   QStringLiteral("RepeatEach"),
                                   QStringLiteral("repeat:RepeatEach.no-defending-player"), QStringLiteral("resolve"));
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("the player this attacker is attacking isn't known; resolve it by hand");
            return true;
        }
    }
    if (plan.who == rules::RepeatEachPlan::Who::Spec) {
        // A player filter (lost life this turn, noted, hand size): the shared player reader names them.
        EffectPlanContext whoContext;
        whoContext.game = state.game;
        whoContext.caster = state.caster;
        whoContext.library = &state.library;
        whoContext.spell = state.card;
        whoContext.svars = &state.expandedSvars;
        whoContext.sourcePermanent = state.sourcePermanent;
        whoContext.players = state.players;
        QList<Server_Player *> named;
        const QString why =
            definedresolver::resolvePlayers(rules::PlayerSpec::parse(plan.playersForm), whoContext, named);
        if (!why.isEmpty()) {
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                                   QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.players"),
                                   QStringLiteral("resolve"));
            state.halted = true;
            state.prompts->refusal = why;
            return true;
        }
        // Turn order, as the other player loops.
        for (Server_Player *p : state.players) {
            if (named.contains(p) && !p->getConceded()) {
                each.append(p);
            }
        }
    }
    for (Server_Player *p : state.players) {
        if (plan.who == rules::RepeatEachPlan::Who::Allies || plan.who == rules::RepeatEachPlan::Who::Spec) {
            break; // Allies: no teams, so no pass; Spec: already named above
        }
        if (plan.who == rules::RepeatEachPlan::Who::You
                ? p != state.caster
                : plan.who != rules::RepeatEachPlan::Who::Players && p == state.caster) {
            continue;
        }
        if (defendingId >= 0 && p->getPlayerId() == defendingId) {
            continue;
        }
        each.append(p);
    }
    if (!plan.startingWith.isEmpty()) {
        each = effectsupport::inTurnOrderFrom(state.game, each, state.caster,
                                              plan.startingWith == QLatin1String("Opponent"));
    }
    if (each.isEmpty()) {
        // No pass runs (a Myriad creature attacking the only opponent makes no copy): the loop resolves
        // to nothing, so the trigger is still automated rather than refused as having no effect.
        state.choiceResolvedToNoOp = true;
    }
    if (each.size() * plan.chain.size() > effectsupport::kMaxRepeatLinks) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this repeats too many effects to plan; resolve it by hand");
        return true;
    }
    // An earlier link whose own condition already fails runs nothing, so it can't disturb this
    // count (Vona's Hunger: the one-creature sacrifice is gated EQ0 and the share loop EQ1 on the same
    // X). Measure each gated link as the resolve reads it and leave out the ones that don't run.
    QList<rules::ScriptAbility> disturbing;
    for (const rules::ScriptAbility &each : std::as_const(state.chain)) {
        if (rules::ExpandLinkSpec(each).hasConditionCheckSVar()) {
            EffectPlanContext gateContext;
            gateContext.game = state.game;
            gateContext.caster = state.caster;
            gateContext.library = &state.library;
            gateContext.spell = state.card;
            gateContext.svars = &state.expandedSvars;
            gateContext.sourcePermanent = state.sourcePermanent;
            gateContext.players = state.players;
            gateContext.plannedAscend = state.spellAscends;
            int left = 0;
            if (effectsupport::amountOf(each, QStringLiteral("ConditionCheckSVar"), gateContext, &left)) {
                const std::optional<bool> holds = guardedeffect::svarGateResult(each, left, gateContext);
                if (holds && !*holds) {
                    continue; // its condition fails: the link does nothing
                }
            }
        }
        disturbing.append(each);
    }
    // countsDisturbedBy() lets a return of basic lands by when the count asks for another colour
    // or land type; one of the lands actually on the board may still be what it counts.
    bool landReturnTouchesCount = false;
    for (const rules::ScriptAbility &earlier : std::as_const(disturbing)) {
        if (rules::linkfacts::basicLandsMoved(earlier).isEmpty()) {
            continue;
        }
        for (const rules::RepeatEachPlan::Amount &amount : plan.amounts) {
            landReturnTouchesCount =
                landReturnTouchesCount ||
                (amount.count &&
                 basicLandMoveTouches(state.game, state.library, state.caster, earlier,
                                      amount.stat.section(QLatin1Char(' '), 1).section(QLatin1Char('/'), 0, 0)));
        }
    }
    if (landReturnTouchesCount || plan.countsDisturbedBy(disturbing)) {
        state.halted = true;
        state.prompts->refusal =
            QStringLiteral("this counts cards an earlier part of the effect may change; resolve it by hand");
        return true;
    }
    const int repeatGroup = state.repeatGroups++;
    if (deferLoopGate) {
        state.repeatLoopGates.insert(repeatGroup, link);
    }
    int pass = 0;
    for (Server_Player *p : each) {
        if (plan.optionalForEachPlayer) {
            // Each player of the loop may decline their pass. The pass player
            // answers, and a declined pass is simply not planned (its counter stays as it was).
            const QString text = rules::ExpandLinkSpec(link).repeatOptionalMessage().trimmed();
            PromptSpec spec = confirmPrompt(
                p->getPlayerId(), text.isEmpty() ? QStringLiteral("Do you want this effect to happen for you?") : text);
            QStringList keys;
            if (!state.ask(spec, keys)) {
                // Unanswered: the resolve pauses at the question and is planned again with the
                // answer. ask() set halted; this expansion lambda returns void, so the loop stops
                // and the halt check after it ends the expansion.
                break;
            }
            if (keys.value(0) != QLatin1String("yes")) {
                continue;
            }
        }
        const int passFrom = int(state.chain.size());
        const auto stat = [&](const QString &name) { return repeatPlayerStat(state, p, name, &plan.countSvars); };
        for (rules::ScriptAbility each_link : plan.instantiate(p->getPlayerId(), stat)) {
            if (plan.amountFromVotes) {
                each_link = voteexpand::withVotes(each_link, state.playerVoteCounts.value(p->getPlayerId()));
            }
            if (rules::ExpandLinkSpec(each_link).hasUnlessCost() &&
                rules::UnlessSpec::parse(each_link, &state.expandedSvars).readsChosenNumber) {
                // The chain walk judged this pass body (its picker is the payer), so a late unless
                // in it may sit on a store link too.
                state.unlessPerPassNext = true;
            }
            expandLink(state, each_link, depth + 1);
            if (state.halted) {
                return true;
            }
        }
        tagRepeatPass(state, passFrom, int(state.chain.size()), repeatGroup, pass++);
        state.repeatPassPlayers[repeatGroup].append(p);
    }
    if (state.halted) {
        return true;
    }
    return false;
}

bool expandRepeatEach(ExpansionState &state, const rules::ScriptAbility &link, int depth, bool deferLoopGate)
{
    // The sub-ability chain once for each player, the player standing in for Player.IsRemembered.
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(link, state.expandFace->svars);
    if (rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True") &&
        plan.over != rules::RepeatEachPlan::Over::Types) {
        // The caster's one "may" before the passes. The passes are spliced here, ahead of the generic
        // Optional$ prompt, so ask it now; a declined loop runs no pass and only its SubAbility$ goes on.
        const QString optionalText = rules::ExpandLinkSpec(link).optionPrompt().trimmed();
        PromptSpec optionalSpec =
            confirmPrompt(-1, optionalText.isEmpty() ? QStringLiteral("Do you want to do this?") : optionalText);
        QStringList optionalKeys;
        if (!state.ask(optionalSpec, optionalKeys)) {
            return true;
        }
        if (optionalKeys.value(0) != QLatin1String("yes")) {
            state.choiceResolvedToNoOp = true;
            followSubAbility(state, depth, link);
            return true;
        }
    }
    if (plan.deferred) {
        // The cards are the earlier link's targets, read after this expansion; the link stays
        // in the chain as a marker and is spliced once the arrows are read (spliceDeferredRepeats below).
        state.chain.append(link);
        followSubAbility(state, depth, link);
        return true;
    }
    if (plan.over == rules::RepeatEachPlan::Over::Types) {
        // One pass per distinct card type of the pool, the type framed as ChosenType. The
        // resolver has no pass list for types yet; refuse instead of running the chain over every card of
        // the zone.
        gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                               QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.types"),
                               QStringLiteral("resolve"));
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this repeats an effect for each card type, which the server "
                                                "can't plan yet; resolve it by hand");
        return true;
    }
    if (plan.over != rules::RepeatEachPlan::Over::Players) {
        return expandRepeatEachCards(state, link, depth, plan, deferLoopGate);
    }
    return expandRepeatEachPlayers(state, link, depth, plan, deferLoopGate);
}

bool expandRepeat(ExpansionState &state, const rules::ScriptAbility &link, int depth)
{
    const qsizetype passStart = state.chain.size();
    bool lazy = false;
    EffectPlanContext repeatContext;
    repeatContext.game = state.game;
    repeatContext.caster = state.caster;
    repeatContext.library = &state.library;
    repeatContext.spell = state.card;
    repeatContext.svars = &state.expandedSvars;
    repeatContext.sourcePermanent = state.sourcePermanent;
    repeatContext.plannedAscend = state.spellAscends;
    if (state.lateRepeatGate) {
        repeatContext.remembered = &state.expansionRemembered; // the number an earlier ChooseNumber picked
    }
    effectsupport::repeatPasses(
        link, repeatContext, state.players, &state.halted, &state.prompts->refusal,
        [&](const rules::ScriptAbility &pass) { expandLink(state, pass, depth + 1); }, &lazy);
    if (!state.halted && rules::ExpandLinkSpec(link).hasMaxRepeat()) {
        repeatContext.players = state.players;
        if (effectsupport::readCount(link, QStringLiteral("MaxRepeat"), repeatContext) == 0) {
            state.choiceResolvedToNoOp = true; // no pass runs, and no marker asks about a later one
            lazy = false;
        }
    }
    QList<rules::ScriptAbility> raw;
    if (lazy && !state.halted) {
        for (QString key = rules::ExpandLinkSpec(link).repeatSubAbility().trimmed(); !key.isEmpty();) {
            const rules::ScriptAbility one = rules::ScriptAbility::parse(state.expandedSvars.value(key));
            raw.append(one);
            key = rules::ExpandLinkSpec(one).subAbility().trimmed();
        }
    }
    // An Optional$ / UnlessCost$ link may sit inside a coin or die branch rather than on the SubAbility$
    // chain (Crooked Scales' lose-the-flip Destroy), so the branches are walked too.
    bool branchAsks = false;
    {
        QSet<QString> seen;
        QStringList todo;
        // Every key that names another link: the coin, die, choice and fallback branches too.
        const auto branchKeys = [](const rules::ScriptAbility &one) {
            QStringList keys;
            for (const char *name : {"WinSubAbility", "LoseSubAbility", "SubAbility", "HeadsSubAbility",
                                     "TailsSubAbility", "FallbackAbility"}) {
                keys << one.param(QString::fromLatin1(name));
            }
            keys << rules::ExpandLinkSpec(one).choices().split(QLatin1Char(','));
            // ResultSubAbilities$ 1-9:Name,10-20:Name,Else:Name
            for (const QString &entry : rules::ExpandLinkSpec(one).resultSubAbilities().split(QLatin1Char(','))) {
                keys << entry.mid(entry.indexOf(QLatin1Char(':')) + 1);
            }
            return keys;
        };
        for (const rules::ScriptAbility &one : raw) {
            todo << branchKeys(one);
        }
        while (!todo.isEmpty() && !branchAsks) {
            const QString key = todo.takeLast().trimmed();
            if (key.isEmpty() || seen.contains(key)) {
                continue;
            }
            seen.insert(key);
            const rules::ScriptAbility one = rules::ScriptAbility::parse(state.expandedSvars.value(key));
            branchAsks = rules::ExpandLinkSpec(one).hasOptional() || rules::ExpandLinkSpec(one).hasUnlessCost();
            todo << branchKeys(one);
        }
    }
    // A pass whose only links were declined (Optional$ True) leaves nothing in the chain, but the marker
    // must still stand so the later passes are asked.
    const bool askingPass =
        branchAsks || std::any_of(raw.cbegin(), raw.cend(), [](const rules::ScriptAbility &one) {
            return rules::ExpandLinkSpec(one).hasOptional() || rules::ExpandLinkSpec(one).hasUnlessCost();
        });
    if (lazy && !state.halted && (state.chain.size() > passStart || askingPass)) {
        // Later passes are spliced raw from the SVars, so the first must have expanded as written (no
        // pick, confirm, branch or gate rewrote it).
        const qsizetype lead = rules::ExpandLinkSpec(link).hasValidTgts() ? 1 : 0;
        bool same = state.chain.size() - passStart == lead + raw.size();
        for (qsizetype i = 0; same && i < raw.size(); ++i) {
            same = state.chain.at(passStart + lead + i).api == raw.at(i).api &&
                   state.chain.at(passStart + lead + i).params == raw.at(i).params;
        }
        // A pass with a coin, die or choice was rewritten by its expansion; the marker then expands
        // each later pass the same way instead of splicing the raw SVars. An optional loop does it once the
        // player has said yes, so the next coin is not flipped before the answer.
        bool late = false;
        const bool optionalLoop = rules::isOptionalRepeat(link);
        if (!same || (askingPass && !optionalLoop)) {
            // So does a pass with an Optional$ / UnlessCost$ link (its question is asked then), but not in
            // an optional loop: there such a link stays by hand.
            late = std::any_of(raw.cbegin(), raw.cend(),
                               [](const rules::ScriptAbility &one) {
                                   return one.api == QLatin1String("RollDice") ||
                                          one.api == QLatin1String("FlipCoin") ||
                                          one.api == QLatin1String("GenericChoice") ||
                                          rules::ExpandLinkSpec(one).hasOptional() ||
                                          rules::ExpandLinkSpec(one).hasUnlessCost() ||
                                          one.api == QLatin1String("RepeatEach");
                               }) &&
                   std::none_of(raw.cbegin(), raw.cend(),
                                [&expandedSvars = state.expandedSvars, optionalLoop](const rules::ScriptAbility &one) {
                                    QSet<QString> seenBranches;
                                    return rules::linkOrBranchTargets(one, expandedSvars, seenBranches) ||
                                           (optionalLoop && (rules::ExpandLinkSpec(one).hasOptional() ||
                                                             rules::ExpandLinkSpec(one).hasUnlessCost())) ||
                                           one.api == QLatin1String("Repeat") || one.api == QLatin1String("Clash");
                                });
        }
        if (!same && !late) {
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), state.card->getName(), {},
                                   QStringLiteral("Repeat"), QStringLiteral("repeat:until.spliced-pass"),
                                   QStringLiteral("resolve"));
            state.halted = true;
            state.prompts->refusal = QStringLiteral("this repeated effect can't be planned; resolve it by hand");
            return true;
        }
        rules::ScriptAbility marker = link;
        if ((rules::isOptionalRepeat(link) || rules::passAsks(link, state.face->svars)) &&
            rules::ExpandLinkSpec(link).hasMaxRepeat()) {
            // The count is worked out once, before any pass has changed what it counts
            repeatContext.players = state.players;
            int most = 0;
            if (effectsupport::amountOf(link, QStringLiteral("MaxRepeat"), repeatContext, &most)) {
                marker.params.removeIf([](const auto &pair) { return pair.first == QLatin1String("MaxRepeat"); });
                marker.params.append({QStringLiteral("MaxRepeat"), QString::number(most)});
            }
        }
        for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt", "ConditionCheckSVar",
                                "ConditionSVarCompare", "OrOtherConditionSVarCompare"}) {
            marker.params.removeIf([&](const auto &pair) { return pair.first == QLatin1String(key); });
        }
        marker.params.append({QStringLiteral("__RepeatPass"), QStringLiteral("1")});
        marker.params.append({QStringLiteral("__RepeatLinks"), QString::number(state.chain.size() - passStart)});
        if (late) {
            resolvesegment::setLateLink(state.lateLinks, int(state.chain.size()),
                                        resolvesegment::LateLink::Why::RepeatPass);
        }
        state.chain.append(marker);
    }
    return false;
}

bool expandBranchLink(ExpansionState &state,
                      const rules::ScriptAbility &link,
                      const QMap<QString, QString> &linkSvars,
                      int depth)
{
    // Both sides join the chain tagged with the condition; the plan loop below keeps the side that
    // holds.
    // It stands when no earlier link writes a fact the count reads (link_facts.h, as the support check).
    rules::linkfacts::Writes earlierWrites;
    for (const rules::ScriptAbility &earlier : state.chain) {
        earlierWrites.add(earlier);
    }
    // A count of types is only as good as the board's types; when a static ability may change
    // them, any earlier effect disturbs it (the same rule as the guarded effects, link_condition_gate.cpp).
    rules::linkfacts::Reads branchReads = rules::linkfacts::branchReads(link, linkSvars);
    if (branchReads.facts.types && earlierWrites.any &&
        serverrules::anyTypeChangingStatic(state.players, state.library)) {
        branchReads.facts = rules::linkfacts::Facts::everything();
    }
    const bool disturbed = rules::linkfacts::conflicts(branchReads, earlierWrites);
    const rules::BranchPlan branch = rules::BranchPlan::parse(link, linkSvars);
    // An arm planned now but measured later: only when the count can be read again when the step runs,
    // every link of both arms is a plain built-in form a guard can wrap, and every link after the Branch is
    // neutral (so a skipped arm leaves nothing built on it). The shared BranchGate reads the condition once,
    // when the first arm step is reached, so an arm that changes the count cannot flip the other arm.
    bool guardedBranch = false;
    bool pausableBranch = false;
    bool memoryReadable = false;
    QString earlierApi;
    for (const rules::ScriptAbility &earlier : state.chain) {
        if (disturbed && !rules::linkfacts::Writes::isNeutral(earlier.api)) {
            earlierApi = earlier.api;
            break;
        }
    }
    // The cards an earlier link remembers are handed to the gate when its first step is planned,
    // unless a remember form leaves them pending (Token's groups). The parser's flow says the same.
    bool rememberedPlanned = false;
    bool rememberedPending = false;
    bool targetsMoved = false;
    for (const rules::ScriptAbility &earlier : state.chain) {
        bool remembers = false;
        for (const auto &pair : earlier.params) {
            remembers = remembers || (pair.first.startsWith(QLatin1String("Remember")) &&
                                      pair.second.trimmed() != QLatin1String("False"));
        }
        if (remembers) {
            (rules::linkPlansRememberedCards(earlier) ? rememberedPlanned : rememberedPending) = true;
            targetsMoved = targetsMoved || rules::linkMovesRememberedTargets(earlier);
        }
    }
    memoryReadable = rememberedPlanned && !rememberedPending && !targetsMoved;
    const QString checkName = rules::ExpandLinkSpec(link).branchConditionSVar().trimmed();
    guardedBranch = branch.reasons.isEmpty() && !branch.links.isEmpty() &&
                    !rules::svarReadsChainState(linkSvars.value(checkName, checkName), linkSvars, memoryReadable);
    for (const rules::ScriptAbility &sideLink : branch.links) {
        guardedBranch = guardedBranch && guardedeffect::canGuardArm(sideLink, &linkSvars, memoryReadable);
    }
    QString nextName = rules::ExpandLinkSpec(link).subAbility().trimmed();
    for (int hops = 0; hops < rules::kMaxSubAbilityHops && guardedBranch && !nextName.isEmpty(); ++hops) {
        const rules::ScriptAbility later = rules::ScriptAbility::parse(state.expandFace->svars.value(nextName));
        guardedBranch = later.isValid() && (rules::linkfacts::Writes::isNeutral(later.api) ||
                                            rules::linkfacts::Writes::isImprintedRest(later));
        nextName = rules::ExpandLinkSpec(later).subAbility().trimmed();
    }
    if (!earlierApi.isEmpty()) {
        // Or the plan pauses before the first arm link and measures each arm's own gate on the live
        // board; the arms stay untagged (no BranchGate) and the plan loop does the pausing.
        if (!guardedBranch) {
            QList<rules::ScriptAbility> after;
            QString afterName = rules::ExpandLinkSpec(link).subAbility().trimmed();
            for (int hops = 0; hops < rules::kMaxSubAbilityHops && !afterName.isEmpty(); ++hops) {
                const rules::ScriptAbility later =
                    rules::ScriptAbility::parse(state.expandFace->svars.value(afterName));
                if (!later.isValid()) {
                    break;
                }
                after.append(later);
                afterName = rules::ExpandLinkSpec(later).subAbility().trimmed();
            }
            QList<rules::ScriptAbility> before;
            for (const rules::ScriptAbility &earlier : state.chain) {
                before.append(earlier);
            }
            pausableBranch = rules::branchPausable(link, before, linkSvars, after);
        }
        if (!guardedBranch && !pausableBranch) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("this condition depends on what %1 did first (branch:after-%2); resolve it by hand")
                    .arg(earlierApi, earlierApi.toLower());
            return true;
        }
    }
    std::shared_ptr<guardedeffect::BranchGate> gate;
    const QString trueCompare = rules::ExpandLinkSpec(link).branchConditionSVarCompare(QStringLiteral("GE1")).trimmed();
    if (guardedBranch) {
        gate = std::make_shared<guardedeffect::BranchGate>();
        gate->check = rules::ExpandLinkSpec(link).branchConditionSVar().trimmed();
        gate->compare = trueCompare;
        gate->memoryReadable = memoryReadable;
        // With no earlier link disturbing the count (or none before the Branch), the planning board is the
        // board the Branch reads: take the shared verdict there and plan only the arm it selects.
        gate->precomputed = earlierApi.isEmpty();
        state.branchGates.append(gate);
    }
    // The arm links of this Branch share one verdict, keyed on where the Branch starts in the chain.
    const QString pausedBranchId = QString::number(state.chain.size());
    for (const rules::ScriptAbility &sideLink : branch.links) {
        const int before = int(state.chain.size());
        // An arm link's "may" waits until the plan reads the Branch on the live board.
        const bool lateOptionalBefore = state.lateOptionalArm;
        state.lateOptionalArm = pausableBranch;
        expandLink(state, sideLink, depth + 1);
        state.lateOptionalArm = lateOptionalBefore;
        if (state.halted) {
            return true;
        }
        if (pausableBranch) {
            // The plan reads this Branch's gate once, at the first arm link it reaches, and keeps that
            // verdict for the arm's later links (a planned RemoveCounter must not flip the rest of the arm).
            for (int i = before; i < int(state.chain.size()); ++i) {
                if (!state.chain[i].has(rules::pausedBranchKey())) {
                    state.chain[i].params.append({rules::pausedBranchKey(), pausedBranchId});
                }
            }
        }
        if (gate) {
            const bool trueArm = rules::ExpandLinkSpec(sideLink).conditionSVarCompare().trimmed() == trueCompare;
            for (int i = before; i < int(state.chain.size()); ++i) {
                state.branchTags.insert(i, {int(state.branchGates.size()) - 1, trueArm});
            }
        }
    }
    return false;
}

bool expandCastTimeCharm(ExpansionState &state, const rules::ScriptAbility &link, const QStringList &modes, int depth)
{
    // The caster chose the modes when casting (CR 601.2b); they are fixed while the spell
    // is on the stack, so resolving uses them and asks nothing (a target that became illegal fizzles it).
    QStringList chosen;
    if (rules::ExpandLinkSpec(link).canRepeatModes().trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) ==
        0) {
        // The same mode may be picked more than once; each pick runs in the order it was
        // made.
        for (const QString &mode : state.card->getCastModes()) {
            if (modes.contains(mode) && state.expandFace->svars.contains(mode)) {
                chosen.append(mode);
            }
        }
    } else {
        for (const QString &mode : modes) {
            if (state.card->getCastModes().contains(mode.trimmed()) &&
                state.expandFace->svars.contains(mode.trimmed())) {
                chosen.append(mode.trimmed());
            }
        }
    }
    if (state.card->getTeamwork() == 0 && state.card->getExtraCostChoice() == 0) {
        // The modes were chosen for a cost that the caster now says wasn't paid. Their number is
        // judged again; which mode to drop is the players' choice, so too many are not resolved.
        EffectPlanContext numberContext;
        numberContext.game = state.game;
        numberContext.caster = state.caster;
        numberContext.library = &state.library;
        numberContext.spell = state.card;
        numberContext.svars = &state.expandedSvars;
        numberContext.players = state.players;
        int allowed = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("CharmNum"), numberContext, &allowed, QStringLiteral("1")) ||
            chosen.size() > allowed) {
            state.halted = true;
            state.prompts->refusal = QStringLiteral("more modes were chosen than this spell takes without its "
                                                    "teamwork cost; resolve it by hand");
            return true;
        }
    }
    if (chosen.isEmpty()) {
        state.choiceResolvedToNoOp = true;
    }
    state.charmModeChosen = state.charmModeChosen || !chosen.isEmpty();
    if (!chosen.isEmpty()) {
        // Noted when the plan commits, so a pause or refusal later in planning faces no dilemma;
        // kept on fizzle because modes are chosen on cast (CR 601.2b).
        state.deferredNotes.append({[game = state.game, chooserId = state.caster->getPlayerId()](GameEventStorage &) {
                                        game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooserId, 0);
                                    },
                                    /*keepOnFizzle=*/true});
    }
    for (const QString &key : chosen) {
        const rules::ScriptAbility parsed = charmModeLink(state, link, key);
        expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
    }
    return true;
}

bool expandCharm(ExpansionState &state,
                 const rules::ScriptAbility &link,
                 int depth,
                 const std::function<void(const QString &)> &queueRandomCharmNote)
{
    QStringList keys;
    const QStringList modes = rules::ExpandLinkSpec(link).choices().split(',', Qt::SkipEmptyParts);
    if (state.card->getCastModesChosen() && !state.card->isOfferedAbility() && !state.card->isOfferedTrigger()) {
        return expandCastTimeCharm(state, link, modes, depth);
    }
    // CharmNum$ / MinCharmNum$ may be an SVar or Count$ expression (Count$Kicked, Count$Compare
    // ...), worked out now from the board and the spell's recorded kick count; one that can't be is manual.
    EffectPlanContext charmContext;
    charmContext.game = state.game;
    charmContext.caster = state.caster;
    charmContext.library = &state.library;
    charmContext.spell = state.card;
    charmContext.svars = &state.expandedSvars;
    charmContext.readLibraryCards = &state.prompts->readLibraryCards;
    charmContext.sourcePermanent = state.sourcePermanent;
    charmContext.players = state.players;
    charmContext.plannedAscend = state.spellAscends;
    int most = 1;
    if (!effectsupport::amountOf(link, QStringLiteral("CharmNum"), charmContext, &most, QStringLiteral("1"))) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("can't work out how many modes this spell takes (CharmNum$ %1); "
                                                "resolve it by hand")
                                     .arg(rules::ExpandLinkSpec(link).charmNum().trimmed());
        return true;
    }
    int least = most;
    if (!effectsupport::amountOf(link, QStringLiteral("MinCharmNum"), charmContext, &least, QString::number(most))) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("can't work out the fewest modes this spell takes (MinCharmNum$ %1); "
                                                "resolve it by hand")
                                     .arg(rules::ExpandLinkSpec(link).minCharmNum().trimmed());
        return true;
    }
    most = qMax(0, most);
    least = qBound(0, least, most);
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.text =
        QStringLiteral("Choose %1").arg(most == 1 && least == 1 ? QStringLiteral("a mode") : QStringLiteral("modes"));
    bool readable = !modes.isEmpty();
    // Charm Pawprint: each mode weighs `Pawprint$`; the picks' weights may add up to the budget at most.
    const int pawprintBudget = rules::ExpandLinkSpec(link).pawprint().trimmed().toInt();
    for (const QString &mode : modes) {
        int weight = 0;
        const QString key = mode.trimmed();
        const rules::ScriptAbility modeLink = rules::ScriptAbility::parse(state.expandFace->svars.value(key));
        readable = readable && modeLink.isValid();
        if (!readable) {
            break;
        }
        if (rules::ExpandLinkSpec(modeLink).hasModeCost() &&
            (link.kind != QLatin1String("SP") || !rules::ModeCostSpec::parse(modeLink).valid)) {
            readable = false;
            break;
        }
        // A mode can't be chosen when one of its targeted effects has nothing legal to target (rule 700.2a).
        bool legal =
            !effecthandlers::charmModeBarred(state.sourcePermanent, state.game, state.caster->getPlayerId(), link, key);
        rules::ScriptAbility step = modeLink;
        for (int hops = 0; hops < 8 && legal && step.isValid(); ++hops) {
            if (rules::ExpandLinkSpec(step).hasValidTgts() &&
                rules::ExpandLinkSpec(step).targetMin().trimmed() != QLatin1String("0")) {
                QStringList otherZones = targetZonesOf(step);
                QList<Target> candidates;
                bool unknownSeen = false;
                collectLegalTargets(state.library, state.caster, state.card, state.sourcePermanent, step, otherZones,
                                    state.players, hasComputableX(state.expandFace->svars), std::nullopt, candidates,
                                    unknownSeen);
                legal = !candidates.isEmpty() || unknownSeen;
            }
            const QString next = rules::ExpandLinkSpec(step).subAbility().trimmed();
            if (next.isEmpty() || !state.expandFace->svars.contains(next)) {
                break;
            }
            step = rules::ScriptAbility::parse(state.expandFace->svars.value(next));
        }
        if (legal) {
            QString label = rules::ExpandLinkSpec(modeLink).spellDescription(key);
            if (pawprintBudget > 0) {
                weight = rules::ExpandLinkSpec(modeLink).pawprint().trimmed().toInt();
                label = QStringLiteral("(%1 pawprint) %2").arg(weight).arg(label);
            }
            const QString modeCost = rules::ExpandLinkSpec(modeLink).modeCost().trimmed();
            const QString precost = rules::ExpandLinkSpec(modeLink).precostDesc().trimmed();
            if (!modeCost.isEmpty()) {
                label = precost.isEmpty() ? QStringLiteral("+%1 — %2").arg(modeCost, label)
                                          : QStringLiteral("%1 (+%2) — %3").arg(precost, modeCost, label);
            }
            PromptOption option;
            option.key = key;
            option.label = label;
            option.weight = weight;
            spec.options.append(option);
        }
    }
    if (!readable) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this spell's modes can't be read; resolve it by hand");
        return true;
    }
    const bool repeatModes =
        rules::ExpandLinkSpec(link).canRepeatModes().trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
    if (repeatModes ? (spec.options.isEmpty() && least > 0) : int(spec.options.size()) < least) {
        state.halted = true;
        state.prompts->refusal =
            QStringLiteral("this spell has no legal choice of modes (it needs %1, %2 can be chosen); "
                           "resolve it by hand")
                .arg(least)
                .arg(spec.options.size());
        return true;
    }
    // CanRepeatModes$: the same mode may be picked more than once, up to CharmNum$ picks in all.
    spec.repeatable = repeatModes && !spec.options.isEmpty();
    spec.max = spec.repeatable ? most : qMin(most, int(spec.options.size()));
    spec.min = qMin(least, spec.max);
    spec.budget = qMax(0, pawprintBudget);
    spec.charmMode = true;
    // `Random$ True` picks the modes with the server's RNG; `Random$ Compare` does so only
    // when `RandomCompareSVar$` compares true to `RandomCompare$` (LT1, EQ0, ...), and asks otherwise.
    const QString randomParam = rules::ExpandLinkSpec(link).random().trimmed();
    bool pickRandom = randomParam == QLatin1String("True");
    const auto refuseRandom = [&](const QString &why) {
        state.halted = true;
        const QString reason = QStringLiteral("can't pick the modes at random (%1); resolve it by hand").arg(why);
        gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, reason,
                               QStringLiteral("resolve"));
        state.prompts->refusal = reason;
    };
    if (randomParam == QLatin1String("Compare")) {
        rules::ConditionCompare cmp;
        int left = 0;
        int right = 0;
        if (!rules::ConditionCompare::parse(rules::ExpandLinkSpec(link).randomCompare(), cmp) ||
            !effectsupport::evalAmount(rules::ExpandLinkSpec(link).randomCompareSVar(), charmContext, &left)) {
            refuseRandom(QStringLiteral("the comparison can't be read"));
            return true;
        }
        right = cmp.value;
        if (!cmp.operandSVar.isEmpty() && !effectsupport::evalAmount(cmp.operandSVar, charmContext, &right)) {
            refuseRandom(QStringLiteral("the comparison's operand can't be read"));
            return true;
        }
        pickRandom = cmp.test(left, right);
    }
    if (pickRandom) {
        if (!rng) {
            refuseRandom(QStringLiteral("the server has no RNG"));
            return true;
        }
        keys.clear();
        QList<PromptOption> pool = spec.options;
        int budgetLeft = spec.budget;
        // The draws stay on the spell, keyed by this link's place in the expanded
        // chain (a RepeatEach pass plans it at another place) and by what each draw is for, so a replan or
        // an undo-and-redo picks the same modes instead of drawing anew. Negative: dice rolls count from 0.
        const QString drawShape = link.api + QLatin1Char('|') + modes.join(QLatin1Char(',')) + QLatin1Char('#') +
                                  QString::number(state.chain.size()) + QLatin1Char('.') +
                                  QString::number(state.randomCharmsPlanned++);
        const auto draw = [&](const QString &what, int span) {
            const int key = -(10000000 + int(qHash(drawShape + QLatin1Char('.') + what) % 900000));
            return effectsupport::keptRandomPick(state.card, key, span);
        };
        // MinCharmNum$ below CharmNum$ draws how many modes to take between the two (Forge's
        // CharmEffect does the same for Random), instead of always taking the most.
        const int countSpan = spec.max - spec.min + 1;
        const int count = countSpan > 1 ? spec.min + draw(QStringLiteral("count"), countSpan) : spec.max;
        for (int pick = 0; pick < count && !pool.isEmpty(); ++pick) {
            QList<int> candidates;
            for (int i = 0; i < pool.size(); ++i) {
                if (spec.budget <= 0 || pool[i].weight <= budgetLeft) {
                    candidates.append(i);
                }
            }
            if (candidates.isEmpty()) {
                break;
            }
            const int chosen = candidates[draw(QStringLiteral("pick%1").arg(pick), int(candidates.size()))];
            keys.append(pool[chosen].key);
            budgetLeft -= pool[chosen].weight;
            if (!spec.repeatable) {
                pool.removeAt(chosen);
            }
        }
        if (keys.size() < spec.min) {
            refuseRandom(QStringLiteral("not enough modes fit the pawprint budget"));
            return true;
        }
        {
            // Tell the table what the game drew: the modes are otherwise invisible. Said when the plan
            // commits (once per resolve), not when it is planned, since a plan that pauses is planned again.
            for (const QString &key : std::as_const(keys)) {
                QString label = key;
                for (const PromptOption &o : std::as_const(spec.options)) {
                    if (o.key == key) {
                        label = o.label;
                        break;
                    }
                }
                while (label.endsWith(QLatin1Char('.'))) {
                    label.chop(1); // mode descriptions end with a period; the sentence adds its own
                }
                queueRandomCharmNote(label);
            }
        }
    } else if (spec.max > 0 && !state.ask(spec, keys)) { // with no mode to choose nobody is asked
        return true;
    }
    if (keys.isEmpty()) {
        state.choiceResolvedToNoOp = true;
    }
    state.charmModeChosen = state.charmModeChosen || !keys.isEmpty();
    if (!keys.isEmpty()) {
        // Choosing modes is facing a dilemma (Mode$ FacesDilemma); Random$ True only for a random pick.
        // Kept on fizzle because modes are chosen on cast (CR 601.2b).
        state.deferredNotes.append({[game = state.game, chooserId = state.caster->getPlayerId(),
                                     random = pickRandom ? 1 : 0](GameEventStorage &) {
                                        game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooserId,
                                                              random);
                                    },
                                    /*keepOnFizzle=*/true}); // When the plan commits
    }
    expandLink(state, effecthandlers::charmMemoryLink(link, keys), depth + 1);
    if (spec.repeatable) {
        for (const QString &picked : keys) { // each pick runs, in the order made
            const rules::ScriptAbility parsed = charmModeLink(state, link, picked);
            expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
            if (state.halted) {
                return true;
            }
        }
    } else {
        for (const PromptOption &o : spec.options) {
            if (keys.contains(o.key)) {
                const rules::ScriptAbility parsed = charmModeLink(state, link, o.key);
                expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
            }
        }
    }
    return false;
}

bool expandGenericChoice(ExpansionState &state, const rules::ScriptAbility &link, int depth)
{
    QStringList keys;
    if (choiceWaitsForReveal(state, link)) {
        // The choosers must see what the earlier PeekAndReveal shows, so the choice is not
        // asked while the chain is expanded. The link stays in the chain; the resolve runs the links before it,
        // pauses, and the resumed segment asks the choosers and splices the picked branches in (see the
        // GenericChoice handler of runResolveSegment).
        state.chain.append(link);
        followSubAbility(state, depth, link);
        return true;
    }
    // Each chooser (the controller, or the players Defined$ names) picks one Choices$ SVar; the
    // picked sub-ability chain is spliced in, once per chooser, exactly as a Charm mode is. Nothing has changed
    // on the board until every answer is in, so cancel and undo need no cleanup.
    const QStringList choiceNames = rules::ExpandLinkSpec(link).choices().split(',', Qt::SkipEmptyParts);
    const QString whoChooses = rules::ExpandLinkSpec(link).defined().trimmed();
    QList<Server_Player *> choosers;
    const bool ownTarget = rules::ExpandLinkSpec(link).hasValidTgts();
    const QString ownValid = rules::ExpandLinkSpec(link).validTgts().trimmed();
    if (ownTarget && whoChooses.isEmpty() && rules::TargetSpec::parse(ownValid).players != rules::TargetSpec::None) {
        // "target opponent chooses": the targeted player makes the pick. The arrow is read now, because
        // the choice is asked before the targets of the resolve are read.
        QList<Target> read;
        QStringList dropped;
        QString why;
        bool waitsForArrow = false;
        const QList<Server_Arrow *> drawn = arrowsFrom(state.caster, state.card);
        if (!drawn.isEmpty()) {
            why = readLinkTargets(state.library, state.caster, state.card, state.sourcePermanent, link, drawn, read,
                                  dropped, {}, false);
        } else {
            bool unknownSeen = false;
            collectLegalTargets(state.library, state.caster, state.card, state.sourcePermanent, link, {}, state.players,
                                false, std::nullopt, read, unknownSeen);
            if (unknownSeen || read.size() != 1) {
                why = QStringLiteral("this choice is made by a target player; draw an arrow to that player");
                waitsForArrow = true;
            }
        }
        if (why.isEmpty() && (read.size() != 1 || !read.first().player)) {
            why = QStringLiteral("this choice needs one targeted player; resolve it by hand");
        }
        if (!why.isEmpty()) {
            state.halted = true;
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, why,
                                   QStringLiteral("resolve"));
            state.prompts->refusal = waitsForArrow ? gaplog::waitingForPlayer(why) : why;
            return true;
        }
        choosers.append(read.first().player);
    } else if (whoChooses.isEmpty()) {
        choosers.append(state.caster);
    } else {
        choosers = state.definedPlayers(whoChooses);
        if (!state.definedRefusal.isEmpty()) {
            state.halted = true;
            state.prompts->refusal = state.definedRefusal;
            return true;
        }
    }
    QList<std::pair<QString, QString>> choiceOptions;
    bool readable = !choiceNames.isEmpty();
    for (const QString &name : choiceNames) {
        const QString key = name.trimmed();
        const rules::ScriptAbility choiceLink = rules::ScriptAbility::parse(state.expandFace->svars.value(key));
        readable = readable && choiceLink.isValid();
        if (!readable) {
            break;
        }
        choiceOptions.append({key, rules::ExpandLinkSpec(choiceLink).spellDescription(key)});
    }
    if (!readable) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this effect's choices can't be read; resolve it by hand");
        return true;
    }
    if (choosers.isEmpty()) {
        state.choiceResolvedToNoOp = true;
    }
    if (ownTarget) {
        // The choice's own target rides on a TargetOnly link ahead of the picked choice, so it is read
        // with the other arrows and the choice reads it as Defined$ Targeted. It changes nothing itself.
        rules::TargetOnlyLink carrier{.validTgts = ownValid};
        const rules::ExpandLinkSpec linkSpec(link);
        for (const QString &key : {QStringLiteral("TargetMin"), QStringLiteral("TargetMax")}) {
            if (linkSpec.hasNamed(key)) {
                const QString value = linkSpec.named(key).trimmed();
                if (key == QLatin1String("TargetMin")) {
                    carrier.targetMin = value;
                } else {
                    carrier.targetMax = value;
                }
            }
        }
        state.chain.append(carrier.toAbility());
        state.expandedHasTarget = true;
    }
    // TempRemember$ Chooser: the picked branch (and the fallback) read the chooser as `Remembered`. The
    // binding is written into the spliced link, so it lives and is undone with the chain. `Player.IsRemembered`
    // in a branch always names the chooser (it runs for them); a bare `Remembered` only with TempRemember$.
    const bool tempRemember = rules::ExpandLinkSpec(link).hasTempRemember();
    const QString fallbackName = rules::ExpandLinkSpec(link).fallbackAbility().trimmed();
    const auto boundBranch = [&](const QString &svarName, const Server_Player *chooser) {
        const rules::ScriptAbility parsed = rules::ScriptAbility::parse(state.expandFace->svars.value(svarName));
        rules::ScriptAbility bound = rules::bindTempRememberedChooser(parsed, chooser->getPlayerId(), tempRemember);
        if (tempRemember && rules::ExpandLinkSpec(bound).hasNoteCardsFor()) {
            // Stale notes: the chooser's pick replaces what they chose before, so a note an earlier cast left
            // under another branch's name does not count again (Seize the Spotlight never clears its notes).
            QStringList others;
            for (const QString &other : choiceNames) {
                const QString siblingName =
                    rules::ExpandLinkSpec(rules::ScriptAbility::parse(state.expandFace->svars.value(other.trimmed())))
                        .cardsNotedFor()
                        .trimmed();
                if (!siblingName.isEmpty() && siblingName != rules::ExpandLinkSpec(bound).cardsNotedFor().trimmed()) {
                    others << siblingName;
                }
            }
            if (!others.isEmpty()) {
                bound.params.append({QStringLiteral("__DropNotedFor"), others.join(QLatin1Char(','))});
            }
        }
        return bound;
    };
    const auto expandBranch = [&](const QString &svarName, const Server_Player *chooser) {
        const TempChooser saved = state.tempChooser;
        state.tempChooser = {true, chooser->getPlayerId(), tempRemember};
        // A picked branch that is not the optional Repeat, beside a sibling that is, runs without the
        // loop, so the memory the loop would have written is produced and empty (as a skipped link leaves it):
        // a later `Defined$ Remembered` link reads that empty set instead of finding no remembering link.
        if (!rules::isOptionalRepeat(rules::ScriptAbility::parse(state.expandFace->svars.value(svarName)))) {
            for (const QString &sibling : choiceNames) {
                if (sibling.trimmed() != svarName && rules::isOptionalRepeat(rules::ScriptAbility::parse(
                                                         state.expandFace->svars.value(sibling.trimmed())))) {
                    state.delayedRemembers = true;
                    break;
                }
            }
        }
        expandLink(state, boundBranch(svarName, chooser), depth + 1);
        state.tempChooser = saved;
    };
    if (!fallbackName.isEmpty() && !state.expandFace->svars.contains(fallbackName)) {
        state.halted = true;
        const QString why = QStringLiteral("this choice's fallback can't be read; resolve it by hand");
        gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, why,
                               QStringLiteral("resolve"));
        state.prompts->refusal = why;
        return true;
    }
    for (Server_Player *chooser : choosers) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.responderId = chooser->getPlayerId();
        spec.text =
            rules::ExpandLinkSpec(link).choicePrompt(QStringLiteral("Choose one for %1").arg(nameOf(state.card)));
        for (const auto &[key, label] : choiceOptions) {
            if (!fallbackName.isEmpty()) {
                // FallbackAbility$: a choice whose UnlessCost$ parts the chooser cannot pay is not offered.
                const rules::UnlessSpec unless = rules::UnlessSpec::parse(
                    rules::ScriptAbility::parse(state.expandFace->svars.value(key)), &state.expandedSvars);
                if (unless.isSupported() && unless.hasPart &&
                    !unlessPartPayable(unless, state.library, chooser, state.caster, state.sourcePermanent,
                                       state.offerEvent)) {
                    continue;
                }
            }
            spec.options.append({key, label});
        }
        if (spec.options.isEmpty() && !fallbackName.isEmpty()) {
            // No choice can be done: the fallback runs for this chooser instead.
            state.charmModeChosen = true;
            expandBranch(fallbackName, chooser);
            if (state.halted) {
                return true;
            }
            continue;
        }
        spec.min = 1;
        spec.max = 1;
        // NumRandomChoices$ N shows N of the choices, picked with the server's RNG, and the
        // chooser picks one of them (Davriel: "accept one of the offers" out of three shown).
        const QString randomCount = rules::ExpandLinkSpec(link).numRandomChoices().trimmed();
        if (!randomCount.isEmpty()) {
            bool countOk = false;
            const int n = randomCount.toInt(&countOk);
            const auto refuseOffer = [&]() {
                state.halted = true;
                const QString why = QStringLiteral("can't pick this choice's options at random; resolve it by hand");
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                       why, QStringLiteral("resolve"));
                state.prompts->refusal = why;
            };
            if (!countOk || n < 1 || n > int(spec.options.size())) {
                refuseOffer();
                return true;
            }
            // The resolver plans the whole chain again after every answer, so the shown subset is kept on the
            // spell by offer number: drawing anew would offer different options and the stored answer would
            // be refused as stale.
            const int offerNumber = state.offersPlanned++;
            const QStringList shown = state.card->getRandomChoiceOffer(offerNumber);
            QStringList picked;
            if (!shown.isEmpty()) {
                for (const QString &key : shown) {
                    if (spec.options.end() != std::find_if(spec.options.begin(), spec.options.end(),
                                                           [&](const PromptOption &o) { return o.key == key; })) {
                        picked.append(key);
                    }
                }
                if (picked.size() != shown.size()) {
                    refuseOffer();
                    return true;
                }
            } else {
                if (!rng) {
                    refuseOffer();
                    return true;
                }
                QList<PromptOption> pool = spec.options;
                for (int i = 0; i < n; ++i) {
                    picked.append(randompick::takeOne(pool).key);
                }
                state.card->setRandomChoiceOffer(offerNumber, picked);
            }
            QList<PromptOption> narrowed;
            for (const QString &key : std::as_const(picked)) {
                for (const PromptOption &o : std::as_const(spec.options)) {
                    if (o.key == key) {
                        narrowed.append(o);
                        break;
                    }
                }
            }
            spec.options = narrowed;
        }
        if (rules::ExpandLinkSpec(link).atRandom().trimmed() == QLatin1String("True")) {
            // The server picks one of the choices itself, for each chooser.
            if (!rng || spec.options.isEmpty()) {
                state.halted = true;
                const QString why = QStringLiteral("can't pick this choice at random; resolve it by hand");
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                       why, QStringLiteral("resolve"));
                state.prompts->refusal = why;
                return true;
            }
            keys = {spec.options[randompick::index(int(spec.options.size()))].key};
        } else if (!state.ask(spec, keys)) {
            return true;
        }
        // Choosing a mode for the spell or ability is facing a dilemma (Mode$ FacesDilemma).
        // Noted when the plan commits, so a pause or refusal later in planning faces no dilemma;
        // kept on fizzle because modes are chosen on cast (CR 601.2b).
        state.deferredNotes.append(
            {[game = state.game, chooserId = chooser->getPlayerId(),
              random = rules::ExpandLinkSpec(link).atRandom().trimmed() == QLatin1String("True") ? 1 : 0](
                 GameEventStorage &) {
                 game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooserId, random);
             },
             /*keepOnFizzle=*/true});
        state.charmModeChosen = true;
        if (rules::ExpandLinkSpec(link).setChosenMode().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            // The picked choice becomes the source's chosen mode (`ChosenMode<Name>`); the link records
            // it with its own undo step.
            expandLink(state, rules::ChosenModeRecordLink{.mode = keys.first()}.toAbility(), depth + 1);
        }
        expandBranch(keys.first(), chooser);
        if (state.halted) {
            return true;
        }
    }
    return false;
}

bool collectRollModifiers(ExpansionState &state,
                          const rules::DiceSpec &dice,
                          int diceCount,
                          int modifier,
                          int &extraDice,
                          QList<const Server_Card *> &exchangers,
                          QList<QPair<const Server_Card *, rules::RollAdjustStatic>> &adjusters,
                          const std::function<void(const QString &)> &refuseRoll)
{
    // Grant an Advantage: each such line on the roller's battlefield adds one die and ignores the lowest.

    if (!dice.isCoin && diceCount > 0) {
        const Server_CardZone *table = state.caster->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *heldFace = serverrules::faceOf(state.library, permanent);
            for (const rules::ScriptAbility &line : heldFace ? heldFace->replacements : QList<rules::ScriptAbility>()) {
                if (line.api != QLatin1String("RollDice")) {
                    continue;
                }
                const rules::ReplacementSpec held = rules::cachedReplacementSpec(*heldFace, line);
                if (held.kind == rules::ReplacementSpec::RollDiceAdvantageLine) {
                    ++extraDice;
                } else if (held.kind == rules::ReplacementSpec::RollDicePtExchangeLine) {
                    if (dice.sides == 6) {
                        exchangers.append(permanent);
                    }
                } else if (held.kind != rules::ReplacementSpec::Inert) {
                    refuseRoll(QStringLiteral("%1 changes how dice are rolled in a way that isn't automated; "
                                              "resolve it by hand")
                                   .arg(nameOf(permanent)));
                    return true;
                }
            }
            for (const rules::ScriptAbility &line : heldFace ? heldFace->statics : QList<rules::ScriptAbility>()) {
                const rules::RollAdjustStatic adjust = rules::RollAdjustStatic::parse(line);
                if (adjust.isSupported()) {
                    adjusters.append({permanent, adjust});
                } else if (adjust.present) {
                    gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(permanent), {},
                                           QStringLiteral("RollDiceIncrement"),
                                           QStringLiteral("unsupported roll adjustment"), QStringLiteral("resolve"));
                    refuseRoll(QStringLiteral("%1 changes the result of a die in a way that isn't automated; "
                                              "resolve it by hand")
                                   .arg(nameOf(permanent)));
                    return true;
                }
            }
        }
    }
    for (const Server_Card *exchanger : std::as_const(exchangers)) {
        // With Modifier$ the result isn't the die, and a static that sets base P/T isn't read back here.
        if (modifier != 0 || staticMaySetBasePt(state.players, state.library, exchanger)) {
            refuseRoll(QStringLiteral("%1 may exchange a result of this roll with its base power or toughness, "
                                      "which isn't automated here; resolve it by hand")
                           .arg(nameOf(exchanger)));
            return true;
        }
    }
    if (!adjusters.isEmpty()) {
        // Mode$ RollDiceIncrement: the result of a single die may move by 1. Several dice (the one to change
        // isn't asked), a reroll, an ignored die or an exchange change which result that is.
        bool clash = dice.rerollResults || diceCount != 1 || extraDice > 0 || dice.ignoreLower > 0 ||
                     !dice.chosenSVar.isEmpty() || dice.useHighestRoll;
        clash = clash || !exchangers.isEmpty();
        if (clash) {
            refuseRoll(QStringLiteral("%1 may change the result of a die, which isn't automated for this roll; "
                                      "resolve it by hand")
                           .arg(nameOf(adjusters.first().first)));
            return true;
        }
    }
    return false;
}

void expandRerollResults(ExpansionState &state,
                         const rules::ScriptAbility &link,
                         const rules::DiceSpec &dice,
                         int extraDice,
                         bool hasExchangers,
                         const std::function<void(const QString &)> &refuseRoll)
{
    // RerollResults$: the roller may reroll any number of the dice stored on the source permanent; each
    // rerolled die replaces its stored value. A roll replacement (advantage, a result exchange) would change
    // these rolls in ways not automated here.
    if (extraDice > 0 || hasExchangers) {
        refuseRoll(QStringLiteral("a roll replacement changes this reroll in a way that isn't automated; "
                                  "resolve it by hand"));
        return;
    }
    const QList<int> held = state.sourcePermanent ? state.sourcePermanent->getStoredDice() : QList<int>();
    if (held.isEmpty() || !state.sourcePermanent->getZone()) {
        return; // nothing stored, nothing to reroll
    }
    QStringList keys;
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.text = QStringLiteral("Choose the stored results of %1 to reroll").arg(nameOf(state.sourcePermanent));
    for (int i = 0; i < held.size(); ++i) {
        spec.options.append({QStringLiteral("d%1").arg(i), QString::number(held.at(i))});
    }
    spec.min = 0;
    spec.max = int(held.size());
    if (!state.ask(spec, keys)) {
        return;
    }
    QList<int> picked;
    for (const QString &key : std::as_const(keys)) {
        const int index = key.mid(1).toInt();
        if (index >= 0 && index < held.size() && !picked.contains(index)) {
            picked.append(index);
        }
    }
    std::sort(picked.begin(), picked.end());
    QStringList rerolled;
    QStringList diceText;
    for (const int index : std::as_const(picked)) {
        const int rollNumber = state.rollsPlanned++;
        int one = 0;
        if (const std::optional<int> keptRoll = state.card->getRolledResult(rollNumber)) {
            one = *keptRoll;
        } else {
            one = static_cast<int>(rng->rand(1, dice.sides));
            state.card->setRolledResult(rollNumber, one);
        }
        rerolled.append(QStringLiteral("%1=%2").arg(index).arg(one));
        diceText.append(QString::number(one));
    }
    rules::ScriptAbility rolled = link;
    rolled.params.append({rules::rolledParam(), QString::number(picked.isEmpty() ? 0 : 1)});
    rolled.params.append({rules::rolledDiceParam(), diceText.join(',')});
    rolled.params.append({rules::rolledKeptParam(), diceText.join(',')});
    rolled.params.append({rules::rolledRerollParam(), rerolled.join(',')});
    rolled.params.append(
        {rules::rolledHostParam(), QStringLiteral("%1:%2")
                                       .arg(state.sourcePermanent->getZone()->getPlayer()->getPlayerId())
                                       .arg(state.sourcePermanent->getId())});
    state.chain.append(rolled);
    return;
}

bool applyRollExchangersAndAdjusters(ExpansionState &state,
                                     QList<int> &kept,
                                     QList<int> &rolledDice,
                                     QStringList &diceValues,
                                     const QList<const Server_Card *> &exchangers,
                                     const QList<QPair<const Server_Card *, rules::RollAdjustStatic>> &adjusters,
                                     QStringList &basePtSets,
                                     QStringList &adjustSets)
{
    QStringList keys;
    // Each exchanger may swap one result with its base power or toughness, before anything reads the results.

    for (const Server_Card *exchanger : std::as_const(exchangers)) {
        QPair<int, int> base;
        if (const auto planned = state.plannedBasePt.constFind(exchanger); planned != state.plannedBasePt.cend()) {
            base = *planned;
        } else {
            bool known = serverrules::basePtOf(state.library, exchanger, base.first, base.second);
            bool bothSet = false;
            state.game->buffs().eotSetPtOf(state.caster->getPlayerId(), exchanger->getId(), base.first, base.second,
                                           &bothSet);
            if (!known && !bothSet) {
                continue; // no base P/T to exchange yet (a `*/*` still entering)
            }
        }
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.text =
            QStringLiteral("Exchange a die result with the base power or toughness of %1?").arg(nameOf(exchanger));
        spec.options.append({QStringLiteral("keep"), QStringLiteral("Don't exchange")});
        for (int i = 0; i < kept.size(); ++i) {
            if (base.first >= 0) {
                spec.options.append({QStringLiteral("P%1").arg(i),
                                     QStringLiteral("The %1 for base power %2").arg(kept.at(i)).arg(base.first)});
            }
            if (base.second >= 0) {
                spec.options.append({QStringLiteral("T%1").arg(i),
                                     QStringLiteral("The %1 for base toughness %2").arg(kept.at(i)).arg(base.second)});
            }
        }
        spec.min = 1;
        spec.max = 1;
        if (!state.ask(spec, keys)) {
            return true;
        }
        const QString choice = keys.first();
        if (choice == QLatin1String("keep")) {
            continue;
        }
        const bool power = choice.startsWith('P');
        const int index = qBound(0, choice.mid(1).toInt(), int(kept.size()) - 1);
        int &side = power ? base.first : base.second;
        const int rolled = kept.at(index);
        const int shown = static_cast<int>(rolledDice.indexOf(rolled));
        kept[index] = side;
        rolledDice[shown] = side;
        diceValues[shown] = QString::number(side);
        side = rolled;
        state.plannedBasePt.insert(exchanger, base);
        basePtSets.append(QStringLiteral("%1:%2:%3:%4")
                              .arg(state.caster->getPlayerId())
                              .arg(exchanger->getId())
                              .arg(power ? QLatin1Char('P') : QLatin1Char('T'))
                              .arg(rolled));
    }
    // Each adjuster may pay its cost to move the single die's result by 1 (any number of times unless it
    // is limited to once a turn), before anything reads it. The cost is paid when the roll is announced
    // (the handler), so what earlier rolls of this pass already planned to spend is kept in state.

    for (const auto &[holder, adjust] : std::as_const(adjusters)) {
        const bool counter = adjust.cost == rules::RollAdjustStatic::RemoveCounter;
        while (kept.size() == 1 && rolledDice.size() == 1) {
            QPair<int, int> spent = state.plannedAdjust.value(holder, QPair<int, int>(0, 0));
            if (counter
                    ? holder->getCounter(holder->counterIdForType(QStringLiteral("P1P1"))) - spent.first < 1
                    : (!serverrules::canPayLife(state.caster) || !serverrules::canLoseLife(state.caster) ||
                       state.caster->getLifeTotal() - state.plannedLifePaid.value(state.caster->getPlayerId()) < 1)) {
                break;
            }
            if (adjust.oncePerTurn &&
                (spent.second > 0 ||
                 holder->getActivationCount(rules::rollAdjustActivationKey(), state.game->getTurnEpoch()) > 0)) {
                break;
            }
            const int die = kept.first();
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.text = counter
                            ? QStringLiteral("Remove a +1/+1 counter from %1 to change the result?").arg(nameOf(holder))
                            : QStringLiteral("Pay 1 life (%1) to change the result?").arg(nameOf(holder));
            spec.options.append({QStringLiteral("keep"), QStringLiteral("Keep the %1").arg(die)});
            // CR 706.2: the result may leave the die's own range.
            spec.options.append({QStringLiteral("up"), QStringLiteral("Make it %1").arg(die + 1)});
            if (die > 0) { // the event carries unsigned results: a result never goes below 0
                spec.options.append({QStringLiteral("down"), QStringLiteral("Make it %1").arg(die - 1)});
            }
            spec.min = 1;
            spec.max = 1;
            if (!state.ask(spec, keys)) {
                return true;
            }
            const QString choice = keys.first();
            if (choice == QLatin1String("keep")) {
                break;
            }
            const int moved = choice == QLatin1String("up") ? die + 1 : die - 1;
            kept[0] = moved;
            rolledDice[0] = moved;
            diceValues[0] = QString::number(moved);
            spent.first += 1;
            if (adjust.oncePerTurn) {
                spent.second = 1;
            }
            state.plannedAdjust.insert(holder, spent);
            if (!counter) {
                state.plannedLifePaid[state.caster->getPlayerId()] += 1;
            }
            adjustSets.append(QStringLiteral("%1:%2:%3:%4")
                                  .arg(state.caster->getPlayerId())
                                  .arg(holder->getId())
                                  .arg(counter ? QLatin1Char('C') : QLatin1Char('L'))
                                  .arg(adjust.oncePerTurn ? 1 : 0));
        }
    }
    return false;
}

bool recordRollStores(ExpansionState &state,
                      const rules::DiceSpec &dice,
                      const QList<int> &kept,
                      const QList<int> &rolledDice,
                      QStringList &stores)
{
    QStringList keys;

    if (!dice.chosenSVar.isEmpty()) {
        // "Roll two dice and choose one result": the roller keeps one; the rest add up to OtherSVar$.
        int pick = 0;
        if (kept.size() > 1) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.text = QStringLiteral("Choose one result for %1").arg(nameOf(state.card));
            for (int i = 0; i < kept.size(); ++i) {
                spec.options.append({QStringLiteral("d%1").arg(i), QString::number(kept.at(i))});
            }
            spec.min = 1;
            spec.max = 1;
            if (!state.ask(spec, keys)) {
                return true;
            }
            pick = qBound(0, keys.first().mid(1).toInt(), int(kept.size()) - 1);
        }
        int others = 0;
        for (int i = 0; i < kept.size(); ++i) {
            others += i == pick ? 0 : kept.at(i);
        }
        state.expandedSvars.insert(dice.chosenSVar, QStringLiteral("Number$%1").arg(kept.at(pick)));
        stores.append(QStringLiteral("%1=%2").arg(dice.chosenSVar).arg(kept.at(pick)));
        if (!dice.otherSVar.isEmpty()) {
            state.expandedSvars.insert(dice.otherSVar, QStringLiteral("Number$%1").arg(others));
            stores.append(QStringLiteral("%1=%2").arg(dice.otherSVar).arg(others));
        }
    }
    if (dice.evenOdd) {
        int evens = 0;
        for (const int one : std::as_const(kept)) {
            evens += one % 2 == 0 ? 1 : 0;
        }
        state.expandedSvars.insert(rules::evenResultsName(), QStringLiteral("Number$%1").arg(evens));
        state.expandedSvars.insert(rules::oddResultsName(), QStringLiteral("Number$%1").arg(int(kept.size()) - evens));
        stores.append(QStringLiteral("%1=%2").arg(rules::evenResultsName()).arg(evens));
        stores.append(QStringLiteral("%1=%2").arg(rules::oddResultsName()).arg(int(kept.size()) - evens));
    }
    if (dice.different || dice.maxRolls || dice.noteDoubles) {
        // Result counts over every die rolled (an ignored one still counts as a result shown).
        QSet<int> distinct;
        int maxes = 0;
        bool doubles = !rolledDice.isEmpty();
        for (const int one : std::as_const(rolledDice)) {
            distinct.insert(one);
            maxes += one == dice.sides ? 1 : 0;
            doubles = doubles && one == rolledDice.first();
        }
        const auto storeCount = [&](const QString &name, int value) {
            state.expandedSvars.insert(name, QStringLiteral("Number$%1").arg(value));
            stores.append(QStringLiteral("%1=%2").arg(name).arg(value));
        };
        if (dice.different) {
            storeCount(rules::differentResultsName(), int(distinct.size()));
        }
        if (dice.maxRolls) {
            storeCount(rules::maxRollsName(), maxes);
        }
        if (dice.noteDoubles) {
            storeCount(rules::doublesName(), doubles ? 1 : 0);
        }
    }
    return false;
}

bool expandRollDiceOrFlipCoin(ExpansionState &state, const rules::ScriptAbility &link, int depth)
{
    // Roll now, because the result picks the sub-ability that is spliced in (like a Charm
    // mode). The result is kept on the spell, so planning again after a prompt answer reads the same roll
    // instead of rolling anew.
    const rules::DiceSpec dice = rules::DiceSpec::parse(link, &state.expandedSvars);
    const auto refuseRoll = [&](const QString &reason) {
        state.halted = true;
        gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, reason,
                               QStringLiteral("resolve"));
        state.prompts->refusal = reason;
    };
    // Amount$ and Modifier$ may be counts (`X`, `Count$...`), worked out as the dice are rolled.
    EffectPlanContext rollContext;
    rollContext.game = state.game;
    rollContext.caster = state.caster;
    rollContext.library = &state.library;
    rollContext.spell = state.card;
    rollContext.svars = &state.expandedSvars;
    rollContext.sourcePermanent = state.sourcePermanent;
    rollContext.players = state.players;
    rollContext.plannedAscend = state.spellAscends;
    int diceCount = dice.amount;
    int modifier = dice.modifier;
    if (!dice.amountText.isEmpty() && !effectsupport::evalAmount(dice.amountText, rollContext, &diceCount)) {
        refuseRoll(
            QStringLiteral("how many dice to roll (%1) can't be counted; resolve it by hand").arg(dice.amountText));
        return true;
    }
    if (!dice.modifierText.isEmpty() && !effectsupport::evalAmount(dice.modifierText, rollContext, &modifier)) {
        refuseRoll(
            QStringLiteral("the roll's modifier (%1) can't be counted; resolve it by hand").arg(dice.modifierText));
        return true;
    }
    if (diceCount < 0 || diceCount > 20 || qAbs(modifier) > 1000) {
        refuseRoll(QStringLiteral("this roll's dice count or modifier is out of range; resolve it by hand"));
        return true;
    }
    // A coin flipped Amount$ times (or until a loss) announces and runs the branch of each flip; dice roll
    // together, add Modifier$ and run the branch of the total. The amount may be a count, so this comes
    // after it is worked out.
    // One flip per opponent, in seat order.
    QList<Server_Player *> flipFor;
    if (dice.forEachOpponent) {
        for (Server_Player *each : std::as_const(state.players)) {
            if (each != state.caster) {
                flipFor.append(each);
            }
        }
    }
    QList<Server_Player *> flipLost; // the opponents whose flip lost
    const int rounds = dice.forEachOpponent ? int(flipFor.size()) : (dice.isCoin ? diceCount : 1);
    // FlipUntilYouLose$ is capped so a bad RNG can't loop forever; running out of flips is recorded as a gap.
    const int maxFlips = dice.untilLose ? 100 : rounds;
    int extraDice = 0;
    QList<const Server_Card *> exchangers; // may each exchange one d6 result with their base P/T
    QList<QPair<const Server_Card *, rules::RollAdjustStatic>> adjusters; // may each pay to move the result by 1
    if (collectRollModifiers(state, dice, diceCount, modifier, extraDice, exchangers, adjusters, refuseRoll)) {
        return true;
    }
    if (dice.rerollResults) {
        expandRerollResults(state, link, dice, extraDice, !exchangers.isEmpty(), refuseRoll);
        return true;
    }
    if (diceCount + extraDice > 40) {
        refuseRoll(QStringLiteral("this roll has too many dice; resolve it by hand"));
        return true;
    }
    if (maxFlips == 0) {
        state.choiceResolvedToNoOp = true; // no coin is flipped (an amount of 0, or no opponent to flip for)
    }
    QMap<int, int> onceCounts; // Flips per result, when the branches run once after all flips
    for (int flip = 0; flip < maxFlips; ++flip) {
        int result = 0;
        QStringList diceValues;
        QList<int> kept; // the dice that count (an Advantage line's ignored die is left out)
        const int count = dice.isCoin ? 1 : diceCount + extraDice;
        QList<int> rolledDice;
        for (int die = 0; die < count; ++die) {
            const int rollNumber = state.rollsPlanned++;
            int one = 0;
            if (const std::optional<int> keptRoll = state.card->getRolledResult(rollNumber)) {
                one = *keptRoll;
            } else {
                one = static_cast<int>(rng->rand(1, dice.sides));
                state.card->setRolledResult(rollNumber, one);
            }
            rolledDice.append(one);
            diceValues.append(QString::number(one));
        }
        if (dice.isCoin || diceCount == 0) {
            kept = rolledDice;
        } else {
            QList<int> order(rolledDice.size());
            std::iota(order.begin(), order.end(), 0);
            std::stable_sort(order.begin(), order.end(),
                             [&](int x, int y) { return rolledDice.at(x) < rolledDice.at(y); });
            QList<bool> ignored(rolledDice.size(), false);
            for (int i = 0; i < extraDice; ++i) {
                ignored[order.at(i)] = true;
            }
            for (int i = 0; i < rolledDice.size(); ++i) {
                if (!ignored.at(i)) {
                    kept.append(rolledDice.at(i));
                }
            }
        }
        if (!dice.isCoin && dice.ignoreLower > 0 && kept.size() > 1) {
            // "Roll two d20 and ignore the lower roll": the N lowest dice don't count toward the total or
            // the stores (they were still rolled and are announced). At least one die always counts.
            QList<int> order(kept.size());
            std::iota(order.begin(), order.end(), 0);
            std::stable_sort(order.begin(), order.end(), [&](int x, int y) { return kept.at(x) < kept.at(y); });
            QList<int> keptIndexes;
            for (int i = qMin(dice.ignoreLower, int(order.size()) - 1); i < order.size(); ++i) {
                keptIndexes.append(order.at(i));
            }
            std::sort(keptIndexes.begin(), keptIndexes.end());
            QList<int> narrowed;
            for (const int i : std::as_const(keptIndexes)) {
                narrowed.append(kept.at(i));
            }
            kept = narrowed;
        }
        if (!dice.isCoin && diceCount == 0) {
            // Rolling no dice: nothing is announced (the handler sees an empty RolledDice) and no result
            // picks a branch, but the roll's stores (ResultSVar, even/odd counts) are all zero.
            QStringList zeros;
            if (dice.evenOdd) {
                state.expandedSvars.insert(rules::evenResultsName(), QStringLiteral("Number$0"));
                state.expandedSvars.insert(rules::oddResultsName(), QStringLiteral("Number$0"));
                zeros << rules::evenResultsName() + QStringLiteral("=0")
                      << rules::oddResultsName() + QStringLiteral("=0");
            }
            const auto zeroStore = [&](const QString &name) {
                state.expandedSvars.insert(name, QStringLiteral("Number$0"));
                zeros << name + QStringLiteral("=0");
            };
            if (dice.different) {
                zeroStore(rules::differentResultsName());
            }
            if (dice.maxRolls) {
                zeroStore(rules::maxRollsName());
            }
            if (dice.noteDoubles) {
                zeroStore(rules::doublesName());
            }
            if (!dice.resultSVar.isEmpty()) {
                state.expandedSvars.insert(dice.resultSVar, QStringLiteral("Number$0"));
            }
            rules::ScriptAbility none = link;
            none.params.append({rules::rolledParam(), QStringLiteral("0")});
            none.params.append({rules::rolledDiceParam(), QString()});
            if (!zeros.isEmpty()) {
                none.params.append({rules::rolledStoreParam(), zeros.join(',')});
            }
            state.chain.append(none);
            break;
        }
        QStringList basePtSets;
        QStringList adjustSets;
        if (applyRollExchangersAndAdjusters(state, kept, rolledDice, diceValues, exchangers, adjusters, basePtSets,
                                            adjustSets)) {
            return true;
        }
        for (const int one : std::as_const(kept)) {
            result += one;
        }
        if (dice.useHighestRoll && !kept.isEmpty()) {
            // "roll a d20 for each player being attacked and ignore all but the highest": the highest kept
            // die picks the branch instead of the sum (Modifier$ still shifts the result it picks by).
            result = *std::max_element(kept.cbegin(), kept.cend());
        }
        result += modifier;
        QStringList stores; // `name=value` pairs the handler stores for the links planned after the roll
        if (recordRollStores(state, dice, kept, rolledDice, stores)) {
            return true;
        }
        rules::ScriptAbility rolled = link;
        rolled.params.append({rules::rolledParam(), QString::number(result)});
        if (dice.storeResults) {
            // StoreResults$: the dice stay on the source permanent, which must be on the battlefield to hold them.
            if (!state.sourcePermanent || !state.sourcePermanent->getZone() ||
                state.sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                refuseRoll(QStringLiteral("these results are stored on a permanent that isn't on the battlefield; "
                                          "resolve it by hand"));
                return true;
            }
            rolled.params.append(
                {rules::rolledHostParam(), QStringLiteral("%1:%2")
                                               .arg(state.sourcePermanent->getZone()->getPlayer()->getPlayerId())
                                               .arg(state.sourcePermanent->getId())});
        }
        if (!dice.isCoin) {
            rolled.params.append({rules::rolledDiceParam(), diceValues.join(',')});
            // Which of those dice count (an advantage line's ignored die is announced but rolled back):
            // only a kept die is a RolledDie event, so only it advances the Number$ ordinal.
            QStringList keptText;
            for (const int one : std::as_const(kept)) {
                keptText.append(QString::number(one));
            }
            rolled.params.append({rules::rolledKeptParam(), keptText.join(',')});
            if (!kept.isEmpty()) {
                const int highest = *std::max_element(kept.cbegin(), kept.cend()) + modifier;
                rolled.params.append({rules::rolledHighestParam(), QString::number(highest)});
            }
        }
        if (!stores.isEmpty()) {
            rolled.params.append({rules::rolledStoreParam(), stores.join(',')});
        }
        // The adjustments' `playerId:cardId:C|L:once` entries ride in the same param as the base P/T ones.
        basePtSets.append(adjustSets);
        if (!basePtSets.isEmpty()) {
            rolled.params.append({rules::rolledBasePtParam(), basePtSets.join(',')});
        }
        if (!dice.resultSVar.isEmpty()) {
            state.expandedSvars.insert(dice.resultSVar, QStringLiteral("Number$%1").arg(result));
        }
        if (rules::ExpandLinkSpec(link).hasValidTgts()) {
            state.expandedHasTarget = true; // The branch reads the flip's target (Defined$ Targeted)
        }
        if ((dice.headsCountOnce || dice.winsOnce) && flip > 0) {
            // One spell target, taken by the first flip; the later flips are the same flip of the
            // same ability, so they must not each ask for another.
            for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt", "TgtZone"}) {
                rolled.params.removeIf([&](const auto &pair) { return pair.first == QLatin1String(key); });
            }
        }
        state.chain.append(rolled);
        const auto runBranch = [&](int branchResult) {
            const QString branch = dice.branchFor(branchResult);
            if (branch.isEmpty()) {
                return;
            }
            const rules::ScriptAbility branchLink = rules::ScriptAbility::parse(state.expandFace->svars.value(branch));
            if (!branchLink.isValid()) {
                state.halted = true;
                const QString reason =
                    QStringLiteral("this roll's result effect (%1) can't be read; resolve it by hand").arg(branch);
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                state.prompts->refusal = reason;
                return;
            }
            if (rules::ExpandLinkSpec(branchLink).hasValidTgts()) {
                state.expandedHasTarget = true;
            }
            expandLink(state, branchLink, depth + 1);
        };
        if (dice.winsOnce) {
            // Flip until a loss, then the win branch runs once with Wins bound to the flips won.
            ++onceCounts[result];
            if (result == 2 || flip + 1 == maxFlips) {
                const int count = onceCounts.value(1);
                if (count > 0) {
                    const bool hadSaved = state.expandedSvars.contains(dice.countSVar);
                    const QString saved = state.expandedSvars.value(dice.countSVar);
                    state.expandedSvars.insert(dice.countSVar, QStringLiteral("Number$%1").arg(count));
                    state.chain.append(rules::StoreSVarLink{
                        .svar = dice.countSVar,
                        .type = QStringLiteral("Number"),
                        .expression = QString::number(count),
                    }
                                           .toAbility());
                    runBranch(1);
                    if (hadSaved) {
                        state.expandedSvars.insert(dice.countSVar, saved);
                    } else {
                        state.expandedSvars.remove(dice.countSVar);
                    }
                    if (state.halted) {
                        return true;
                    }
                }
            }
        } else if (dice.headsCountOnce) {
            // Every coin is flipped and announced first; on the last flip the Heads branch runs
            // once with the heads count and the Tails branch once with the tails count (each only above zero),
            // the name bound for that branch only.
            ++onceCounts[result];
            if (dice.forEachOpponent && result == 2) {
                flipLost.append(flipFor.at(flip));
            }
            if (flip + 1 == maxFlips) {
                for (const int side : {1, 2}) {
                    const int count = onceCounts.value(side);
                    if (side == 2 && dice.loseRemembers && count > 0) {
                        // The losing opponents are the Lose branch's Remembered players. They stay remembered for
                        // the links after it, like Forge's remembered set.
                        for (Server_Player *lost : std::as_const(flipLost)) {
                            if (!state.expansionRemembered.players.contains(lost)) {
                                state.expansionRemembered.players.append(lost);
                            }
                        }
                        state.expansionRemembered.playersProduced = true;
                    }
                    const QString countName =
                        side == 2 && !dice.loseCountSVar.isEmpty() ? dice.loseCountSVar : dice.countSVar;
                    if (count <= 0) {
                        continue;
                    }
                    const bool hadSaved = state.expandedSvars.contains(countName);
                    const QString saved = state.expandedSvars.value(countName);
                    state.expandedSvars.insert(countName, QStringLiteral("Number$%1").arg(count));
                    state.chain.append(rules::StoreSVarLink{
                        .svar = countName,
                        .type = QStringLiteral("Number"),
                        .expression = QString::number(count),
                    }
                                           .toAbility());
                    runBranch(side);
                    if (hadSaved) {
                        state.expandedSvars.insert(countName, saved);
                    } else {
                        state.expandedSvars.remove(countName);
                    }
                    if (state.halted) {
                        return true;
                    }
                }
            }
        } else if (dice.subsForEach) {
            // "for each result": every kept die runs its own branch, in roll order (the same branch may run
            // twice, like a coin flipped twice).
            for (const int one : std::as_const(kept)) {
                runBranch(one);
                if (state.halted) {
                    return true;
                }
            }
        } else {
            runBranch(result);
            if (state.halted) {
                return true;
            }
        }
        if (dice.untilLose && result == 2) {
            break; // tails is the loss that ends the flipping
        }
        if (dice.untilLose && flip + 1 == maxFlips) {
            gaplog::noteResolveGap(
                state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                QStringLiteral("flipped %1 times without a loss; the flipping stopped there").arg(maxFlips),
                QStringLiteral("resolve"));
        }
    }
    return false;
}

void expandEachVotePasses(ExpansionState &state, int depth, const QList<voteexpand::VotePass> &passes)
{
    // EachVote$: each vote's choice is planned as a RepeatEach iteration over its voter, so
    // `Remembered` (Defined$, RememberedPlayerOwn / Ctrl choices) names the voter, and the pass is
    // framed with the voter as the remembered player while it runs.
    // The counts are read before anything runs, so they are judged against the chain
    // before the vote, as a RepeatEach judges them before its first pass.
    const QList<rules::ScriptAbility> beforeVote = state.chain;
    // StoreVoteNum$: `VoteNum` is inlined per pass below; the plan reads it as a number, as
    // the support check does.
    QMap<QString, QString> votedSvars = state.expandFace->svars;
    if (!votedSvars.contains(QStringLiteral("VoteNum"))) {
        votedSvars.insert(QStringLiteral("VoteNum"), QStringLiteral("Number$0"));
    }
    const int group = state.repeatGroups++;
    int pass = 0;
    for (const voteexpand::VotePass &vote : passes) {
        const rules::RepeatEachPlan plan =
            voteexpand::eachVotePlan(vote.key, vote.votes >= 0 ? votedSvars : state.expandFace->svars);
        if (!plan.isSupported() || plan.over != rules::RepeatEachPlan::Over::Players || plan.deferred) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("this vote's choice can't be run for each vote; resolve it by hand");
            return;
        }
        if (plan.countsDisturbedBy(beforeVote)) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("this counts cards an earlier part of the effect may change; resolve it by hand");
            return;
        }
        const int passFrom = int(state.chain.size());
        for (const rules::ScriptAbility &voted : plan.instantiate(vote.voter->getPlayerId(), [&](const QString &name) {
                 return repeatPlayerStat(state, vote.voter, name, &plan.countSvars);
             })) {
            expandLink(state, vote.votes >= 0 ? voteexpand::withVoteNum(voted, vote.votes) : voted, depth + 1);
            if (state.halted) {
                return;
            }
        }
        tagRepeatPass(state, passFrom, int(state.chain.size()), group, pass++);
        state.repeatPassPlayers[group].append(vote.voter);
    }
}

bool bidTargetsGone(const ExpansionState &state, const rules::ScriptAbility &link)
{
    // CR 608.2b: a bid's own target that is gone (or was never drawn) fizzles the effect at
    // resolve; nobody is made to bid on it.
    if (link.api != QLatin1String("BidLife") || !rules::ExpandLinkSpec(link).hasValidTgts()) {
        return false;
    }
    const QList<Server_Arrow *> bidArrows = arrowsFrom(state.caster, state.card);
    if (bidArrows.isEmpty()) {
        return true;
    }
    QList<Target> bidTargets;
    QStringList bidDropped;
    const QString bidWhy = readLinkTargets(state.library, state.caster, state.card, state.sourcePermanent, link,
                                           bidArrows, bidTargets, bidDropped, targetZonesOf(link), true);
    return bidWhy.isEmpty() && bidTargets.isEmpty();
}

secretnumberexpand::Choosers resolveSecretNumberChoosers(const ExpansionState &state, const rules::ScriptAbility &link)
{
    // The choosers in turn order from the caster. TargetedAndYou's player is the
    // one an arrow of an earlier link (Expert-Level Safe's TargetOnly) names. CR 608.2b: an
    // illegal target is left out, and the target pass fizzles a spell with no legal one.
    const QString who = rules::ExpandLinkSpec(link).defined().trimmed();
    secretnumberexpand::Choosers chosen{voteexpand::votersFrom(state.caster, state.players)};
    QList<Server_Player *> &choosers = chosen.players;
    if (who == QLatin1String("Opponent")) {
        choosers.removeAll(state.caster);
    } else if (who == QLatin1String("TargetedAndYou")) {
        Server_Player *targeted = nullptr;
        const QList<Server_Arrow *> arrows = arrowsFrom(state.caster, state.card);
        for (const rules::ScriptAbility &earlier : state.chain) {
            QList<Target> found;
            QStringList dropped;
            if (!rules::ExpandLinkSpec(earlier).hasValidTgts() || arrows.isEmpty() ||
                !readLinkTargets(state.library, state.caster, state.card, state.sourcePermanent, earlier, arrows, found,
                                 dropped, targetZonesOf(earlier), true)
                     .isEmpty()) {
                continue;
            }
            for (const Target &each : found) {
                targeted = each.player && !each.card ? each.player : targeted;
            }
        }
        choosers.erase(std::remove_if(choosers.begin(), choosers.end(),
                                      [&](Server_Player *p) { return p != state.caster && p != targeted; }),
                       choosers.end());
        // The spell's only target: one arrow that names nobody now, or none because the target
        // left. With more arrows another target may be legal, so the caster still chooses.
        const int vanished = state.card->getVanishedTargets();
        const bool lostArrow =
            allTargetsVanished(state.card, arrows.size()) && !state.card->isOfferedTrigger() && !state.charmModeChosen;
        chosen.targetsGone = !targeted && (lostArrow || (arrows.size() == 1 && vanished == 0));
        if (!targeted && arrows.isEmpty() && !lostArrow) {
            choosers.clear(); // no target to read yet: nobody is asked and the link refuses
        }
    }
    return chosen;
}

void expandSecretNumberPasses(ExpansionState &state, int depth, const QList<secretnumberexpand::Pass> &passes)
{
    // Each result runs as a RepeatEach pass over its chooser, with their number written into the
    // links that read it.
    const QList<rules::ScriptAbility> before = state.chain;
    QHash<Server_Player *, int> lifeLost; // planned by the passes so far, for `.../HalfUp` reads
    QList<rules::ScriptAbility> others;   // any other link a pass added
    const int group = state.repeatGroups++;
    int pass = 0;
    for (const secretnumberexpand::Pass &each : passes) {
        const rules::RepeatEachPlan plan =
            voteexpand::eachVotePlan(each.key, rules::secretNumberSvars(state.expandFace->svars, each.number));
        if (!plan.isSupported() || plan.over != rules::RepeatEachPlan::Over::Players || plan.deferred ||
            plan.countsDisturbedBy(before + others)) {
            state.halted = true;
            state.prompts->refusal =
                QStringLiteral("this choice's result can't be run for each player; resolve it by hand");
            return;
        }
        const int passFrom = int(state.chain.size());
        for (const rules::ScriptAbility &planned :
             plan.instantiate(each.player->getPlayerId(), [&](const QString &name) {
                 const int value = repeatPlayerStat(state, each.player, name, &plan.countSvars);
                 // The numbers lost by the earlier passes are not off the total yet (Goblin
                 // Game).
                 return name == QLatin1String("LifeTotal") ? qMax(0, value - lifeLost.value(each.player)) : value;
             })) {
            const rules::ScriptAbility filled =
                secretnumberexpand::withChosenNumber(planned, state.expandFace->svars, each.number);
            expandLink(state, filled, depth + 1);
            if (state.halted) {
                return;
            }
            if (filled.api == QLatin1String("LoseLife") &&
                rules::ExpandLinkSpec(filled).lifeAmount().startsWith(QLatin1String("Number$"))) {
                lifeLost[each.player] += each.number;
            } else {
                others.append(filled);
            }
        }
        tagRepeatPass(state, passFrom, int(state.chain.size()), group, pass++);
        state.repeatPassPlayers[group].append(each.player);
    }
}

bool tryExpandMinigameOrVote(ExpansionState &state,
                             const rules::ScriptAbility &link,
                             const QStringList &linkCheck,
                             int depth,
                             bool &skipTrailing)
{
    skipTrailing = false;
    const auto ask = [&state](const PromptSpec &spec, QStringList &keys) { return state.ask(spec, keys); };
    const auto definedPlayers = [&state](const QString &defined) { return state.definedPlayers(defined); };
    if (linkCheck.isEmpty() && minigames::clashWaitsForHandMove(link, state.chain)) {
        // An earlier link moves cards out of a hand, and what it moves may change the library the clash reveals.
        // The marker stands in the chain and the plan pauses before it, then expands the clash on resume (its own
        // sub-links follow it there).
        resolvesegment::setLateLink(state.lateLinks, int(state.chain.size()),
                                    resolvesegment::LateLink::Why::ClashAfterHandMove);
        state.chain.append(link);
        skipTrailing = true;
        return true;
    }
    if (linkCheck.isEmpty() && minigames::expand(
                                   link, *state.face, state.library, state.caster, state.players, state.chain, ask,
                                   [&](const auto &b) { expandLink(state, b, depth + 1); }, definedPlayers,
                                   state.halted, state.prompts->refusal)) {
        return true;
    }
    if (linkCheck.isEmpty() && voteWaitsForEarlierQuestion(link, state.chain)) {
        // CR 608.2c: an earlier link of this chain asks its question when the chain runs, so the vote waits
        // for it: the marker stands in the chain and the plan pauses before it, then expands the vote on resume (the
        // vote's own sub-links follow it there). Nothing is asked or written now. The links after the vote stay
        // in the chain and run in the resumed segment after the vote's branches.
        resolvesegment::setLateLink(state.lateLinks, int(state.chain.size()),
                                    resolvesegment::LateLink::Why::VoteAfterQuestion);
        state.chain.append(link);
        followSubAbility(state, depth, link);
        skipTrailing = true;
        return true;
    }
    if (linkCheck.isEmpty() && voteexpand::playerVote(
                                   link, *state.face, state.caster, state.players, ask,
                                   [&](const auto &b) { expandLink(state, b, depth + 1); },
                                   [&](const QHash<int, int> &counts) {
                                       // The result record, read by a later RepeatEach over players with
                                       // AmountFromVotes$. Planning-time only: the votes are prompt answers, so
                                       // planning again reads the same ones and nothing is stored.
                                       state.playerVoteCounts = counts;
                                       state.playerVoted = true;
                                   },
                                   state.halted, state.prompts->refusal)) {
        return true;
    }
    if (linkCheck.isEmpty() &&
        voteexpand::cardVote(
            link, *state.face, state.caster, state.players, ask,
            [&](const auto &b) { expandLink(state, b, depth + 1); },
            [&state](Server_Player *voter, const rules::ScriptAbility &voteLink, QList<Server_Card *> &pool,
                     QString &why) { return collectVotePool(state, voter, voteLink, pool, why); },
            [&](const QList<Server_Card *> &winners, const QHash<const Server_Card *, int> &counts) {
                // The cards with the most votes become this resolve's Remembered set, so
                // VoteSubAbility$ reads them as `Defined$ Remembered`. With RememberVotedObjects$ it is
                // every voted card, and the counts go with them (a RepeatEach's AmountFromVotes$).
                if (rules::ExpandLinkSpec(link).rememberVotedObjects().trimmed() == QLatin1String("True")) {
                    state.delayedVotedAll = true;
                }
                for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
                    state.delayedVoteCounts.insert(it.key(), it.value());
                }
                for (Server_Card *winner : winners) {
                    if (!state.delayedCards.contains(winner)) {
                        state.delayedCards.append(winner);
                    }
                }
                state.delayedRemembers = true;
            },
            state.halted, state.prompts->refusal)) {
        return true;
    }
    if (voteexpand::splice(
            link, *state.face, state.caster, state.players, ask,
            [&](const auto &b) { expandLink(state, b, depth + 1); },
            [&](const QList<voteexpand::VotePass> &passes) { expandEachVotePasses(state, depth, passes); },
            state.halted, state.prompts->refusal)) {
        return true;
    }
    if (linkCheck.isEmpty() && bidlifeexpand::expand(
                                   link, *state.face, state.caster, state.players, state.chain, ask,
                                   [&](const auto &b) { expandLink(state, b, depth + 1); },
                                   [&](Server_Player *winner, int bid) {
                                       // The high bidder is the remembered player and the high bid is
                                       // `Count$ChosenNumber` for BidSubAbility$.
                                       state.expansionRemembered.players.append(winner);
                                       state.expansionRemembered.playersProduced = true;
                                       state.delayedChosenNumber = bid;
                                   },
                                   bidTargetsGone(state, link), state.halted, state.prompts->refusal)) {
        return true;
    }
    if (linkCheck.isEmpty() &&
        secretnumberexpand::expand(
            link, *state.expandFace, resolveSecretNumberChoosers(state, link), state.chain, ask,
            [&](const auto &b) { expandLink(state, b, depth + 1); },
            [&](const QList<secretnumberexpand::Pass> &passes) { expandSecretNumberPasses(state, depth, passes); },
            [&](const QList<Server_Player *> &top) {
                state.expansionRemembered.players = top;
                state.expansionRemembered.playersProduced = true;
            },
            state.halted, state.prompts->refusal)) {
        return true;
    }
    return false;
}

bool expandChoosePlayer(ExpansionState &state, const rules::ScriptAbility &link, QString &choosePlayerBranch)
{
    QStringList keys;
    PromptSpec spec;
    spec.kind = PromptSpec::PickPlayer;
    spec.text = rules::ExpandLinkSpec(link).choiceTitle(QStringLiteral("Choose a player"));
    // `Choices$ Player.OpponentOf Remembered` under a RepeatEach pass: the opponents of the pass's player, which
    // the pass names as this link's `Defined$ RepeatEachPlayer:<id>`.
    QString choicesText = rules::ExpandLinkSpec(link).choices().trimmed();
    if (rules::isRememberedPlayer(rules::ExpandLinkSpec(link).defined())) {
        for (const QString &head : {QStringLiteral("Player.OpponentOf "), QStringLiteral("OpponentOf ")}) {
            if (choicesText == head + QLatin1String("Remembered")) {
                choicesText = head + rules::ExpandLinkSpec(link).defined().trimmed();
            }
        }
    }
    const rules::PlayerSpec choices = rules::PlayerSpec::parse(choicesText);
    QList<Server_Player *> choosable;
    if (choices.kind == rules::PlayerSpec::Kind::MoreLandsThanYou) {
        // `Choices$ Player.Opponent+withMoreLandsThanYou`: the opponents who control more lands than you. An
        // unreadable board is a refusal, never a shorter list.
        for (Server_Player *p : state.players) {
            if (choices.opponentsOnly && p == state.caster) {
                continue;
            }
            const std::optional<bool> more = serverrules::controlsMoreLandsThanYou(state.library, p, state.caster);
            if (!more) {
                state.halted = true;
                const QString reason =
                    QStringLiteral("can't read the land counts to choose a player; resolve it by hand");
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                state.prompts->refusal = reason;
                return true;
            }
            if (*more) {
                choosable.append(p);
            }
        }
    } else {
        // The shared player reader names the choosable players from the planning context
        // (you, each player, opponents, the ones with the most life, ...). A form it refuses stops the
        // resolve, never a shorter list.
        choosable = state.definedPlayers(choicesText);
        if (!state.definedRefusal.isEmpty()) {
            state.halted = true;
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                   state.definedRefusal, QStringLiteral("resolve"));
            state.prompts->refusal = state.definedRefusal;
            return true;
        }
    }
    for (Server_Player *p : choosable) {
        spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                             QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
    }
    // `Defined$ <player>`: that player makes the pick (a RepeatEach pass names its player, Bend or Break). A
    // word that does not name exactly one player stops the resolve.
    const QString chooserWord = rules::ExpandLinkSpec(link).defined().trimmed();
    if (!chooserWord.isEmpty() && chooserWord != QLatin1String("You")) {
        const QList<Server_Player *> named = state.definedPlayers(chooserWord);
        if (named.size() != 1) {
            state.halted = true;
            const QString why = state.definedRefusal.isEmpty()
                                    ? QStringLiteral("this effect's chooser is %1; resolve it by hand").arg(chooserWord)
                                    : state.definedRefusal;
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, why,
                                   QStringLiteral("resolve"));
            state.prompts->refusal = why;
            return true;
        }
        spec.responderId = named.first()->getPlayerId();
    }
    const bool nobodyToChoose = spec.options.isEmpty() && rules::ExpandLinkSpec(link).hasCantChooseSubAbility();
    if (nobodyToChoose) {
        choosePlayerBranch = rules::ExpandLinkSpec(link).cantChooseSubAbility().trimmed();
    } else if (spec.options.isEmpty()) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("there is no player to choose");
        return true;
    } else if (rules::ExpandLinkSpec(link).hasChooseSubAbility()) {
        choosePlayerBranch = rules::ExpandLinkSpec(link).chooseSubAbility().trimmed();
    }
    if (nobodyToChoose) {
        // nobody is picked; the CantChooseSubAbility$ branch runs instead
    } else if (rules::ExpandLinkSpec(link).random().trimmed() == QLatin1String("True")) {
        // The server picks one of the choosable players itself, nobody is asked.
        if (!rng) {
            state.halted = true;
            const QString why = QStringLiteral("can't pick a player at random; resolve it by hand");
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api, why,
                                   QStringLiteral("resolve"));
            state.prompts->refusal = why;
            return true;
        }
        state.chosenPlayer = choosable[randompick::index(int(choosable.size()))];
    } else if (isRememberedCardGate(link) && choosable.size() == 1) {
        // DEMONSTRATE: "choose an opponent" with one opponent left is no choice; nobody is asked.
        state.chosenPlayer = choosable.first();
    } else {
        if (!state.ask(spec, keys)) {
            return true;
        }
        state.chosenPlayer = findLivePlayer(state.game, keys.first().mid(1).toInt());
    }
    if (!nobodyToChoose) {
        state.playerWasChosen = true;
        state.playerPickedHere = true;
    }
    if (!nobodyToChoose && rules::ExpandLinkSpec(link).rememberChosen().trimmed() == QLatin1String("True")) {
        // The chosen player joins the resolve's remembered players, so a later
        // `Choices$ Player.!IsRemembered`, `Player.IsRemembered` or `Defined$ Remembered` reads it.
        state.expansionRemembered.players.append(state.chosenPlayer);
        state.expansionRemembered.playersProduced = true;
    }
    return false;
}

bool linkIsAskedByHandler(const rules::ScriptAbility &link)
{
    // an Optional$ Sacrifice with SacValid$ asks its own "up to Amount" pick instead.
    // An Optional$ Play gated by ConditionCheckSVar$ asks in PlayHandler::plan, once the condition
    // is known to hold (the suspend cast is offered only when the last time counter was removed).
    // A ForgetPlayed$ Play, and a conditional move of the remembered library card behind it,
    // also ask in their handlers: after the card was revealed, and only if it can be cast or moved.
    // An Optional$ turn-up that reveals first or judges the new face asks in
    // SetStateHandler::plan, after the reveal and the face check (a declined "may" still reveals).
    return link.api == QLatin1String(
                           "ChangeCombatants") || // each creature's "may reselect" is its pick
                                                  // Clone asks "become a copy of ...?" itself once both cards are
                                                  // known. The exception is a card named by CloneTarget$ Remembered or
                                                  // Imprinted: planFramedBecomer leaves the question to this prompt.
           (link.api == QLatin1String("Clone") &&
            rules::ExpandLinkSpec(link).cloneTarget().trimmed() != QLatin1String("Remembered") &&
            rules::ExpandLinkSpec(link).cloneTarget().trimmed() != QLatin1String("Imprinted")) ||
           // Each other stack object's arrow gets its own optional new-target pick (CR 115.7a: any number).
           (link.api == QLatin1String("ChangeTargets") &&
            rules::ExpandLinkSpec(link).defined().trimmed() == QLatin1String("ValidStack SpellAbility")) ||
           (link.api == QLatin1String("SetState") &&
            (rules::ExpandLinkSpec(link).hasRevealFirst() || rules::ExpandLinkSpec(link).hasValidNewFace())) ||
           (link.api == QLatin1String("Play") &&
            (rules::ExpandLinkSpec(link).hasConditionCheckSVar() ||
             rules::ExpandLinkSpec(link).hasOrOtherConditionSVarCompare() ||
             rules::ExpandLinkSpec(link).hasForgetPlayed() || rules::ExpandLinkSpec(link).hasRememberPlayed() ||
             // The top card of the library (Galvanoth) is known only after the reveal, and its ConditionDefined$ gate
             // is judged then, so the "may" is asked in PlayHandler::plan, not blindly up front.
             rules::ExpandLinkSpec(link).defined().trimmed() == QLatin1String("TopOfLibrary") ||
             // An `Amount$ X` ("up to X") Play picks and confirms in PlayHandler::plan, once its cards
             // are known (a dig reveals them first), not in a blind "Do you want to Play?" up front.
             (rules::ExpandLinkSpec(link).hasAmount() && !rules::ExpandLinkSpec(link).amount().trimmed().isEmpty() &&
              rules::ExpandLinkSpec(link).amount().trimmed() != QLatin1String("All") &&
              !rules::ExpandLinkSpec(link).amount().trimmed().at(0).isDigit()) ||
             // The player who casts it is the one asked, in PlayHandler::plan.
             (rules::ExpandLinkSpec(link).hasController() &&
              rules::ExpandLinkSpec(link).controller().trimmed() != QLatin1String("You")))) ||
           rules::movesRememberedFromLibraryIf(link) || rules::asksExiledCardMove(link) ||
           // The chosen card's "may" is asked by the move itself, where it is reached and the card is chosen.
           rules::isRecordedChosenMove(link) ||
           // Each scrying player's own "may" is asked by the Scry handler.
           rules::scryAsksEachPlayer(link) ||
           // An Optional$ TgtChoose Discard's "may" is each discarding player's own up-to-N pick (the Discard arm).
           rules::optionalDiscardPick(link) ||
           // An Optional$ Mode$ Hand Discard of a player group: each player's own yes/no (the Discard arm).
           rules::optionalHandDiscardEach(link) ||
           // The untargeted Haunting encode asks its own "may" once a creature to encode on is known, so
           // with no creature there is no question.
           (link.api == QLatin1String("ChangeZone") &&
            rules::ExpandLinkSpec(link).haunting().trimmed() == QLatin1String("True") &&
            !rules::ExpandLinkSpec(link).hasValidTgts() &&
            rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True"));
}

bool resolveOptionalPrompt(ExpansionState &state,
                           const rules::ScriptAbility &link,
                           const QStringList &linkCheck,
                           bool &run,
                           bool &notAsked,
                           bool &lateOptional)
{
    QStringList keys;
    // A DealDamage whose OptionalDecider$ is the target's controller asks that player the "may".
    const bool targetControllerDecides = rules::dealDamageTargetControllerDecider(link);
    // An arm link of a Branch planned after a pause asks its plain "may" when the plan reaches it, once
    // the Branch's gate has been read on the live board (a false Branch asks nothing: CR 608.2c, 608.2d).
    lateOptional = state.lateOptionalArm && linkCheck.isEmpty() && !linkIsAskedByHandler(link) &&
                   !targetControllerDecides && rules::ExpandLinkSpec(link).hasNamed(rules::BranchPlan::sideKey()) &&
                   rules::lateOptionalArmForm(link);
    if (lateOptional) {
        // A declined link records its memory as known, as below (a number with no earlier one is a known 0).
        if (rules::ExpandLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True")) {
            state.optionalRememberAmount = true;
        }
        if (rules::ExpandLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberPut().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberCards().trimmed() == QLatin1String("True")) {
            state.optionalRememberCards = true;
        }
    }
    if (linkCheck.isEmpty() && !lateOptional &&
        (rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True") || targetControllerDecides) &&
        // A trigger's own cost is the one question ("you may pay ..."), not asked twice.
        !rules::ExpandLinkSpec(link).hasUnlessTriggerCost() &&
        !(link.api == QLatin1String("Sacrifice") && rules::ExpandLinkSpec(link).hasSacValid()) &&
        !linkIsAskedByHandler(link) &&
        // Planeswalk and ChaosEnsues are logged no-ops without a planar deck: nothing to opt out of, so no
        // question is asked.
        link.api != QLatin1String("Planeswalk") && link.api != QLatin1String("ChaosEnsues") &&
        // The "may" is each pick, which can take none and is asked when the cards are known.
        !rules::picksOneOfEachFromGraveyard(link) &&
        // An Optional$ Dig's (or DigMultiple's) "may" is its pick, which can take none; declining must not
        // drop the rest.
        !((link.api == QLatin1String("Dig") || link.api == QLatin1String("DigMultiple")) &&
          rules::ExpandLinkSpec(link).changeNum() != QLatin1String("All"))) {
        // A copy of the triggering ability gated by ConditionPresent$ that an earlier link of the chain can change
        // (Firebender Ascension: its own counter) is judged after that link, so asking "you may copy" up front
        // would ask when the gate is closed. Left to the players until the question can wait for the gate.
        if (link.api == QLatin1String("CopySpellAbility") &&
            rules::ExpandLinkSpec(link).defined().trimmed() == QLatin1String("TriggeredSpellAbility") &&
            rules::ExpandLinkSpec(link).hasConditionPresent() && !state.chain.isEmpty()) {
            const QString gateWhy = QStringLiteral(
                "the copy's condition depends on an earlier step, so whether to ask can't be told up front; "
                "do it by hand");
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), state.card->getName(), {}, link.api,
                                   gateWhy, QStringLiteral("resolve"));
            state.halted = true;
            state.prompts->refusal = gateWhy;
            return true;
        }
        PromptSpec spec;
        const QString controllerParam = rules::ExpandLinkSpec(link).controller().trimmed();
        spec.kind = PromptSpec::Confirm;
        // CopySpellAbility `Controller$ TargetedController`: the target permanent's controller decides, read
        // like the other target-controller deciders below (the targets aren't known during prompt expansion).
        // `TargetedPlayer` / `Targeted` (Chain of Smog, Parnesse) name the targeted player, or the controller
        // of a targeted card, the same way.
        const bool copyTargetCtrl =
            link.api == QLatin1String("CopySpellAbility") &&
            (controllerParam == QLatin1String("TargetedController") ||
             controllerParam == QLatin1String("TargetedPlayer") || controllerParam == QLatin1String("Targeted"));
        // "target player searches their library ...: you may" (Auditore Ambush): the targeted player
        // is the searcher, so the "may" is theirs too.
        const QString searchChooser = rules::ExpandLinkSpec(link).chooser().trimmed();
        const bool targetSearchDecides =
            link.api == QLatin1String("ChangeZone") && rules::ExpandLinkSpec(link).hasValidTgts() &&
            rules::ExpandLinkSpec(link).origin().trimmed() == QLatin1String("Library") &&
            (searchChooser == QLatin1String("Targeted") || searchChooser == QLatin1String("TargetedPlayer"));
        const bool forTargetCtrl =
            targetControllerDecides || copyTargetCtrl || targetSearchDecides ||
            rules::ExpandLinkSpec(link).definedPlayer().trimmed() == QLatin1String("TargetedController") ||
            rules::ExpandLinkSpec(link).defined().trimmed() == QLatin1String("TargetedController");
        if (link.api == QLatin1String("CopySpellAbility") && !controllerParam.isEmpty() &&
            controllerParam != QLatin1String("You") && !copyTargetCtrl) {
            const QString earlierRefusal = state.definedRefusal;
            state.definedRefusal.clear();
            const QList<Server_Player *> copyControllers = state.definedPlayers(controllerParam);
            QString why = state.definedRefusal;
            state.definedRefusal = earlierRefusal;
            if (why.isEmpty() && copyControllers.size() > 1) {
                why = QStringLiteral("this effect needs one player to decide whether to copy");
            }
            if (!why.isEmpty()) {
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), state.card->getName(), {},
                                       link.api, why, QStringLiteral("resolve"));
                state.halted = true;
                state.prompts->refusal = why;
                return true;
            }
            if (copyControllers.isEmpty()) {
                // The named player has left the game: nobody is left to choose, so the copy is declined.
                run = false;
                state.choiceResolvedToNoOp = true;
            } else {
                spec.responderId = copyControllers.first()->getPlayerId();
            }
        }
        if (forTargetCtrl) {
            Server_Player *responder = nullptr;
            bool nobodyTargeted = false; // an "up to one target" with no target
            // The searching link names its own player target (it is not in the chain yet).
            // A ChangeZone that targets the card whose controller decides names that target itself too.
            const bool ownTargetController =
                link.api == QLatin1String("ChangeZone") && rules::ExpandLinkSpec(link).hasValidTgts() &&
                rules::ExpandLinkSpec(link).definedPlayer().trimmed() == QLatin1String("TargetedController");
            const QList<rules::ScriptAbility> targetLinks =
                (targetSearchDecides || ownTargetController) ? QList<rules::ScriptAbility>{link} : state.chain;
            for (const rules::ScriptAbility &prev : targetLinks) {
                if (!rules::ExpandLinkSpec(prev).hasValidTgts()) {
                    continue;
                }
                const QStringList otherZones = targetZonesOf(prev);
                int earlyMin = 1;
                int earlyMax = 1;
                targetRange(prev, earlyMin, earlyMax);
                QList<Server_Arrow *> earlyArrows = arrowsFrom(state.caster, state.card);
                if (targetSearchDecides) {
                    // A Charm with both modes also has the other mode's arrow: only the player one is this link's.
                    earlyArrows.erase(std::remove_if(earlyArrows.begin(), earlyArrows.end(),
                                                     [](const Server_Arrow *arrow) {
                                                         return !dynamic_cast<const Server_Player *>(
                                                             arrow->getTargetItem());
                                                     }),
                                      earlyArrows.end());
                }
                if (earlyArrows.isEmpty() && (state.card->isOfferedTrigger() || state.charmModeChosen)) {
                    // An offered trigger or chosen Charm mode has its targets picked at resolve, after this
                    // prompt is built, so nobody can be named to decide yet (and "up to one" must not be read
                    // as "no target"). Leave it to the players rather than skip the copy.
                    const QString pickWhy = QStringLiteral(
                        "the targets are picked as this resolves, so who decides on the copy isn't known; "
                        "do it by hand");
                    gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), state.card->getName(), {},
                                           link.api, pickWhy, QStringLiteral("resolve"));
                    state.halted = true;
                    state.prompts->refusal = pickWhy;
                    return true;
                }
                QString why = arrowCountReason(state.card, prev, earlyMin, earlyMax, earlyArrows.size());
                QList<Target> earlyTargets;
                if (why.isEmpty()) {
                    QStringList earlyDropped;
                    why = readLinkTargets(state.library, state.caster, state.card, state.sourcePermanent, prev,
                                          earlyArrows, earlyTargets, earlyDropped, otherZones, false);
                }
                if (!why.isEmpty() && ownTargetController) {
                    // CR 608.2b: only a target that is gone (its arrow vanished) or became illegal fizzles
                    // the link without asking anyone. A target that was never chosen, or too many arrows, is the
                    // player's to fix: refuse so they can draw or remove arrows.
                    const bool neverChosen = earlyArrows.isEmpty() && state.card->getVanishedTargets() == 0;
                    const bool tooMany = earlyArrows.size() > earlyMax;
                    const bool shortNotVanished = !earlyArrows.isEmpty() && earlyArrows.size() < earlyMin &&
                                                  !vanishedCoversShortfall(state.card, earlyMin, earlyArrows.size());
                    if (neverChosen || tooMany || shortNotVanished) {
                        state.halted = true;
                        state.prompts->refusal = why;
                        state.prompts->missingTargets = neverChosen && needsDrawnTarget(prev, earlyMin);
                        return true;
                    }
                    nobodyTargeted = true;
                    why.clear();
                    break;
                }
                if (!why.isEmpty()) {
                    state.halted = true;
                    state.prompts->refusal = why;
                    state.prompts->missingTargets = earlyArrows.isEmpty() && state.card->getVanishedTargets() == 0 &&
                                                    needsDrawnTarget(prev, earlyMin);
                    return true;
                }
                if (earlyTargets.size() == 1) {
                    responder = earlyTargets.first().controller;
                    if (!responder && (copyTargetCtrl || targetSearchDecides)) {
                        responder = earlyTargets.first().player;
                    }
                }
                nobodyTargeted = copyTargetCtrl && earlyMin == 0 && earlyArrows.isEmpty();
                if (ownTargetController && !responder) {
                    nobodyTargeted = true; // every target was dropped as illegal: nothing to ask (CR 608.2b)
                }
                break;
            }
            if (nobodyTargeted) {
                run = false;
                state.choiceResolvedToNoOp = true;
            } else if (!responder) {
                state.halted = true;
                state.prompts->refusal = QStringLiteral("this effect needs a targeted permanent or spell's controller");
                return true;
            }
            if (nobodyTargeted) {
                // nothing to copy for
            } else if (responder->getConceded()) {
                run = false;
                state.choiceResolvedToNoOp = true;
                state.noOpPlayerTargets += targetSearchDecides ? 1 : 0;
            } else {
                spec.responderId = responder->getPlayerId();
            }
        } else if (link.api == QLatin1String("ChangeZone") && rules::ExpandLinkSpec(link).hasValidTgts() &&
                   rules::ExpandLinkSpec(link).origin().trimmed() == QLatin1String("Library") &&
                   rules::ExpandLinkSpec(link).definedPlayer().trimmed() == QLatin1String("TriggeredPlayer") &&
                   rules::ExpandLinkSpec(link).chooser().trimmed() == QLatin1String("TriggeredPlayer")) {
            // Oath of Lieges: the trigger's player is the searcher, so the "may" is theirs, not the
            // caster's. It is asked only when a target is legal: with none, the trigger does nothing (CR 603.3d).
            const QList<Server_Player *> searchers = state.definedPlayers(QStringLiteral("TriggeredPlayer"));
            if (searchers.size() != 1 || !searchers.first() || searchers.first()->getConceded()) {
                run = false;
                state.choiceResolvedToNoOp = true;
            } else {
                const QString valid = rules::ExpandLinkSpec(link).validTgts().trimmed();
                const rules::TargetSpec tgtSpec = rules::TargetSpec::parse(valid, true);
                bool anyTarget = false;
                for (Server_Player *each : state.players) {
                    QString why;
                    if (playerTargetLegality(tgtSpec, valid, state.caster, each, why, &state.library, state.card) !=
                        Legality::Illegal) {
                        anyTarget = true;
                        break;
                    }
                }
                if (!anyTarget) {
                    run = false;
                    state.choiceResolvedToNoOp = true;
                } else {
                    spec.responderId = searchers.first()->getPlayerId();
                }
            }
        } else if (link.api == QLatin1String("AddOrRemoveCounter") && rules::ExpandLinkSpec(link).hasDefinedPlayer()) {
            // The DefinedPlayer$ (the triggered player) decides, so the "may" goes to them too.
            const QList<Server_Player *> deciders =
                state.definedPlayers(rules::ExpandLinkSpec(link).definedPlayer().trimmed());
            if (deciders.isEmpty()) {
                // The named player has left the game: nobody is left to choose, so the optional counter step is
                // skipped and the rest of the chain (the sacrifice, the damage) still resolves.
                run = false;
                state.choiceResolvedToNoOp = true;
            } else if (deciders.size() != 1 || !deciders.first()) {
                state.halted = true;
                state.prompts->refusal = QStringLiteral("can't tell who chooses the counters; do it by hand");
                return true;
            } else {
                spec.responderId = deciders.first()->getPlayerId();
            }
        }
        // A declined optional link never becomes its Remember producer: Forge adds nothing, so the memory
        // stays as the earlier links left it. Note it here so the segment starts with that state known
        // whether the player says yes or no (a number with no earlier one is a known 0).
        if (rules::ExpandLinkSpec(link).rememberPut().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberCards().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberControlled().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberExchanged().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberChanged().trimmed() == QLatin1String("True") ||
            rules::ExpandLinkSpec(link).rememberDiscarded().trimmed() == QLatin1String("True")) {
            state.optionalRememberCards = true;
        }
        if (rules::ExpandLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True")) {
            state.optionalRememberAmount = true;
        }
        // A condition that already fails leaves nothing to say yes to. The link stays in the chain (it
        // may hold the targets) and does nothing.
        const auto alreadyFails = [&]() {
            EffectPlanContext gateContext;
            gateContext.game = state.game;
            gateContext.caster = state.caster;
            gateContext.library = &state.library;
            gateContext.spell = state.card;
            gateContext.svars = &state.expandedSvars;
            gateContext.readLibraryCards = &state.prompts->readLibraryCards;
            gateContext.sourcePermanent = state.sourcePermanent;
            gateContext.players = state.players;
            gateContext.plannedAscend = state.spellAscends;
            if (state.card->isOfferedTrigger() && !state.wardOffer) {
                gateContext.triggeredCard = state.card->getOfferedEventCard();
                gateContext.triggeredSpell = state.card->getOfferedEventSpell();
                gateContext.triggeredSourceSa = state.card->getOfferedEventSourceSa();
            }
            return guardedeffect::knownToFail(link, state.chain, gateContext);
        };
        notAsked = run && alreadyFails();
        if (run && !notAsked) {
            QString desc = rules::ExpandLinkSpec(link).spellDescription().trimmed();
            if (desc.isEmpty() && link.api == QLatin1String("ChangeZone") &&
                rules::ExpandLinkSpec(link).origin().trimmed() == QLatin1String("Library")) {
                const QString what = rules::ExpandLinkSpec(link).changeTypeDesc(QStringLiteral("a card")).trimmed();
                desc = QStringLiteral("search your library for %1").arg(what);
            }
            if (desc.isEmpty() && link.api == QLatin1String("AddOrRemoveCounter")) {
                // Name the counter (and the card, for Defined$ Self) instead of the bare API word.
                const QString kind = rules::ExpandLinkSpec(link).counterType().trimmed();
                const QString counter =
                    kind.isEmpty() || kind == QLatin1String("Any")
                        ? QStringLiteral("a counter")
                        : QStringLiteral("%1 %2 counter")
                              .arg(QStringLiteral("aeiou").contains(kind.at(0).toLower()) ? QStringLiteral("an")
                                                                                          : QStringLiteral("a"),
                                   kind.toLower());
                desc = rules::ExpandLinkSpec(link).defined().trimmed() == QLatin1String("Self")
                           ? QStringLiteral("put %1 on %2 or remove one from it").arg(counter, state.card->getName())
                           : QStringLiteral("put or remove %1").arg(counter);
            }
            spec = confirmPrompt(spec.responderId,
                                 QStringLiteral("Do you want to %1?").arg(desc.isEmpty() ? link.api : desc));
            if (!state.ask(spec, keys)) {
                return true;
            }
            run = keys.first() == QLatin1String("yes");
            if (!run) {
                state.choiceResolvedToNoOp = true;
                state.noOpPlayerTargets += targetSearchDecides ? 1 : 0;
            }
        }
    }
    return false;
}

bool resolveUnlessPayers(ExpansionState &state,
                         const rules::UnlessSpec &unless,
                         const rules::ScriptAbility &link,
                         QList<Server_Player *> &payers)
{
    Server_Player *singlePayer = state.caster;
    if (unless.payer == rules::UnlessSpec::Payer::Triggering) {
        singlePayer = state.card->getOfferedEventPlayer() >= 0
                          ? findLivePlayer(state.game, state.card->getOfferedEventPlayer())
                          : nullptr;
    } else if (unless.payer == rules::UnlessSpec::Payer::Targeted) {
        singlePayer = state.lateTargetedPayer;
    }
    if (unless.payer == rules::UnlessSpec::Payer::Any || unless.payer == rules::UnlessSpec::Payer::Defined) {
        // UnlessPayer$ Player: any player may pay, asked in turn order from the active player (rule 101.4),
        // stopping at the first who pays. A Defined payer is the players that form names, in the same
        // order (Opponent: each opponent in turn until one pays).
        // Seat order (backwards while turn order is reversed), starting at the active player's seat; a
        // player who has conceded is skipped, so the next live player in turn order is asked first.
        const QList<int> seats =
            state.game->seatsFrom(state.game->turn().getActivePlayer(), state.game->turnOrderStep());
        QList<Server_Player *> named = state.players;
        if (unless.payer == rules::UnlessSpec::Payer::Defined) {
            const QString earlierRefusal = state.definedRefusal;
            state.definedRefusal.clear();
            named = state.definedPlayers(unless.payerText);
            QString payerRefusal = state.definedRefusal;
            state.definedRefusal = earlierRefusal;
            if (payerRefusal.isEmpty() &&
                rules::PlayerSpec::parse(unless.payerText).kind == rules::PlayerSpec::Kind::RememberedPlayer &&
                rules::PlayerSpec::parse(unless.payerText).rememberedId < 0) {
                // A RepeatEach card whose controller the server never worked out names no payer.
                payerRefusal = QStringLiteral("can't tell who controls the card this effect is on; "
                                              "resolve it by hand");
            }
            if (!payerRefusal.isEmpty()) {
                // A payer that can't be worked out is a refusal, never a skipped question.
                state.halted = true;
                const QString reason = payerRefusal;
                gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                state.prompts->refusal = reason;
                return true;
            }
        }
        for (int id : seats) {
            for (Server_Player *p : std::as_const(named)) {
                if (p->getPlayerId() == id) {
                    payers.append(p);
                }
            }
        }
    } else if (singlePayer) {
        payers.append(singlePayer);
    }
    return false;
}

bool computePlannedPerCounter(ExpansionState &state,
                              const rules::UnlessSpec &unless,
                              const rules::ScriptAbility &link,
                              const EffectPlanContext &unlessContext,
                              int &perCounterTimes)
{
    // Counters of the type on the source now, plus those earlier links of this
    // resolve put on it (the age counter goes on first, and counts, after counter replacements).

    // CR 608.2b / 400.7: a source that has left the battlefield (or came back as a new object) is no
    // longer the permanent the upkeep was charged for. It has no age counters to charge for, so the cost
    // owes nothing and the part that would act on it does nothing; the ability still resolves.
    if (!unless.perCounter.isEmpty() && state.sourcePermanent) {
        const int counterId = state.sourcePermanent->counterIdForType(unless.perCounter);
        perCounterTimes = counterId >= 0 ? state.sourcePermanent->getCounter(counterId) : 0;
        Server_Player *sourceController =
            state.sourcePermanent->getZone()
                ? qobject_cast<Server_Player *>(state.sourcePermanent->getZone()->getPlayer())
                : nullptr;
        if (!sourceController) {
            sourceController = state.caster;
        }
        for (const rules::ScriptAbility &earlier : std::as_const(state.chain)) {
            if (earlier.api == QLatin1String("PutCounter") &&
                rules::ExpandLinkSpec(earlier).defined(QStringLiteral("Self")).trimmed() == QLatin1String("Self") &&
                Server_Card::normalizeCounterType(rules::ExpandLinkSpec(earlier).counterType()) ==
                    Server_Card::normalizeCounterType(unless.perCounter)) {
                if (counterId < 0) {
                    state.halted = true;
                    const QString reason =
                        QStringLiteral("%1 can't hold another kind of counter (%2); resolve it by hand")
                            .arg(nameOf(state.sourcePermanent), unless.perCounter);
                    gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                                           earlier.api, reason, QStringLiteral("resolve"));
                    state.prompts->refusal = reason;
                    return true;
                }
                if (const effectsupport::EventGateResult gate = effectsupport::counterGate(
                        state.game, state.library, state.players,
                        effectsupport::CounterPlacement::onCard(state.sourcePermanent, sourceController,
                                                                rules::ExpandLinkSpec(earlier).counterType().trimmed(),
                                                                state.caster, state.card),
                        nameOf(state.card), earlier.api);
                    !gate.allowed()) {
                    state.halted = true;
                    state.prompts->refusal = gate.reason;
                    return true;
                }
                const auto rawAdded =
                    effectsupport::readCount(earlier, QStringLiteral("CounterNum"), unlessContext, QStringLiteral("1"));
                if (!rawAdded) {
                    state.halted = true;
                    const QString reason = QStringLiteral("this effect has no counter amount the server can read");
                    gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {},
                                           earlier.api, reason, QStringLiteral("resolve"));
                    state.prompts->refusal = reason;
                    return true;
                }
                const int landing = effectsupport::replacedCounterCount(
                    state.library, state.players, state.sourcePermanent, sourceController,
                    rules::ExpandLinkSpec(earlier).counterType().trimmed(), *rawAdded, state.caster);
                perCounterTimes += qMax(0, landing);
            }
        }
    }
    return false;
}

// `Waterbend<N>`: each untapped artifact or creature the payer controls pays {1} of the cost,
// the rest is paid from the pool. The payer says pay, then how many to tap (when that is a choice);
// a Tap link picks them and the owed mana is lowered by that many.
bool promptWaterbendUnless(ExpansionState &state,
                           const rules::ScriptAbility &link,
                           const rules::UnlessSpec &unless,
                           Server_Player *payer,
                           int question,
                           QStringList &keys,
                           int &waterbendTaps,
                           bool &askedBefore)
{
    if (!state.unlessPoolLeft.contains(payer->getPlayerId())) {
        state.unlessPoolLeft.insert(payer->getPlayerId(), CostPayer::poolOf(payer));
    }
    const rules::ManaPool &pool = state.unlessPoolLeft[payer->getPlayerId()];
    const rules::ValidSelector tappable = rules::ValidSelector::parse(QStringLiteral("Artifact,Creature"));
    int available = 0;
    for (const Server_Card *each : serverrules::permanentsOf(payer)) {
        if (!each->getTapped() &&
            tappable.matches(serverrules::factsOf(state.library, each, true)) != rules::Match::No) {
            ++available;
        }
    }
    const int most = qMin(unless.waterbend, available);
    int least = -1;
    for (int taps = 0; taps <= most && least < 0; ++taps) {
        if (taps == unless.waterbend || unlessManaCovers(rules::Cost::parse(QString::number(unless.waterbend - taps)),
                                                         pool, unlessConv(payer, state.library))) {
            least = taps;
        }
    }
    // When the pool is short, ask the payer with the same prompt the plain mana-only UnlessCost uses;
    // decline without asking only when untapped lands, artifacts and creatures plus the pool cannot
    // cover the cost.
    int untappedPayables = 0;
    bool askedShort = false;
    bool hasUntappedLandOrArtifact = false;
    const rules::ValidSelector landOrArtifactCreature =
        rules::ValidSelector::parse(QStringLiteral("Land,Artifact,Creature"));
    for (const Server_Card *each : serverrules::permanentsOf(payer)) {
        if (!each->getTapped() &&
            landOrArtifactCreature.matches(serverrules::factsOf(state.library, each, true)) != rules::Match::No) {
            ++untappedPayables;
            const rules::ValidSelector landOrArtifact = rules::ValidSelector::parse(QStringLiteral("Land,Artifact"));
            if (landOrArtifact.matches(serverrules::factsOf(state.library, each, true)) != rules::Match::No) {
                hasUntappedLandOrArtifact = true;
            }
        }
    }
    // Ask whenever any untapped land or artifact exists (it may produce mana), or the old count covers
    // the cost.
    if (least < 0 && !hasUntappedLandOrArtifact && untappedPayables + pool.total() < unless.waterbend) {
        keys =
            QStringList{QStringLiteral("decline")}; // too few untapped permanents and too little mana to pay: not asked
    } else {
        askedShort = least < 0;
        if (least < 0) {
            least = most; // assume we tap all available permanents when asking
        }
        const QString raw = rules::ExpandLinkSpec(link).unlessCost().trimmed();
        PromptSpec whole = twoOptionPrompt(
            PromptSpec::UnlessPay, payer->getPlayerId(),
            QStringLiteral("Pay %1, or the effect of %2 happens?").arg(raw, nameOf(state.card)), QStringLiteral("pay"),
            QStringLiteral("decline"), QStringLiteral("Pay %1").arg(raw), QStringLiteral("Don't pay"));
        if (askedShort) {
            // Short pool: the one question is asked later, with the tap-your-mana-first notice, so
            // a decline is final and a Pay answer is not stored for a later, different question.
            keys = QStringList{QStringLiteral("pay")};
        } else if (!state.ask(whole, keys)) {
            return true;
        }
        if (!askedShort && !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
            return true; // answers left over from a plan where the pool was short: the last one decides
        }
        waterbendTaps = least;
        if (keys.first() == QLatin1String("pay") && least < most) {
            PromptSpec number;
            number.kind = PromptSpec::PickAmounts;
            number.responderId = payer->getPlayerId();
            number.min = least;
            number.max = most;
            number.text = QStringLiteral("Choose how many artifacts and creatures to tap to pay %1 "
                                         "(the rest is paid with mana) for %2")
                              .arg(raw, nameOf(state.card));
            PromptOption option;
            option.key = QStringLiteral("x");
            option.label = QStringLiteral("Permanents");
            option.max = most;
            option.suggested = least;
            number.options.append(option);
            QStringList amounts;
            if (!state.ask(number, amounts)) {
                return true;
            }
            waterbendTaps = qBound(least, amounts.isEmpty() ? least : amounts.first().toInt(), most);
        }
    }
    // Asked while the pool is short: let takeUnlessMana ask again, so Pay with untapped mana is not a
    // decline.
    askedBefore = !askedShort;
    return false;
}

bool promptVariableUnless(ExpansionState &state,
                          const rules::ScriptAbility &link,
                          rules::UnlessSpec &unless,
                          Server_Player *payer,
                          int question,
                          int plannedEnergy,
                          const std::function<bool(const rules::CostPart &)> &isFreeX,
                          const std::function<bool(rules::CostPart &)> &resolveAmount,
                          const std::function<void(int)> &setUnlessXPaid,
                          QStringList &keys,
                          bool &askedWithShortMana,
                          bool &amountsKnown,
                          bool &askedBefore)
{
    if (!state.unlessPoolLeft.contains(payer->getPlayerId())) {
        state.unlessPoolLeft.insert(payer->getPlayerId(), CostPayer::poolOf(payer));
    }
    const rules::ManaPool &pool = state.unlessPoolLeft[payer->getPlayerId()];
    const rules::ManaConversion conversion = unlessConv(payer, state.library);
    // The floating pool bounds how much X (or how many repeats) can be paid now, before the payer
    // taps sources. A short pool must not decline the cost unasked: the retry question below
    // lets them tap mana first, and only a payer with nothing that could pay is declined.
    const bool poolBoundsX = unless.variable || unless.manaX || unless.manaTimes;
    int capacity = INT_MAX;
    int poolCapacity = INT_MAX;
    if (unless.variable) {
        poolCapacity = qMin(poolCapacity, pool.total());
    }
    for (const rules::CostPart &each : unless.allParts()) {
        if (isFreeX(each)) {
            capacity = qMin(capacity, unlessPartCapacity(each, state.library, payer, state.caster,
                                                         state.sourcePermanent, state.offerEvent, plannedEnergy));
        }
    }
    if (unless.manaX) {
        // An X mana shard is generic, so the pool bounds the announced X. The
        // chooser is the one the payment below uses: a value it can pay is offered, no other.
        int low = 0;
        int high = pool.total();
        while (low < high) {
            const int middle = (low + high + 1) / 2;
            if (!unlessChosenSpend(unless.cost.withX(middle), pool, conversion).isEmpty()) {
                low = middle;
            } else {
                high = middle - 1;
            }
        }
        poolCapacity = qMin(poolCapacity, low);
    }
    if (unless.manaTimes) {
        // The announced count is bounded by what the pool can pay for that many units
        // (and by `AnnounceMax$`), chosen the way the payment below chooses.
        int low = 0;
        int high = unless.timesMax >= 0 ? unless.timesMax : pool.total();
        while (low < high) {
            const int middle = (low + high + 1) / 2;
            if (!unlessChosenSpend(rules::Cost().plus(unless.cost, middle), pool, conversion).isEmpty()) {
                low = middle;
            } else {
                high = middle - 1;
            }
        }
        poolCapacity = qMin(poolCapacity, low);
    }
    capacity = qMin(capacity, poolCapacity);
    const QString raw = rules::ExpandLinkSpec(link).unlessCost().trimmed();
    bool othersPayable =
        unlessPartPayable(unless, state.library, payer, state.caster, state.sourcePermanent, state.offerEvent,
                          plannedEnergy, state.unlessGraveTaken.value(payer->getPlayerId()));
    const bool shortPool =
        (unless.hasMana && !unlessManaCovers(unless.cost, pool, conversion)) || (poolBoundsX && poolCapacity < 1);
    if (shortPool) {
        // A short floating pool does not mean the payer can't pay; they may tap sources
        // first. Ask them like the plain mana-only UnlessCost, declining only when nothing they
        // control could pay.
        othersPayable = othersPayable && unlessPayerMightPayMana(payer, state.library);
    }
    if (!othersPayable || (capacity < 1 && !(shortPool && poolBoundsX))) {
        keys = QStringList{QStringLiteral("decline")}; // nothing can be paid: nothing asked
    } else {
        PromptSpec whole = twoOptionPrompt(
            PromptSpec::UnlessPay, payer->getPlayerId(),
            unless.switched ? QStringLiteral("Pay %1 to get the effect of %2?").arg(raw, nameOf(state.card))
                            : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(raw, nameOf(state.card)),
            QStringLiteral("pay"), QStringLiteral("decline"), QStringLiteral("Pay %1").arg(raw),
            QStringLiteral("Don't pay"));
        if (unless.mandatory) {
            keys = QStringList{QStringLiteral("pay")}; // A payable Mandatory cost isn't asked
        } else if (!state.ask(whole, keys)) {
            return true;
        }
        if (capacity < 1) {
            // The pool cannot pay even the smallest announced amount, but the payer controls
            // something that could produce mana. Ask them to tap it first, then pay again (or
            // decline), like the plain mana-only UnlessCost's retry question. A plan that already
            // has enough mana takes the leftover answer below instead.
            if (keys.first() == QLatin1String("pay")) {
                PromptSpec retry = whole;
                const QString repay = unlessRetryKey(true, question, payer->getPlayerId());
                const QString redecline = unlessRetryKey(false, question, payer->getPlayerId());
                retry.options = {{repay, QStringLiteral("Pay %1").arg(raw)}, {redecline, QStringLiteral("Don't pay")}};
                retry.text = QStringLiteral("Not enough mana is floating to pay %1; tap your mana "
                                            "first, then pay again, or decline.")
                                 .arg(raw);
                for (;;) {
                    QStringList retryKeys;
                    if (!state.ask(retry, retryKeys)) {
                        return true;
                    }
                    keys = QStringList{retryKeys.first() == repay ? QStringLiteral("pay") : QStringLiteral("decline")};
                    if (keys.first() != QLatin1String("pay")) {
                        break;
                    }
                    // Still nothing can be paid from the pool on this plan: ask again.
                }
            }
        } else {
            if (keys.first() == QLatin1String("pay") &&
                !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
                return true; // a tap-first answer from an earlier plan decides
            }
            if (keys.first() == QLatin1String("pay")) {
                PromptSpec number;
                number.kind = PromptSpec::PickAmounts;
                number.responderId = payer->getPlayerId();
                number.min = unless.mandatory ? 1 : 0;
                number.max = capacity;
                number.text =
                    unless.manaTimes
                        ? QStringLiteral("Choose how many times to pay %1 for %2 (at most %3)")
                              .arg(raw, nameOf(state.card))
                              .arg(capacity)
                        : QStringLiteral("Choose X for %1 (at most %2)").arg(nameOf(state.card)).arg(capacity);
                PromptOption option;
                option.key = QStringLiteral("x");
                option.label = QStringLiteral("X");
                option.max = capacity;
                option.suggested = 0;
                number.options.append(option);
                QStringList amounts;
                if (!state.ask(number, amounts)) {
                    return true;
                }
                const int chosen = amounts.isEmpty() ? 0 : qBound(0, amounts.first().toInt(), capacity);
                setUnlessXPaid(chosen);
                bool all = resolveAmount(unless.part);
                for (rules::CostPart &each : unless.extraParts) {
                    all = all && resolveAmount(each);
                }
                amountsKnown = all;
            }
            askedWithShortMana = shortPool && keys.first() == QLatin1String("pay");
            if (!shortPool && !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
                return true; // a re-ask answer from a plan where the pool was short decides
            }
        }
    }
    askedBefore = true;
    return false;
}

void queueCumulativeUpkeepEvent(ExpansionState &state,
                                const rules::ScriptAbility &link,
                                const QList<Server_Player *> &payers,
                                bool paid,
                                int paidBy,
                                int upkeepAgeCounters)
{
    if (rules::ExpandLinkSpec(link).hasCumulativeUpkeep() && state.sourcePermanent &&
        state.game->getAutomateCardEffects()) {
        // The expanded upkeep link was answered (paid, declined, or a cost that
        // can't be paid, which counts as declined). Noted before a declined upkeep sacrifices the source,
        // so the offer keeps its last-known facts and AGE counters; a source that is gone by then is
        // matched through the leaver watcher. The mana is what this payment spent.
        TriggerEvent upkeepEvent;
        upkeepEvent.kind = rules::TriggerSpec::Event::PayCumulativeUpkeep;
        upkeepEvent.subject = state.sourcePermanent;
        upkeepEvent.subjectZoneChanges = state.sourcePermanent->getZoneChanges();
        serverrules::applyPublicIdentity(upkeepEvent, state.sourcePermanent);
        upkeepEvent.controllerId = paidBy >= 0        ? paidBy
                                   : payers.isEmpty() ? state.caster->getPlayerId()
                                                      : payers.first()->getPlayerId();
        upkeepEvent.turnPlayerId = state.game->turn().getActivePlayer();
        upkeepEvent.upkeepPaid = paid;
        upkeepEvent.facts = factsOf(state.library, state.sourcePermanent, true, true);
        if (upkeepEvent.facts.countersKnown && upkeepAgeCounters > 0) {
            // This upkeep's age counter is planned, not on the permanent yet: the unless cost already
            // counted it, and a Paid$ False trigger reads the counters as last known after the sacrifice.
            upkeepEvent.facts.counters.insert(QStringLiteral("AGE"), upkeepAgeCounters);
        }
        // Noted when the plan commits (still before the steps run, so before the sacrifice).
        state.deferredNotes.append(
            {[game = state.game, upkeepEvent](GameEventStorage &) { game->noteTriggerEvent(upkeepEvent); },
             /*keepOnFizzle=*/false});
    }
}

bool applyUnlessPayments(ExpansionState &state,
                         const rules::ScriptAbility &link,
                         const rules::UnlessSpec &unless,
                         int depth,
                         int paidBy,
                         bool remembersSacrificed)
{
    // Each part is paid through its own effect link, first; all of them, so the
    // whole cost is undone as one unit with the effect. A payer other than the caster is named by
    // id, the one form every payment link reads, so they pick and pay only their own cards.
    const int named = unless.payer == rules::UnlessSpec::Payer::You ? -1 : paidBy;
    for (const rules::CostPart &each : unless.allParts()) {
        if (each.kind == QLatin1String("ExileFromGrave") && each.amount >= 1) {
            state.unlessGraveTaken[paidBy] += each.amount;
        }
    }
    // A Forage cost is one of two payments; with both possible the payer picks.
    rules::UnlessSpec::ForageChoice forage = rules::UnlessSpec::ForageChoice::SacrificeFood;
    if (unless.hasForage()) {
        const ForageOptions options = forageOptionsOf(state.library, state.caster, state.sourcePermanent);
        if (options.food && options.exileThree) {
            const PromptSpec which =
                twoOptionPrompt(PromptSpec::PickMode, state.caster->getPlayerId(),
                                QStringLiteral("Forage: sacrifice a Food, or exile three cards from your graveyard?"),
                                QStringLiteral("food"), QStringLiteral("exile"), QStringLiteral("Sacrifice a Food"),
                                QStringLiteral("Exile three cards from your graveyard"));
            QStringList picked;
            if (!state.ask(which, picked)) {
                return true;
            }
            if (picked.value(0) == QLatin1String("exile")) {
                forage = rules::UnlessSpec::ForageChoice::ExileThree;
            }
        } else if (options.exileThree) {
            forage = rules::UnlessSpec::ForageChoice::ExileThree;
        }
    }
    for (const rules::ScriptAbility &payment : unless.paymentLinks(named, forage)) {
        if (payment.api == QLatin1String("FlipCoin")) {
            // A coin flipped as payment is rolled and announced like any flip, now.
            expandLink(state, payment, depth + 1);
            if (state.halted) {
                return true;
            }
            continue;
        }
        rules::ScriptAbility paidLink = payment;
        if (remembersSacrificed && payment.api == QLatin1String("Sacrifice")) {
            // The card sacrificed to pay a switched unless is the `Sacrificed` card of the links
            // after it (the later gate reads the remembered one).
            paidLink.params.append({QStringLiteral("RememberSacrificed"), QStringLiteral("True")});
        }
        if (link.api == QLatin1String("Token") &&
            rules::ExpandLinkSpec(link).tokenRemembered().trimmed() == QLatin1String("ExiledCards") &&
            payment.api == QLatin1String("ChangeZone") &&
            rules::ExpandLinkSpec(payment).defined().trimmed() == QLatin1String("TriggeredNewCard")) {
            // The Token link reads the cards this payment exiles (`TokenRemembered$ ExiledCards`).
            paidLink.params.append({QStringLiteral("RememberChanged"), QStringLiteral("True")});
        }
        state.chain.append(paidLink);
    }
    return false;
}

bool expandUnlessCost(ExpansionState &state,
                      const rules::ScriptAbility &link,
                      rules::UnlessSpec &unless,
                      int depth,
                      const ExpandHooks &hooks,
                      rules::ScriptAbility &toRun,
                      bool &run,
                      bool &stopChain)
{
    // UnlessCost$: the payer may pay; the effect then does not happen (UnlessSwitched$: it
    // happens only if they do). A payer who has left the game never pays.
    toRun = rules::UnlessSpec::stripped(link);
    QList<Server_Player *> payers;
    if (resolveUnlessPayers(state, unless, link, payers)) {
        return true;
    }
    QStringList keys;
    bool paid = false;
    int paidBy = -1;
    int upkeepAgeCounters = 0; // the AGE counters this upkeep's cost was charged for, planned ones included
    for (Server_Player *payer : std::as_const(payers)) {
        if (payer->getConceded()) {
            continue;
        }
        // Counted for every payer of every unless cost, whatever the pool says, so a replay names
        // the same question the same way.
        const int question = state.unlessQuestions++;
        // `UnlessCost$ X` is worked out now, from the spell as it was cast.
        EffectPlanContext unlessContext;
        unlessContext.game = state.game;
        unlessContext.caster = state.caster;
        unlessContext.library = &state.library;
        unlessContext.spell = state.card;
        unlessContext.svars = &state.expandedSvars;
        unlessContext.remembered = &state.expansionRemembered;
        unlessContext.readLibraryCards = &state.prompts->readLibraryCards;
        unlessContext.sourcePermanent = state.sourcePermanent;
        unlessContext.triggeredCard =
            state.card->isOfferedTrigger() && !state.wardOffer ? state.card->getOfferedEventCard() : nullptr;
        unlessContext.triggeredSpell =
            state.card->isOfferedTrigger() && !state.wardOffer ? state.card->getOfferedEventSpell() : nullptr;
        unlessContext.players = state.players;
        unlessContext.plannedAscend = state.spellAscends;
        if (unless.payer == rules::UnlessSpec::Payer::Targeted) {
            unlessContext.targetCard = state.lateTargetedTargetCard;
            unlessContext.targetController = state.lateTargetedTargetController;
            unlessContext.targetPlayer = state.lateTargetedTargetPlayer;
        }
        rules::Cost owedCost;
        QString costText;
        bool owedFree = false;
        bool owedUnpayable = false;
        bool hiddenPrice = false;
        int perCounterTimes = 0;
        if (computePlannedPerCounter(state, unless, link, unlessContext, perCounterTimes)) {
            return true;
        }
        if (!unless.perCounter.isEmpty() && state.sourcePermanent) {
            upkeepAgeCounters = perCounterTimes;
        }
        // An amount named by an SVar (`PayLife<X>`, `Sac<X/Creature>`) is worked out now. A free X
        // (`Count$xPaid`) is asked below, once the payer has said they pay, up to what they can pay.
        bool askedBefore = false;
        // Asked while the pool was short, so takeUnlessMana may re-ask for mana.
        bool askedWithShortMana = false;
        int waterbendTaps = 0; // Permanents the payer taps toward a Waterbend cost
        bool amountsKnown = true;
        const int plannedEnergy = hooks.countPlannedEnergy(unlessContext, payer);
        const auto isFreeX = [&](const rules::CostPart &each) {
            return rules::UnlessSpec::isVariableAmount(each) && each.amountText == unless.xText;
        };
        const auto resolveAmount = [&](rules::CostPart &each) {
            int amount = 0;
            if (each.kind == QLatin1String("LifeTotalHalfUp")) {
                // Half the payer's life, rounded up, worked out now for this payer.
                each.amount = payer->hasLifeCounter() ? qMax(0, (payer->getLifeTotal() + 1) / 2) : 0;
                return true;
            }
            if (!rules::UnlessSpec::isVariableAmount(each)) {
                return true;
            }
            if (!effectsupport::evalAmount(each.amountText, unlessContext, &amount)) {
                return false;
            }
            each.amount = qMax(0, amount);
            return true;
        };
        if (unless.hasPart) {
            if (unless.xText.isEmpty()) {
                amountsKnown = resolveAmount(unless.part);
                for (rules::CostPart &each : unless.extraParts) {
                    amountsKnown = amountsKnown && resolveAmount(each);
                }
            } else {
                // The counted parts now; the free X parts keep amount 0 until it is chosen.
                bool others = resolveAmount(unless.part) || isFreeX(unless.part);
                for (rules::CostPart &each : unless.extraParts) {
                    others = others && (resolveAmount(each) || isFreeX(each));
                }
                amountsKnown = others;
            }
        }
        if (!unless.perCounter.isEmpty() && unless.hasPart) {
            // A life cost per counter (`PayLife<N>`) is owed once for each counter; none owes
            // nothing.
            const QString where = unless.part.description.section(QLatin1Char('/'), 0, 0);
            if (unless.part.kind == QLatin1String("GainControl") ||
                (unless.part.kind == QLatin1String("AddCounter") && !where.isEmpty() &&
                 where != QLatin1String("CARDNAME"))) {
                // Each counter is its own pick of a permanent (paymentLinks repeats them).
                unless.repeatPayments = perCounterTimes;
            } else {
                unless.part.amount = qMax(0, unless.part.amount) * perCounterTimes;
            }
        }
        if (amountsKnown && unless.waterbend > 0 &&
            promptWaterbendUnless(state, link, unless, payer, question, keys, waterbendTaps, askedBefore)) {
            return true;
        }
        if (amountsKnown && !unless.xText.isEmpty() &&
            promptVariableUnless(state, link, unless, payer, question, plannedEnergy, isFreeX, resolveAmount,
                                 hooks.setUnlessXPaid, keys, askedWithShortMana, amountsKnown, askedBefore)) {
            return true;
        }
        if (amountsKnown && !(askedBefore && keys.first() == QLatin1String("decline")) &&
            !unlessOwed(unless, rules::ExpandLinkSpec(link).unlessCost().trimmed(), unlessContext, owedCost, costText,
                        owedFree, perCounterTimes, &owedUnpayable, &hiddenPrice)) {
            amountsKnown = false;
        }
        if (unless.waterbend > 0 && askedBefore && amountsKnown) {
            const int rest = unless.waterbend - waterbendTaps;
            owedCost = rest > 0 ? rules::Cost::parse(QString::number(rest)) : rules::Cost();
            owedFree = rest <= 0;
            costText = QStringLiteral("Waterbend<%1>").arg(unless.waterbend);
        }
        if (!amountsKnown) {
            state.halted = true;
            const QString reason = QStringLiteral("can't work out what the payer owes (UnlessCost$ %1); "
                                                  "resolve it by hand")
                                       .arg(rules::ExpandLinkSpec(link).unlessCost().trimmed());
            gaplog::noteResolveGap(state.game, QStringLiteral("refused:resolve"), nameOf(state.card), {}, link.api,
                                   reason, QStringLiteral("resolve"));
            state.prompts->refusal = reason;
            return true;
        }
        QString askText;
        if (link.api == QLatin1String("Counter") && (state.lateTargetedTargetCard || state.lateTargetedTargetPlayer)) {
            // A late counter-unless names the spell whose controller is asked (not the card doing the
            // countering).
            const QString what = state.lateTargetedTargetCard ? nameOf(state.lateTargetedTargetCard)
                                                              : state.lateTargetedTargetPlayer->getPlayerName();
            askText = unless.switched
                          ? QStringLiteral("Pay %1 to have %2 countered (%3)?").arg(costText, what, nameOf(state.card))
                          : QStringLiteral("Pay %1, or %2 is countered (%3)?").arg(costText, what, nameOf(state.card));
        } else {
            askText = unless.switched
                          ? QStringLiteral("Pay %1 to get the effect of %2?").arg(costText, nameOf(state.card))
                          : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(costText, nameOf(state.card));
        }
        PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, payer->getPlayerId(), askText, QStringLiteral("pay"),
                                          QStringLiteral("decline"), QStringLiteral("Pay %1").arg(costText),
                                          QStringLiteral("Don't pay"));
        spec.hidesAmounts = hiddenPrice; // a card still in hand prices it: only the payer reads the cost
        if (askedBefore) {
            // A free X was asked above; keys hold the answer.
        } else if (owedUnpayable) {
            keys = QStringList{QStringLiteral("decline")}; // the priced card has no cost: nothing to pay or ask
        } else if (owedFree || (unless.hasPart && !unless.hasMana && unless.paymentLinks().isEmpty() &&
                                !unlessPricesOwnMana(unless))) {
            keys = QStringList{QStringLiteral("pay")}; // nothing is owed: no question, the payer has paid
            owedFree = true;
        } else if (!unlessPartPayable(unless, state.library, payer, state.caster, state.sourcePermanent,
                                      state.offerEvent, plannedEnergy,
                                      state.unlessGraveTaken.value(payer->getPlayerId())) ||
                   (unless.hasPart && unless.hasMana &&
                    unlessManaUnpayable(owedCost, payer,
                                        state.unlessPoolLeft.contains(payer->getPlayerId())
                                            ? state.unlessPoolLeft[payer->getPlayerId()]
                                            : CostPayer::poolOf(payer),
                                        unlessConv(payer, state.library), state.library))) {
            state.recordTriggeredSourceGap(unless, payer);
            keys = QStringList{QStringLiteral("decline")}; // They can't pay; nothing asked
        } else if (unless.mandatory) {
            keys = QStringList{QStringLiteral("pay")}; // `Mandatory <part>` that can be paid is paid
        } else if (!state.ask(spec, keys)) {
            return true;
        }
        paid = keys.first() == QLatin1String("pay");
        if (paid && !owedFree) {
            if (!state.takeUnlessMana(spec, owedCost, costText, payer, question, !askedBefore || askedWithShortMana,
                                      keys, paid)) {
                return true;
            }
        }
        if (paid) {
            if (paid && waterbendTaps > 0) {
                // The permanents tapped to waterbend are picked and tapped through the Tap link, so
                // undo untaps them with the rest of the resolve.
                state.chain.append(rules::TapLink{
                    .defined = QStringLiteral("You"),
                    .cardChoices = QStringLiteral("Artifact.YouCtrl,Creature.YouCtrl"),
                    .anyNumber = true,
                    .choiceAmount = waterbendTaps,
                    .choiceExactly = true,
                    .choicePrompt = QStringLiteral("Tap %1 permanent(s) to waterbend").arg(waterbendTaps),
                }
                                       .toAbility());
            }
            paidBy = payer->getPlayerId();
            break;
        }
    }
    queueCumulativeUpkeepEvent(state, link, payers, paid, paidBy, upkeepAgeCounters);
    // Only a chain that names the sacrificed card remembers it. Any other reads `Remembered` as its own
    // cards (Living Lore's exiled card), and the sacrificed one is none of them.
    const bool remembersSacrificed = unless.switched && chainNamesSacrificed(link, state.expandFace->svars);
    if (paid && unless.hasPart && applyUnlessPayments(state, link, unless, depth, paidBy, remembersSacrificed)) {
        return true;
    }
    run = unless.switched ? paid : !paid;
    if (remembersSacrificed && unless.hasPart && unless.part.kind == QLatin1String("Sac")) {
        // Paid or declined, the sacrificed card is known afterwards (none when declined).
        state.optionalRememberCards = true;
    }
    if (!run) {
        state.choiceResolvedToNoOp = true;
        state.unlessRememberDamaged = state.unlessRememberDamaged ||
                                      rules::ExpandLinkSpec(link).rememberDamaged().trimmed() == QLatin1String("True");
        stopChain = unless.stopsChain;
    }
    // UnlessResolveSubs$ WhenPaid / WhenNotPaid: the SubAbility$ links follow only that answer.
    stopChain = stopChain || !unless.subsRunWhen(paid);
    return false;
}

bool expandGeneralLink(ExpansionState &state,
                       const rules::ScriptAbility &link,
                       const QStringList &linkCheck,
                       int depth,
                       bool unlessPerPass,
                       const ExpandHooks &hooks,
                       bool &stopChain,
                       bool &deferSubs)
{
    bool run = true;
    bool notAsked = false; // the "you may" was left out: the link must not happen
    bool lateOptional = false;
    if (resolveOptionalPrompt(state, link, linkCheck, run, notAsked, lateOptional)) {
        return true;
    }
    rules::ScriptAbility toRun = link;
    if (lateOptional) {
        toRun.params.append({QStringLiteral("OptionalLateDescription"), QStringLiteral("1")});
    }
    if (link.api == QLatin1String("CopySpellAbility") && isRememberedCardGate(link)) {
        // DEMONSTRATE: "if you do" the earlier optional copy. The copy is in the chain exactly when it was
        // accepted, so the gate is settled here: the link is left out when it was declined and runs ungated
        // otherwise.
        if (isPickGatedOnCopy(state, link)) {
            run = false;
        } else {
            toRun.params.removeIf([](const QPair<QString, QString> &pair) {
                return pair.first == QLatin1String("ConditionDefined") ||
                       pair.first == QLatin1String("ConditionPresent") ||
                       pair.first == QLatin1String("ConditionCompare");
            });
        }
    }
    rules::UnlessSpec unless = rules::UnlessSpec::parse(link, &state.expandedSvars);
    // UnlessPayer$ TargetedController is asked once the targets are read, further down.
    // CR 603.4: a trigger whose intervening-if is false on resolution does nothing, so nobody is asked to pay.
    std::optional<resolvesegment::LateLink::Why> toRunLate;
    const bool lateUnless = run && !state.conditionLapsed && linkCheck.isEmpty() && unless.isSupported() &&
                            (unless.payer != rules::UnlessSpec::Payer::Targeted || unless.readsEarlierMemory) &&
                            (unless.readsChosenNumber || unless.pricesEarlierCard || unless.readsEarlierMemory) &&
                            state.lateUnlessAllowed;
    if (lateUnless) {
        // What is owed reads the number an earlier ChooseNumber link picks, which the plan only knows
        // when it reaches this link. The link stays whole, recorded as late; the plan asks the payer then.
        toRunLate = unlessPerPass ? resolvesegment::LateLink::Why::UnlessPerPass
                                  : resolvesegment::LateLink::Why::UnlessReadsPick;
    } else if (run && !state.conditionLapsed && linkCheck.isEmpty() && unless.isSupported() &&
               (unless.payer != rules::UnlessSpec::Payer::Targeted || state.lateTargetedPayer)) {
        if (expandUnlessCost(state, link, unless, depth, hooks, toRun, run, stopChain)) {
            return true;
        }
    }
    if (run && linkCheck.isEmpty() && unless.isSupported() && unless.payer == rules::UnlessSpec::Payer::Targeted &&
        unless.resolveSubs != rules::UnlessSpec::SubsRun::Always) {
        deferSubs = true;
    }
    if (run) {
        // A left-out question behind another effect: that effect may be replaced by one that makes the
        // condition true. With nothing in front, the link keeps its own text (a Clone's GainThisAbility$ is
        // found by it).
        const bool mayTurnTrue =
            notAsked && std::any_of(state.chain.cbegin(), state.chain.cend(), [](const rules::ScriptAbility &earlier) {
                return !rules::linkfacts::Writes::isNeutral(earlier.api);
            });
        if (toRunLate) {
            resolvesegment::setLateLink(state.lateLinks, int(state.chain.size()), *toRunLate);
        }
        state.chain.append(mayTurnTrue ? guardedeffect::neverHappening(toRun) : toRun);
        // The links after this one read the SVar it stores its excess damage in.
        if (rules::ExpandLinkSpec(toRun).hasExcessSVar()) {
            state.producedSvars.insert(rules::ExpandLinkSpec(toRun).excessSVar().trimmed(), QStringLiteral("Number$0"));
        }
        if (rules::ExpandLinkSpec(toRun).hasValidTgts()) {
            state.expandedHasTarget = true;
        }
    }
    return false;
}

} // namespace

void expandLink(ExpansionState &state, const rules::ScriptAbility &rawLink, int depth)
{
    Server_Card *const card = state.card;
    // This link is a RepeatEach pass body the chain walk judged; the links behind it are not.
    const bool unlessPerPass = std::exchange(state.unlessPerPassNext, false);
    if (state.halted) {
        return;
    }
    if (depth > 16) {
        state.skippedWarnings.append(QStringLiteral("remaining chained effects (chain too deep)"));
        return;
    }
    if (!rawLink.isValid()) {
        state.halted = true;
        state.prompts->refusal = QStringLiteral("this spell's effect chain can't be read; resolve it by hand");
        return;
    }
    // Keep planning-guard-tracked sites directly inside expandLink().
    const auto queueRandomCharmNote = [&state](const QString &label) {
        Event_GameSay said;
        said.set_message(QStringLiteral("%1 chooses %2 at random.").arg(nameOf(state.card), label).toStdString());
        state.deferredNotes.append({[said, sayerId = state.caster->getPlayerId()](GameEventStorage &out) {
                                        out.enqueueGameEvent(said, sayerId);
                                    },
                                    /*keepOnFizzle=*/true});
    };
    const auto setUnlessXPaid = [card](int chosen) {
        // Restored by XPaidGuard / PlanStateGuard unless this plan commits.
        card->setXPaid(chosen);
    };
    const auto countPlannedEnergy = [&state](const EffectPlanContext &unlessContext, Server_Player *payer) {
        // Energy an earlier link of this chain gives (or takes from) the caster is already held when
        // PayEnergy is judged, though the counters are only put on once the chain has been planned.
        int plannedEnergy = state.plannedEnergyBase;
        if (payer == state.caster) {
            for (const rules::ScriptAbility &earlier : std::as_const(state.chain)) {
                if (earlier.api != QLatin1String("PutCounter") ||
                    rules::playerCounterName(rules::ExpandLinkSpec(earlier).counterType()) != QLatin1String("energy") ||
                    rules::ExpandLinkSpec(earlier).hasValidTgts() ||
                    rules::ExpandLinkSpec(earlier).defined().trimmed() != QLatin1String("You") ||
                    std::any_of(earlier.params.cbegin(), earlier.params.cend(),
                                [](const auto &pair) { return pair.first.startsWith(QLatin1String("Condition")); })) {
                    continue; // a gated link may not run: counting it could offer a payment the plan refuses
                }
                int amount = 0;
                if (!effectsupport::amountOf(earlier, QStringLiteral("CounterNum"), unlessContext, &amount,
                                             QStringLiteral("1"))) {
                    continue;
                }
                if (rules::ExpandLinkSpec(earlier).subtract().trimmed() == QLatin1String("True")) {
                    plannedEnergy -= amount;
                } else {
                    plannedEnergy += effectsupport::replacedPlayerCounterCount(
                        state.library, state.players, state.caster, QStringLiteral("energy"), amount, state.caster);
                }
            }
        }
        return plannedEnergy;
    };
    const ExpandHooks hooks{queueRandomCharmNote, setUnlessXPaid, countPlannedEnergy};
    // ChoosePlayer's ChooseSubAbility$ / CantChooseSubAbility$: the SVar to run right after the pick, before the
    // link's own SubAbility$.
    QString choosePlayerBranch;
    rules::ScriptAbility link;
    if (handlePreLinkGates(state, rawLink, depth, unlessPerPass, link)) {
        return;
    }
    bool stopChain = false; // A trigger's own cost was declined: the SubAbility links don't run either
    bool deferSubs = false; // UnlessResolveSubs$ decided once the targeted payer answers
    const QMap<QString, QString> linkSvars = svarsWithProduced(state);
    // An UnlessCost$ that reads a picked number is judged with the picker known when a ChooseNumber link
    // is already in the chain (the late link, expanded alone, has the pick behind it by definition).
    rules::LateUnless judgedLate = rules::LateUnless::No;
    if (rules::ExpandLinkSpec(link).hasUnlessCost() &&
        (!state.lateUnlessAllowed || rules::UnlessSpec::parse(link, &linkSvars).pricesEarlierCard ||
         rules::UnlessSpec::parse(link, &linkSvars).readsEarlierMemory ||
         std::any_of(state.chain.cbegin(), state.chain.cend(),
                     [](const rules::ScriptAbility &each) { return each.api == QLatin1String("ChooseNumber"); }))) {
        // The late step only runs a link the chain walk already judged (a RepeatEach pass body reads the SVar
        // its store writes in the same plan).
        judgedLate = unlessPerPass || !state.lateUnlessAllowed ? rules::LateUnless::LateStore : rules::LateUnless::Late;
    }
    const QStringList linkCheck = rules::checkAbilityLink(link, state.playerWasChosen, &linkSvars, state.triggerScope,
                                                          state.expandedHasTarget, judgedLate);
    if (!linkCheck.isEmpty()) {
        state.stoppedExpand = true;
        state.chain.append(link);
        followSubAbility(state, depth, link);
        return;
    }
    bool deferLoopGate = false;
    if (checkLoopOrChoiceGates(state, link, depth, deferLoopGate)) {
        return;
    }
    bool minigameSkip = false;
    if (link.api == QLatin1String("RepeatEach") && linkCheck.isEmpty()) {
        if (expandRepeatEach(state, link, depth, deferLoopGate)) {
            return;
        }
    } else if (link.api == QLatin1String("Repeat") && linkCheck.isEmpty()) {
        if (expandRepeat(state, link, depth)) {
            return;
        }
    } else if (link.api == QLatin1String("Branch") && linkCheck.isEmpty()) {
        if (expandBranchLink(state, link, linkSvars, depth)) {
            return;
        }
    } else if (link.api == QLatin1String("Charm") && linkCheck.isEmpty()) {
        if (expandCharm(state, link, depth, hooks.queueRandomCharmNote)) {
            return;
        }
    } else if (link.api == QLatin1String("GenericChoice") && linkCheck.isEmpty()) {
        if (expandGenericChoice(state, link, depth)) {
            return;
        }
    } else if ((link.api == QLatin1String("RollDice") || link.api == QLatin1String("FlipCoin")) &&
               linkCheck.isEmpty()) {
        if (expandRollDiceOrFlipCoin(state, link, depth)) {
            return;
        }
    } else if (tryExpandMinigameOrVote(state, link, linkCheck, depth, minigameSkip)) {
        if (minigameSkip) {
            return;
        }
    } else if (link.api == QLatin1String("ChoosePlayer") && linkCheck.isEmpty() && isPickGatedOnCopy(state, link)) {
        // DEMONSTRATE: the pick follows an optional copy that was declined, so nobody is chosen (CR 702.144a).
    } else if (link.api == QLatin1String("ChoosePlayer") && linkCheck.isEmpty()) {
        if (expandChoosePlayer(state, link, choosePlayerBranch)) {
            return;
        }
    } else if (expandGeneralLink(state, link, linkCheck, depth, unlessPerPass, hooks, stopChain, deferSubs)) {
        return;
    }
    if (!stopChain) {
        const int owner = int(state.chain.size()) - 1;
        const int firstSub = int(state.chain.size());
        if (!choosePlayerBranch.isEmpty() && !state.halted) {
            const rules::ScriptAbility branch =
                rules::ScriptAbility::parse(state.expandFace->svars.value(choosePlayerBranch));
            if (branch.isValid()) {
                expandLink(state, branch, depth + 1);
            } else {
                state.skippedWarnings.append(QStringLiteral("unparsed SubAbility %1").arg(choosePlayerBranch));
            }
        }
        followSubAbility(state, depth, link);
        if (deferSubs && state.chain.size() > firstSub) {
            state.unlessSubRanges.append({owner, firstSub, int(state.chain.size()) - firstSub});
        }
    }
}

ExpansionState resumeExpansion(const resolvesegment::SegmentContext &seg, PromptCursor &prompts, GameEventStorage &ges)
{
    ExpansionState state{seg.game, seg.caster, seg.library, seg.card};
    state.face = &seg.face;
    state.expandFace = &seg.face;
    state.sourcePermanent = seg.sourcePermanent;
    state.players = seg.players;
    state.spellAscends = seg.spellAscends;
    state.triggerScope.hasSpawner = seg.card->hasSpawnerEvent();
    state.triggerScope.keepsDirection =
        seg.card->isOfferedTrigger() && rules::offeredTriggerKeepsDirection(seg.face, seg.card->getOfferedTrigger());
    state.triggerScope.hasGift =
        !seg.card->isOfferedAbility() && !seg.card->isOfferedTrigger() && rules::hasGiftKeyword(seg.face);
    state.offerEvent = seg.card->isOfferedTrigger() ? &seg.card->getOfferedEvent() : nullptr;
    state.prompts = &prompts;
    state.ges = &ges;
    state.canAsk = seg.hasCursor;
    state.wardOffer = seg.wardOffer;
    state.delayedRemembers = seg.remembered.produced;
    state.delayedCards = seg.remembered.cards;
    state.delayedVoteCounts = seg.remembered.voteCounts;
    state.delayedVotedAll = seg.remembered.votedAll;
    state.delayedChosenNumber = seg.remembered.chosenNumber;
    state.conditionLapsed = seg.conditionLapsed;
    state.chosenPlayer = seg.chosenPlayer;
    state.playerWasChosen = seg.playerWasChosen;
    state.playerPickedHere = seg.playerPickedHere;
    state.expansionRemembered = seg.remembered;
    state.targetedController = seg.targetedController;
    state.targetedOwner = seg.targetedOwner;
    state.definedRefusal = seg.definedRefusal;
    state.charmModeChosen = seg.charmModeChosen;
    state.splicedSvars = seg.splicedSvars;
    state.expandedSvars = seg.face.svars;
    for (auto it = seg.splicedSvars.cbegin(); it != seg.splicedSvars.cend(); ++it) {
        if (!state.expandedSvars.contains(it.key())) {
            state.expandedSvars.insert(it.key(), it.value());
        }
    }
    return state;
}

ExpansionState resumeLate(const resolvesegment::SegmentContext &seg,
                          PromptCursor &prompts,
                          GameEventStorage &ges,
                          const RememberedCards &remembered,
                          int plannedEnergyBase)
{
    ExpansionState state = resumeExpansion(seg, prompts, ges);
    copyLateCounters(seg, state);
    state.expansionRemembered = remembered;
    state.plannedEnergyBase = plannedEnergyBase;
    return state;
}

} // namespace linkexpand
