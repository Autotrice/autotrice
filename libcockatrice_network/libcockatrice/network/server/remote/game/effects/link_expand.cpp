#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_repeat.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_token_planner.h"
#include "../effect_support_utils.h"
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
    // or decline. #2351: the re-ask has its own answer keys, and every resolve re-plans from the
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

/// t8-995b (CR 608.2c): @p link is a plain Choices$ vote and an earlier link of @p chain may ask its question when the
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

void expandLink(ExpansionState &state, const rules::ScriptAbility &rawLink, int depth)
{
    Server_Game *const game = state.game;
    Server_Player *const caster = state.caster;
    const rules::CardScriptLibrary &library = state.library;
    Server_Card *const card = state.card;
    const rules::CardFace &face = *state.face;
    PromptCursor &prompts = *state.prompts;
    GameEventStorage &ges = *state.ges;
    // t8-796c: this link is a RepeatEach pass body the chain walk judged; the links behind it are not.
    const bool unlessPerPass = std::exchange(state.unlessPerPassNext, false);
    Server_Card *&sourcePermanent = state.sourcePermanent;
    const QList<Server_Player *> &players = state.players;
    bool &spellAscends = state.spellAscends;
    rules::TriggerScope &triggerScope = state.triggerScope;
    const TriggerEventRecord *const &offerEvent = state.offerEvent;
    bool &wardOffer = state.wardOffer;
    bool &delayedRemembers = state.delayedRemembers;
    QList<Server_Card *> &delayedCards = state.delayedCards;
    QHash<const Server_Card *, int> &delayedVoteCounts = state.delayedVoteCounts;
    bool &delayedVotedAll = state.delayedVotedAll;
    std::optional<int> &delayedChosenNumber = state.delayedChosenNumber;
    QHash<int, int> &playerVoteCounts = state.playerVoteCounts;
    bool &playerVoted = state.playerVoted;
    bool &conditionLapsed = state.conditionLapsed;
    Server_Player *&chosenPlayer = state.chosenPlayer;
    bool &playerWasChosen = state.playerWasChosen;
    bool &playerPickedHere = state.playerPickedHere;
    RememberedCards &expansionRemembered = state.expansionRemembered;
    QString &definedRefusal = state.definedRefusal;
    QList<rules::ScriptAbility> &chain = state.chain;
    QList<std::tuple<int, int, int>> &unlessSubRanges = state.unlessSubRanges;
    QStringList &skippedWarnings = state.skippedWarnings;
    bool &halted = state.halted;
    bool &stoppedExpand = state.stoppedExpand;
    bool &retireOfferedEffect = state.retireOfferedEffect;
    bool &expandedHasTarget = state.expandedHasTarget;
    bool &choiceResolvedToNoOp = state.choiceResolvedToNoOp;
    // DEMONSTRATE: a link gated on "a card is remembered" (the copy the optional link before it makes).
    const auto rememberedCardGate = [](const rules::ScriptAbility &gated) {
        return rules::ExpandLinkSpec(gated).conditionDefined().trimmed() == QLatin1String("Remembered") &&
               rules::ExpandLinkSpec(gated).conditionPresent().trimmed() == QLatin1String("Card");
    };
    // True when that gate can no longer be met: a "may" was declined and no remembering copy link is left in the chain.
    const auto pickGatedOnCopy = [&](const rules::ScriptAbility &gated) {
        return rememberedCardGate(gated) && choiceResolvedToNoOp &&
               !std::any_of(state.chain.cbegin(), state.chain.cend(), [](const rules::ScriptAbility &earlier) {
                   return earlier.api == QLatin1String("CopySpellAbility") &&
                          rules::ExpandLinkSpec(earlier).rememberCopies().trimmed() == QLatin1String("True");
               });
    };
    int &noOpPlayerTargets = state.noOpPlayerTargets;
    bool &optionalRememberCards = state.optionalRememberCards;
    bool &optionalRememberAmount = state.optionalRememberAmount;
    bool &unlessRememberDamaged = state.unlessRememberDamaged;
    int &rollsPlanned = state.rollsPlanned;
    QHash<const Server_Card *, QPair<int, int>> &plannedBasePt = state.plannedBasePt;
    QHash<const Server_Card *, QPair<int, int>> &plannedAdjust = state.plannedAdjust;
    QHash<int, int> &plannedLifePaid = state.plannedLifePaid;
    int &offersPlanned = state.offersPlanned;
    int &randomCharmsPlanned = state.randomCharmsPlanned;
    QMap<QString, QString> &expandedSvars = state.expandedSvars;
    QMap<QString, QString> &producedSvars = state.producedSvars;
    QMap<QString, QString> &splicedSvars = state.splicedSvars;
    const rules::CardFace *&expandFace = state.expandFace;
    bool &charmModeChosen = state.charmModeChosen;
    QHash<int, resolvesegment::BranchTag> &branchTags = state.branchTags;
    QHash<int, std::pair<int, int>> &repeatPass = state.repeatPass;
    QHash<int, QList<Server_Card *>> &repeatPassCards = state.repeatPassCards;
    QSet<int> &repeatPassImprinted = state.repeatPassImprinted;
    QHash<int, rules::ScriptAbility> &repeatLoopGates = state.repeatLoopGates;
    QSet<int> &repeatPassClear = state.repeatPassClear;
    QHash<int, QList<Server_Player *>> &repeatPassPlayers = state.repeatPassPlayers;
    int &repeatGroups = state.repeatGroups;
    QList<std::shared_ptr<guardedeffect::BranchGate>> &branchGates = state.branchGates;
    QMap<int, rules::ManaPool> &unlessPoolLeft = state.unlessPoolLeft;
    QMap<int, int> &unlessGraveTaken = state.unlessGraveTaken;
    int &unlessQuestions = state.unlessQuestions;
    TempChooser &tempChooser = state.tempChooser;
    const auto ask = [&state](const PromptSpec &spec, QStringList &keys) { return state.ask(spec, keys); };
    const auto definedPlayers = [&state](const QString &defined) { return state.definedPlayers(defined); };
    const auto takeUnlessMana = [&state](const PromptSpec &spec, const rules::Cost &owedCost, const QString &costText,
                                         Server_Player *payer, int question, bool mayAskAgain, QStringList &keys,
                                         bool &paid) {
        return state.takeUnlessMana(spec, owedCost, costText, payer, question, mayAskAgain, keys, paid);
    };
    const auto recordTriggeredSourceGap = [&state](const rules::UnlessSpec &unless, const Server_Player *payer) {
        state.recordTriggeredSourceGap(unless, payer);
    };
    const auto svarsWithProduced = [&]() {
        QMap<QString, QString> all = face.svars;
        for (auto it = producedSvars.cbegin(); it != producedSvars.cend(); ++it) {
            all.insert(it.key(), it.value());
        }
        for (auto it = splicedSvars.cbegin(); it != splicedSvars.cend(); ++it) {
            if (!all.contains(it.key())) {
                all.insert(it.key(), it.value());
            }
        }
        return all;
    };
    const auto tagPass = [&](int from, int to, int group, int pass) {
        for (int i = from; i < to; ++i) {
            repeatPass.insert(i, {group, pass});
        }
    };
    // A player stat a RepeatEach iteration (or an EachVote$ vote) reads for player @p p: a count of their cards (read
    // with them as the targeted player), their life total or a zone's size. @p countSvars is the plan's rewritten
    // SVar map: a count's named operand then reads the per-iteration form the support check judged, not chain state.
    const auto repeatPlayerStat = [&](Server_Player *p, const QString &name,
                                      const QMap<QString, QString> *countSvars = nullptr) {
        if (name.contains(QLatin1Char('$'))) {
            // REPEAT-COUNTS: a count of this player's cards, read with them as the targeted player.
            EffectPlanContext countContext;
            countContext.game = game;
            countContext.caster = caster;
            countContext.library = &library;
            countContext.spell = card;
            countContext.svars = countSvars && !countSvars->isEmpty() ? countSvars : &face.svars;
            countContext.resolveCardOwners = true; // the rewritten selector may read who owns the pass player's cards
            countContext.sourcePermanent = sourcePermanent;
            countContext.players = players;
            countContext.plannedAscend = spellAscends;
            countContext.targetPlayer = p;
            rules::ScriptAbility counted;
            counted.params.append({QStringLiteral("Amount"), name});
            int value = 0;
            if (!effectsupport::amountOf(counted, QStringLiteral("Amount"), countContext, &value)) {
                halted = true;
                prompts.refusal = QStringLiteral("can't count the cards of %1 this effect asks about; "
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
    };
    // CARD-VOTE: the cards one voter may vote for, judged as the effect's controller sees them ("you" is the
    // controller, not the voter, CR 701.38): the battlefield, or the zone `Zone$` names (a graveyard). A card the
    // selector can't judge refuses the vote rather than leaving it out.
    const auto votePool = [&](Server_Player *, const rules::ScriptAbility &link, QList<Server_Card *> &pool,
                              QString &why) {
        const rules::ExpandLinkSpec linkSpec{link};
        const rules::ValidSelector selector = rules::ValidSelector::parseWithSVars(linkSpec.voteCard(), &expandedSvars);
        if (!selector.isSupported()) {
            why = QStringLiteral("this vote's cards can't be read; resolve it by hand");
            return false;
        }
        const QString zoneWord = linkSpec.zone().trimmed();
        const QString zoneName = zoneWord.isEmpty()
                                     ? QString::fromLatin1(ZoneNames::TABLE)
                                     : rules::forgeZoneToServerZoneIn(zoneWord, {"Battlefield", "Graveyard"});
        if (zoneName.isEmpty()) {
            why = QStringLiteral("this vote reads cards from a zone the server does not read; resolve it by hand");
            return false;
        }
        const bool battlefield = zoneName == QLatin1String(ZoneNames::TABLE);
        for (Server_Player *player : std::as_const(players)) {
            Server_CardZone *zone = player->getZones().value(zoneName);
            const bool yours = player == caster;
            for (Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(each)) {
                    continue; // CR 702.26b: a phased-out permanent is treated as though it doesn't exist
                }
                rules::CardFacts facts = serverrules::factsOf(library, each, battlefield && yours,
                                                              each == sourcePermanent, false, sourcePermanent);
                if (!battlefield) {
                    facts.ownerKnown = true; // a graveyard (like a hand or exile) belongs to its owner
                    facts.ownerId = player->getPlayerId();
                    facts.youOwn = yours;
                }
                const rules::Match match = selector.matches(facts);
                if (match == rules::Match::Unknown) {
                    why =
                        QStringLiteral("can't tell whether %1 may be voted for; resolve it by hand").arg(nameOf(each));
                    return false;
                }
                if (match == rules::Match::Yes) {
                    pool.append(each);
                }
            }
        }
        return true;
    };
    // REVEAL-THEN-CHOICE: whether @p choice is a GenericChoice that follows a PeekAndReveal of this chain and can be
    // asked after it ran: every picked branch is a straight run of untargeted, plain links.
    const auto choiceWaitsForReveal = [&](const rules::ScriptAbility &choice) {
        if (tempChooser.active || !std::any_of(chain.cbegin(), chain.cend(), [](const rules::ScriptAbility &earlier) {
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
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(expandFace->svars.value(key));
                if (depthLeft == 0 || !branch.isValid() || rules::ExpandLinkSpec(branch).hasValidTgts() ||
                    !rules::plainBeforePause(branch.api) ||
                    !rules::checkAbilityLink(branch, playerWasChosen, &expandedSvars, triggerScope, expandedHasTarget)
                         .isEmpty()) {
                    return false;
                }
                key = rules::ExpandLinkSpec(branch).subAbility().trimmed();
            }
        }
        return true;
    };
    // t8-990: a mode that is a RepeatEach starts with an empty remembered set when no sibling mode of @c link
    // remembers or imprints anything (the support check judges the same).
    const auto charmModeLink = [&](const QString &key) {
        rules::ScriptAbility parsed = rules::ScriptAbility::parse(expandFace->svars.value(key));
        if (rawLink.api == QLatin1String("Charm") && parsed.api == QLatin1String("RepeatEach")) {
            bool siblingRemembers = false;
            for (const QString &other : rules::splitTrimmed(rules::ExpandLinkSpec(rawLink).choices(), ',')) {
                siblingRemembers = siblingRemembers ||
                                   (other != key.trimmed() && rules::chainProducesRemembered(other, expandFace->svars));
            }
            if (!siblingRemembers) {
                parsed.params.append({QString::fromLatin1(rules::kCharmModeFirst), QStringLiteral("True")});
            }
        }
        return parsed;
    };
    if (halted) {
        return;
    }
    if (depth > 16) {
        skippedWarnings.append(QStringLiteral("remaining chained effects (chain too deep)"));
        return;
    }
    if (!rawLink.isValid()) {
        halted = true;
        prompts.refusal = QStringLiteral("this spell's effect chain can't be read; resolve it by hand");
        return;
    }
    std::function<void(const rules::ScriptAbility &)> followSubAbility = [&](const rules::ScriptAbility &fromLink) {
        // A RepeatEach whose SubAbility$ is its own RepeatSubAbility$ ran it in the passes; nothing follows the loop.
        const QString sub =
            rules::trailingSubAbilityIsLoopBody(fromLink) ? QString() : rules::ExpandLinkSpec(fromLink).subAbility();
        if (!sub.isEmpty() && !halted && !state.noFollowSubs) {
            // SPLICE: a link of a spliced card reads that card's SVars too.
            const QString subText =
                expandFace->svars.contains(sub) ? expandFace->svars.value(sub) : splicedSvars.value(sub);
            if (subText.isEmpty()) {
                skippedWarnings.append(QStringLiteral("missing SubAbility %1").arg(sub));
                return;
            }
            rules::ScriptAbility next = rules::ScriptAbility::parse(subText);
            if (!next.isValid()) {
                skippedWarnings.append(QStringLiteral("unparsed SubAbility %1").arg(sub));
                return;
            }
            if (tempChooser.active) {
                next = rules::bindTempRememberedChooser(next, tempChooser.playerId, tempChooser.bare);
            }
            // t8-989: a link after a player loop whose passes cleared the memory that reads only the remembered
            // players names nobody (Incendiary Command's trailing Draw), so it is left out of the plan; what follows
            // it still runs.
            if (rules::playerLoopClearsRemembered(fromLink, expandFace->svars) &&
                rules::readsOnlyRememberedPlayers(next, expandFace->svars)) {
                followSubAbility(next);
                return;
            }
            expandLink(state, next, depth + 1);
        }
    };
    // ChoosePlayer's ChooseSubAbility$ / CantChooseSubAbility$: the SVar to run right after the pick, before the
    // link's own SubAbility$.
    QString choosePlayerBranch;
    if (stoppedExpand) {
        chain.append(rawLink);
        followSubAbility(rawLink);
        return;
    }
    // GIFT: `ConditionPresent$ Card.Self+PromisedGift` runs (EQ1) or skips (EQ0) the link by the recorded promise.
    if (const rules::GiftGate giftGate = rules::giftGateOf(rawLink); giftGate != rules::GiftGate::None) {
        const bool promised = card->getGiftPromisedTo() >= 0;
        if (giftGate == rules::GiftGate::Unreadable || card->getGiftPromisedTo() == -2) {
            halted = true;
            prompts.refusal =
                QStringLiteral("whether the gift was promised isn't known (gift:unknown); resolve it by hand");
            return;
        }
        if (promised != (giftGate == rules::GiftGate::IfPromised)) {
            followSubAbility(rawLink);
            return;
        }
        state.unlessPerPassNext = unlessPerPass;
        expandLink(state, rules::withoutGiftGate(rawLink), depth);
        return;
    }
    // STATIC-OPTIONAL-COST: `Condition$ OptionalCost | ConditionOptionalPaid$ True|False` runs the link by the
    // answer the caster gave as the spell resolved; an unanswered one is manual.
    if (const rules::OptionalPaidGate paidGate = rules::optionalPaidGateOf(rawLink);
        paidGate != rules::OptionalPaidGate::None) {
        // A trigger's token stands for its source card (the answer was given when that card was cast).
        const Server_Card *paidSource =
            card->isOfferedTrigger() && card->getOfferedTriggerSource() ? card->getOfferedTriggerSource() : card;
        if (paidGate == rules::OptionalPaidGate::Unreadable || paidSource->getOptionalCostPaid() < 0) {
            halted = true;
            prompts.refusal = QStringLiteral("whether this spell's additional cost was paid isn't known "
                                             "(optionalcost:unknown); resolve it by hand");
            return;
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
                chain.append(carrier.toAbility());
                expandedHasTarget = true;
            }
            followSubAbility(rawLink);
            return;
        }
        state.unlessPerPassNext = unlessPerPass;
        expandLink(state, rules::withoutOptionalPaidGate(rawLink), depth);
        return;
    }
    // ALT-S3: `Condition$ Kicked` runs the link only when the server recorded a kick; an unknown count is manual.
    const bool kickedGate = rules::hasKickedCondition(rawLink);
    const rules::ScriptAbility link = kickedGate || rules::hasEvokedCondition(rawLink) ||
                                              rules::hasSurgedCondition(rawLink) || rules::hasBlitzedCondition(rawLink)
                                          ? rules::withoutKickedCondition(rawLink)
                                          : rawLink;
    if (kickedGate) {
        if (card->getTimesKicked() < 0) {
            halted = true;
            prompts.refusal =
                QStringLiteral("whether this spell was kicked isn't known (kicked:unknown); resolve it by hand");
            return;
        }
        if (card->getTimesKicked() == 0) {
            followSubAbility(rawLink);
            return;
        }
    }
    // KW-EVOKE: `Condition$ Evoked` runs the link only when the permanent was cast for its evoke cost. A trigger's
    // token stands for its source card.
    if (rules::hasEvokedCondition(rawLink)) {
        const Server_Card *evokeSource =
            card->isOfferedTrigger() && card->getOfferedTriggerSource() ? card->getOfferedTriggerSource() : card;
        if (evokeSource->castAs().mode != CastMode::Evoke) {
            followSubAbility(rawLink);
            return;
        }
    }
    // KW-SURGE: `Condition$ Surge` runs the link only when the spell was cast for its surge cost.
    if (rules::hasSurgedCondition(rawLink)) {
        const Server_Card *surgeSource =
            card->isOfferedTrigger() && card->getOfferedTriggerSource() ? card->getOfferedTriggerSource() : card;
        if (surgeSource->castAs().mode != CastMode::Surge) {
            followSubAbility(rawLink);
            return;
        }
    }
    // KW-BLITZ: `Condition$ Blitzed` runs the link only when the card was cast for its blitz cost.
    if (rules::hasBlitzedCondition(rawLink)) {
        const Server_Card *blitzSource =
            card->isOfferedTrigger() && card->getOfferedTriggerSource() ? card->getOfferedTriggerSource() : card;
        if (blitzSource->castAs().mode != CastMode::Blitz) {
            followSubAbility(rawLink);
            return;
        }
    }
    // P3b: an Effect's static trigger that exiles the Effect itself retires it instead of moving a card; the
    // retirement is planned as a step after the chain.
    if (card->isOfferedTrigger() && rules::isEffectTriggerOffer(card->getOfferedTrigger()) &&
        rules::effectExileLink(link)) {
        retireOfferedEffect = true;
        followSubAbility(link);
        return;
    }
    QStringList keys;
    bool stopChain = false; // G9a: a trigger's own cost was declined: the SubAbility links don't run either
    bool deferSubs = false; // S3a2: UnlessResolveSubs$ decided once the targeted payer answers
    const QMap<QString, QString> linkSvars = svarsWithProduced();
    // t8-796a: an UnlessCost$ that reads a picked number is judged with the picker known when a ChooseNumber link
    // is already in the chain (the late link, expanded alone, has the pick behind it by definition).
    rules::LateUnless judgedLate = rules::LateUnless::No;
    if (rules::ExpandLinkSpec(link).hasUnlessCost() &&
        (!state.lateUnlessAllowed || rules::UnlessSpec::parse(link, &linkSvars).pricesEarlierCard ||
         rules::UnlessSpec::parse(link, &linkSvars).readsEarlierMemory ||
         std::any_of(chain.cbegin(), chain.cend(),
                     [](const rules::ScriptAbility &each) { return each.api == QLatin1String("ChooseNumber"); }))) {
        // t8-796c: the late step only runs a link the chain walk already judged (a RepeatEach pass body reads the SVar
        // its store writes in the same plan).
        judgedLate = unlessPerPass || !state.lateUnlessAllowed ? rules::LateUnless::LateStore : rules::LateUnless::Late;
    }
    const QStringList linkCheck =
        rules::checkAbilityLink(link, playerWasChosen, &linkSvars, triggerScope, expandedHasTarget, judgedLate);
    if (!linkCheck.isEmpty()) {
        stoppedExpand = true;
        chain.append(link);
        followSubAbility(link);
        return;
    }
    // #4241: a Repeat gated on the number an earlier ChooseNumber link picks (Squee's Revenge): the number is only
    // known when the plan reaches the Repeat, so it stays whole in the chain, recorded as late, and is expanded then.
    // The gate, the loop count (MaxRepeat$) or the loop check (RepeatCheckSVar$) may be the one
    // reading the pick.
    const auto repeatReadsPick = [&]() {
        const QStringList keys{rules::GuardedEffectLinkSpec(link).conditionCheckSVar(),
                               rules::RepeatLinkSpec(link).repeatCheckSVar(), rules::RepeatLinkSpec(link).maxRepeat()};
        return std::any_of(keys.cbegin(), keys.cend(), [&](const QString &key) {
            return !key.trimmed().isEmpty() &&
                   expandedSvars.value(key.trimmed()).contains(QLatin1String("Count$ChosenNumber"));
        });
    };
    if (link.api == QLatin1String("Repeat") && state.lateUnlessAllowed && repeatReadsPick() &&
        std::any_of(chain.cbegin(), chain.cend(),
                    [](const rules::ScriptAbility &each) { return each.api == QLatin1String("ChooseNumber"); })) {
        resolvesegment::setLateLink(state.lateLinks, int(chain.size()),
                                    resolvesegment::LateLink::Why::RepeatGateReadsPick);
        chain.append(link);
        followSubAbility(link);
        return;
    }
    // H4a: a RepeatEach or GenericChoice splices other links in (and a GenericChoice asks first), so its own
    // ConditionCheckSVar$ is measured here, before either happens; a condition that fails runs nothing of it.
    if ((link.api == QLatin1String("RepeatEach") || link.api == QLatin1String("GenericChoice") ||
         link.api == QLatin1String("Repeat") || link.api == QLatin1String("TwoPiles")) &&
        rules::ExpandLinkSpec(link).hasConditionCheckSVar()) {
        EffectPlanContext gateContext;
        gateContext.game = game;
        gateContext.caster = caster;
        gateContext.library = &library;
        gateContext.spell = card;
        gateContext.svars = &expandedSvars;
        gateContext.sourcePermanent = sourcePermanent;
        gateContext.players = players;
        gateContext.plannedAscend = spellAscends;
        if (state.lateRepeatGate) {
            gateContext.remembered = &expansionRemembered; // the number an earlier ChooseNumber picked
        }
        int left = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("ConditionCheckSVar"), gateContext, &left)) {
            halted = true;
            prompts.refusal = QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            return;
        }
        const std::optional<bool> holds = guardedeffect::svarGateResult(link, left, gateContext);
        if (!holds) {
            halted = true;
            prompts.refusal = QStringLiteral("this effect's condition can't be counted; resolve it by hand");
            return;
        }
        if (!*holds) {
            // The failed link does nothing, but the spell still counts as automated; its SubAbility$ goes on.
            rules::NothingLink nothing;
            if (rules::ExpandLinkSpec(link).hasSubAbility()) {
                nothing.subAbility = rules::ExpandLinkSpec(link).subAbility();
            }
            expandLink(state, nothing.toAbility(), depth + 1);
            return;
        }
    }
    bool deferLoopGate = false;
    // A loop's ConditionPresent$ / ConditionDefined$ gate is measured here too: the passes don't carry it (#3316).
    if (link.api == QLatin1String("RepeatEach") && rules::LinkGate::parse(link).present) {
        EffectPlanContext gateContext;
        gateContext.game = game;
        gateContext.caster = caster;
        gateContext.library = &library;
        gateContext.spell = card;
        gateContext.svars = &expandedSvars;
        gateContext.sourcePermanent = sourcePermanent;
        gateContext.players = players;
        gateContext.plannedAscend = spellAscends;
        if (card->isOfferedTrigger()) {
            gateContext.triggeredCard = card->getOfferedEventCard();
            gateContext.triggeredSpell = card->getOfferedEventSpell();
        }
        QList<rules::ScriptAbility> gates = chain;
        gates.append(link);
        // A gate on the remembered list an earlier link of this chain fills can't be measured while planning: the
        // list isn't filled yet. It is measured when the loop is reached.
        const rules::RepeatEachPlan gatedPlan = rules::RepeatEachPlan::parse(link, expandFace->svars);
        deferLoopGate =
            !gatedPlan.deferred && gatedPlan.over != rules::RepeatEachPlan::Over::Types &&
            rules::ExpandLinkSpec(link).conditionDefined().trimmed().startsWith(QLatin1String("Remembered")) &&
            std::any_of(chain.cbegin(), chain.cend(), [](const rules::ScriptAbility &earlier) {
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
            return;
        }
        if (!gate.isEmpty()) {
            halted = true;
            prompts.refusal = gate;
            return;
        }
    }
    if (link.api == QLatin1String("RepeatEach") && linkCheck.isEmpty()) {
        // REPEAT-EACH: the sub-ability chain once for each player, the player standing in for Player.IsRemembered.
        const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(link, expandFace->svars);
        if (rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True") &&
            plan.over != rules::RepeatEachPlan::Over::Types) {
            // M374: the caster's one "may" before the passes. The passes are spliced here, ahead of the generic
            // Optional$ prompt, so ask it now; a declined loop runs no pass and only its SubAbility$ goes on.
            const QString optionalText = rules::ExpandLinkSpec(link).optionPrompt().trimmed();
            PromptSpec optionalSpec =
                confirmPrompt(-1, optionalText.isEmpty() ? QStringLiteral("Do you want to do this?") : optionalText);
            QStringList optionalKeys;
            if (!ask(optionalSpec, optionalKeys)) {
                return;
            }
            if (optionalKeys.value(0) != QLatin1String("yes")) {
                choiceResolvedToNoOp = true;
                followSubAbility(link);
                return;
            }
        }
        if (plan.deferred) {
            // REPEAT-TARGETED: the cards are the earlier link's targets, read after this expansion; the link stays
            // in the chain as a marker and is spliced once the arrows are read (spliceDeferredRepeats below).
            chain.append(link);
            followSubAbility(link);
            return;
        }
        if (plan.over == rules::RepeatEachPlan::Over::Types) {
            // REPEAT-TYPES: one pass per distinct card type of the pool, the type framed as ChosenType. The
            // resolver has no pass list for types yet; refuse instead of running the chain over every card of
            // the zone.
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                   QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.types"),
                                   QStringLiteral("resolve"));
            halted = true;
            prompts.refusal = QStringLiteral("this repeats an effect for each card type, which the server "
                                             "can't plan yet; resolve it by hand");
            return;
        }
        if (plan.over != rules::RepeatEachPlan::Over::Players) {
            // REPEAT-CARDS: the chain once for each card, its controller standing in for RememberedController.
            QList<std::pair<Server_Card *, Server_Player *>> eachCard;
            if (plan.over == rules::RepeatEachPlan::Over::DefinedCards) {
                Server_Card *selfCard = sourcePermanent ? sourcePermanent : card;
                Server_Player *owner =
                    selfCard->getZone() ? dynamic_cast<Server_Player *>(selfCard->getZone()->getPlayer()) : nullptr;
                if (!owner) {
                    halted = true;
                    prompts.refusal =
                        QStringLiteral("%1 has no controller to repeat for; resolve it by hand").arg(nameOf(selfCard));
                    return;
                }
                eachCard.append({selfCard, owner});
            } else {
                // COMBAT-REFS: the pool may name combat words (`Creature.attacking Player`,
                // `Creature.attackingYouOrYourPW`): parse them as a board that fills them does, fill each card's
                // combat facts below, and refuse rather than skip an Unknown answer.
                const rules::ValidSelector selector =
                    rules::ValidSelector::parse(plan.cardsValid, {.allowCombatRefs = true});
                for (Server_Player *p : players) {
                    // ZONE-MOVE-OPTIONS: Zone$ may name several zones (Scythe Specter's discarded card is
                    // looked for in every zone): scan each of them, in the script's order.
                    for (const QString &zoneName : plan.zones) {
                        const Server_CardZone *zone = p->getZones().value(zoneName);
                        for (Server_Card *each : zone ? zone->getCards() : QList<Server_Card *>()) {
                            if (!serverrules::exists(each)) {
                                continue; // PHASING
                            }
                            rules::CardFacts facts =
                                factsOf(library, each, p == caster, sourcePermanent && each == sourcePermanent);
                            if (caster->getGame()) {
                                serverrules::fillCombatRelations(facts, each, sourcePermanent, nullptr,
                                                                 caster->getGame()->getCombat(), caster);
                            }
                            const rules::Match m = selector.matches(facts);
                            if (m == rules::Match::Unknown) {
                                halted = true;
                                prompts.refusal = QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                                      .arg(nameOf(each), plan.cardsValid);
                                return;
                            }
                            if (m == rules::Match::Yes) {
                                eachCard.append({each, p});
                            }
                        }
                    }
                }
            }
            if (eachCard.size() * plan.chain.size() > effectsupport::kMaxRepeatLinks) {
                halted = true;
                prompts.refusal = QStringLiteral("this repeats too many effects to plan; resolve it by hand");
                return;
            }
            if (plan.damageFromCard) {
                // The damage is dealt by each iteration's card; its keywords are read live by the damage planner.
                // A card whose keywords can't be read stays manual.
                for (const auto &entry : eachCard) {
                    const rules::CardFacts facts = factsOf(library, entry.first, entry.second == caster, false);
                    if (!facts.keywordsKnown) {
                        halted = true;
                        prompts.refusal =
                            QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                                .arg(nameOf(entry.first));
                        return;
                    }
                }
            }
            // A token-fight pass body (`Token | RememberTokens$ True` then `Fight | Defined$ Imprinted & Remembered`,
            // as in Ezuri's Predation) can hit a refusal that does not depend on the order: check it before asking
            // the caster to order the cards, so a refused resolve asks nothing. The real plan runs the same checks
            // again with its exact state.
            const auto tokenFightPreflight = [&]() -> QString {
                const auto isImprintedRememberedFight = [](const rules::ScriptAbility &candidate) {
                    QStringList pieces = rules::splitTrimmed(rules::ExpandLinkSpec(candidate).defined(),
                                                             QStringLiteral(" & "), Qt::KeepEmptyParts);
                    pieces.sort();
                    return candidate.api == QLatin1String("Fight") &&
                           pieces == QStringList{QStringLiteral("Imprinted"), QStringLiteral("Remembered")};
                };
                const auto findTokenFight = [&](const QList<rules::ScriptAbility> &links,
                                                const rules::ScriptAbility **tokenLink,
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
                const QList<rules::ScriptAbility> firstLinks =
                    plan.instantiateCard(eachCard.first().second->getPlayerId());
                const rules::ScriptAbility *firstToken = nullptr;
                const rules::ScriptAbility *firstFight = nullptr;
                if (!findTokenFight(firstLinks, &firstToken, &firstFight)) {
                    return {};
                }
                EffectPlanContext tokenCtx;
                tokenCtx.game = game;
                tokenCtx.caster = caster;
                tokenCtx.library = &library;
                tokenCtx.spell = card;
                tokenCtx.svars = &expandedSvars;
                tokenCtx.sourcePermanent = sourcePermanent;
                tokenCtx.players = players;
                tokenCtx.plannedAscend = spellAscends;
                tokenCtx.remembered = &expansionRemembered;
                bool quietAsked = false;
                tokenCtx.ask = [&quietAsked](const PromptSpec &, QStringList &) {
                    quietAsked = true;
                    return false;
                };
                effectsupport::TokenPlan tokenPlan;
                if (const QString tokenReason =
                        effectsupport::planTokens(library, *firstToken, tokenPlan, &tokenCtx, true);
                    !tokenReason.isEmpty()) {
                    return tokenReason;
                }
                if (tokenPlan.chosenType || tokenPlan.chosenColor) {
                    return {};
                }
                QList<Server_Player *> tokenOwners;
                if (!definedresolver::resolvePlayers(tokenPlan.owner, tokenCtx, tokenOwners).isEmpty() ||
                    tokenOwners.isEmpty()) {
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
                        library, players, plannedOwner, perOwner, tokenCtx.ask, &asking, &movedTo, &copied);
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
                                library, made.first, tokenOwner == caster, perOwner.tapped, perOwner.pt);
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
                    if (const QString reason =
                            effecthandlers::tokenFightRefusal(checkCtx, *passFight, entry.first, entry.second,
                                                              tokenFactsList.last(), tokenCount, hasCounters);
                        !reason.isEmpty()) {
                        return reason;
                    }
                }
                return {};
            };
            if (plan.chooseOrder && eachCard.size() > 1) {
                if (const QString reason = tokenFightPreflight(); !reason.isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                           QStringLiteral("Fight"), reason, QStringLiteral("resolve"));
                    halted = true;
                    prompts.refusal = reason;
                    return;
                }
                PromptSpec spec;
                spec.kind = PromptSpec::OrderCards;
                spec.min = int(eachCard.size());
                spec.max = int(eachCard.size());
                spec.text =
                    QStringLiteral("Choose the order to repeat the effect for these cards (first happens first)");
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
                if (!ask(spec, order)) {
                    return;
                }
                QList<std::pair<Server_Card *, Server_Player *>> ordered;
                for (const QString &key : order) {
                    for (const auto &entry : eachCard) {
                        if (key ==
                            QStringLiteral("c%1_%2").arg(entry.second->getPlayerId()).arg(entry.first->getId())) {
                            ordered.append(entry);
                        }
                    }
                }
                if (ordered.size() != eachCard.size()) {
                    halted = true;
                    prompts.refusal = QStringLiteral("the order given doesn't cover every card; resolve it by hand");
                    return;
                }
                eachCard = ordered;
            }
            const int repeatGroup = repeatGroups++;
            if (deferLoopGate) {
                repeatLoopGates.insert(repeatGroup, link);
            }
            if (plan.clearRememberedBeforePasses) {
                // ClearRemembered$ on a loop that is not over the remembered set: the set is cleared once before
                // the first pass (the subjects are already taken above), so the chain's own Remember writes
                // accumulate across the passes.
                chain.append(rules::CleanupLink{.clearRemembered = true}.toAbility());
            }
            int pass = 0;
            for (const auto &entry : eachCard) {
                const int passFrom = int(chain.size());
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
                    cardFacts = factsOf(library, entry.first, entry.second == caster, false);
                    if ((wantsPower && !cardFacts.powerKnown) || (wantsCmc && !cardFacts.cmcKnown)) {
                        halted = true;
                        prompts.refusal = QStringLiteral("can't tell the power or mana value of %1; resolve it by hand")
                                              .arg(nameOf(entry.first));
                        return;
                    }
                }
                const auto cardStat = [&cardFacts](const QString &stat) {
                    return stat == QLatin1String("CardPower")       ? cardFacts.power
                           : stat == QLatin1String("CardToughness") ? cardFacts.toughness
                                                                    : cardFacts.cmc;
                };
                for (const rules::ScriptAbility &each_link :
                     plan.instantiateCard(entry.second->getPlayerId(), cardStat)) {
                    expandLink(state, each_link, depth + 1);
                    if (halted) {
                        return;
                    }
                }
                tagPass(passFrom, int(chain.size()), repeatGroup, pass++);
                repeatPassCards[repeatGroup].append(entry.first);
                if (plan.useImprinted) {
                    repeatPassImprinted.insert(repeatGroup);
                }
                if (plan.clearRemembered) {
                    repeatPassClear.insert(repeatGroup);
                }
            }
        } else {
            if (plan.amountFromVotes && !playerVoted) {
                // VOTE-PLAYER: no earlier vote over players kept the counts this loop reads.
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                       QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.votes-unknown"),
                                       QStringLiteral("resolve"));
                halted = true;
                prompts.refusal =
                    QStringLiteral("the votes this effect repeats for can't be worked out; resolve it by hand");
                return;
            }
            QList<Server_Player *> each;
            int defendingId = -1;
            if (plan.who == rules::RepeatEachPlan::Who::OpponentsExceptDefender) {
                // MYRIAD: every opponent but the one the attacker is attacking. The attack event carries that
                // player; a trigger copied with no event of its own has none, so it stays manual.
                defendingId = card && card->isOfferedTrigger() ? card->getOfferedEvent().defendingPlayer : -1;
                if (defendingId < 0) {
                    gaplog::noteResolveGap(
                        game, QStringLiteral("refused:resolve"), nameOf(card), {}, QStringLiteral("RepeatEach"),
                        QStringLiteral("repeat:RepeatEach.no-defending-player"), QStringLiteral("resolve"));
                    halted = true;
                    prompts.refusal =
                        QStringLiteral("the player this attacker is attacking isn't known; resolve it by hand");
                    return;
                }
            }
            if (plan.who == rules::RepeatEachPlan::Who::Spec) {
                // A player filter (lost life this turn, noted, hand size): the shared player reader names them.
                EffectPlanContext whoContext;
                whoContext.game = game;
                whoContext.caster = caster;
                whoContext.library = &library;
                whoContext.spell = card;
                whoContext.svars = &expandedSvars;
                whoContext.sourcePermanent = sourcePermanent;
                whoContext.players = players;
                QList<Server_Player *> named;
                const QString why =
                    definedresolver::resolvePlayers(rules::PlayerSpec::parse(plan.playersForm), whoContext, named);
                if (!why.isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                           QStringLiteral("RepeatEach"), QStringLiteral("repeat:RepeatEach.players"),
                                           QStringLiteral("resolve"));
                    halted = true;
                    prompts.refusal = why;
                    return;
                }
                // Turn order, as the other player loops.
                for (Server_Player *p : players) {
                    if (named.contains(p) && !p->getConceded()) {
                        each.append(p);
                    }
                }
            }
            for (Server_Player *p : players) {
                if (plan.who == rules::RepeatEachPlan::Who::Allies || plan.who == rules::RepeatEachPlan::Who::Spec) {
                    break; // Allies: no teams, so no pass; Spec: already named above
                }
                if (plan.who == rules::RepeatEachPlan::Who::You
                        ? p != caster
                        : plan.who != rules::RepeatEachPlan::Who::Players && p == caster) {
                    continue;
                }
                if (defendingId >= 0 && p->getPlayerId() == defendingId) {
                    continue;
                }
                each.append(p);
            }
            if (!plan.startingWith.isEmpty()) {
                each =
                    effectsupport::inTurnOrderFrom(game, each, caster, plan.startingWith == QLatin1String("Opponent"));
            }
            if (each.isEmpty()) {
                // No pass runs (a Myriad creature attacking the only opponent makes no copy): the loop resolves
                // to nothing, so the trigger is still automated rather than refused as having no effect.
                choiceResolvedToNoOp = true;
            }
            if (each.size() * plan.chain.size() > effectsupport::kMaxRepeatLinks) {
                halted = true;
                prompts.refusal = QStringLiteral("this repeats too many effects to plan; resolve it by hand");
                return;
            }
            // T8-513: an earlier link whose own condition already fails runs nothing, so it can't disturb this
            // count (Vona's Hunger: the one-creature sacrifice is gated EQ0 and the share loop EQ1 on the same
            // X). Measure each gated link as the resolve reads it and leave out the ones that don't run.
            QList<rules::ScriptAbility> disturbing;
            for (const rules::ScriptAbility &each : std::as_const(chain)) {
                if (rules::ExpandLinkSpec(each).hasConditionCheckSVar()) {
                    EffectPlanContext gateContext;
                    gateContext.game = game;
                    gateContext.caster = caster;
                    gateContext.library = &library;
                    gateContext.spell = card;
                    gateContext.svars = &expandedSvars;
                    gateContext.sourcePermanent = sourcePermanent;
                    gateContext.players = players;
                    gateContext.plannedAscend = spellAscends;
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
            // T8-816: countsDisturbedBy() lets a return of basic lands by when the count asks for another colour
            // or land type; one of the lands actually on the board may still be what it counts.
            bool landReturnTouchesCount = false;
            for (const rules::ScriptAbility &earlier : std::as_const(disturbing)) {
                if (rules::linkfacts::basicLandsMoved(earlier).isEmpty()) {
                    continue;
                }
                for (const rules::RepeatEachPlan::Amount &amount : plan.amounts) {
                    landReturnTouchesCount =
                        landReturnTouchesCount ||
                        (amount.count && basicLandMoveTouches(
                                             game, library, caster, earlier,
                                             amount.stat.section(QLatin1Char(' '), 1).section(QLatin1Char('/'), 0, 0)));
                }
            }
            if (landReturnTouchesCount || plan.countsDisturbedBy(disturbing)) {
                halted = true;
                prompts.refusal =
                    QStringLiteral("this counts cards an earlier part of the effect may change; resolve it by hand");
                return;
            }
            const int repeatGroup = repeatGroups++;
            if (deferLoopGate) {
                repeatLoopGates.insert(repeatGroup, link);
            }
            int pass = 0;
            for (Server_Player *p : each) {
                if (plan.optionalForEachPlayer) {
                    // REPEAT-OPTIONAL: each player of the loop may decline their pass. The pass player
                    // answers, and a declined pass is simply not planned (its counter stays as it was).
                    const QString text = rules::ExpandLinkSpec(link).repeatOptionalMessage().trimmed();
                    PromptSpec spec = confirmPrompt(
                        p->getPlayerId(),
                        text.isEmpty() ? QStringLiteral("Do you want this effect to happen for you?") : text);
                    QStringList keys;
                    if (!ask(spec, keys)) {
                        // Unanswered: the resolve pauses at the question and is planned again with the
                        // answer. ask() set halted; this expansion lambda returns void, so the loop stops
                        // and the halt check after it ends the expansion.
                        break;
                    }
                    if (keys.value(0) != QLatin1String("yes")) {
                        continue;
                    }
                }
                const int passFrom = int(chain.size());
                const auto stat = [&](const QString &name) { return repeatPlayerStat(p, name, &plan.countSvars); };
                for (rules::ScriptAbility each_link : plan.instantiate(p->getPlayerId(), stat)) {
                    if (plan.amountFromVotes) {
                        each_link = voteexpand::withVotes(each_link, playerVoteCounts.value(p->getPlayerId()));
                    }
                    if (rules::ExpandLinkSpec(each_link).hasUnlessCost() &&
                        rules::UnlessSpec::parse(each_link, &expandedSvars).readsChosenNumber) {
                        // t8-796c: the chain walk judged this pass body (its picker is the payer), so a late unless
                        // in it may sit on a store link too.
                        state.unlessPerPassNext = true;
                    }
                    expandLink(state, each_link, depth + 1);
                    if (halted) {
                        return;
                    }
                }
                tagPass(passFrom, int(chain.size()), repeatGroup, pass++);
                repeatPassPlayers[repeatGroup].append(p);
            }
            if (halted) {
                return;
            }
        }
    } else if (link.api == QLatin1String("Repeat") && linkCheck.isEmpty()) { // ALTER-REPEAT
        const qsizetype passStart = chain.size();
        bool lazy = false;
        EffectPlanContext repeatContext{game, caster, &library, card, &expandedSvars, sourcePermanent};
        repeatContext.plannedAscend = spellAscends;
        if (state.lateRepeatGate) {
            repeatContext.remembered = &expansionRemembered; // the number an earlier ChooseNumber picked
        }
        effectsupport::repeatPasses(
            link, repeatContext, players, &halted, &prompts.refusal,
            [&](const rules::ScriptAbility &pass) { expandLink(state, pass, depth + 1); }, &lazy);
        if (!halted && rules::ExpandLinkSpec(link).hasMaxRepeat()) {
            repeatContext.players = players;
            if (effectsupport::readCount(link, QStringLiteral("MaxRepeat"), repeatContext) == 0) {
                choiceResolvedToNoOp = true; // no pass runs, and no marker asks about a later one
                lazy = false;
            }
        }
        QList<rules::ScriptAbility> raw;
        if (lazy && !halted) {
            for (QString key = rules::ExpandLinkSpec(link).repeatSubAbility().trimmed(); !key.isEmpty();) {
                const rules::ScriptAbility one = rules::ScriptAbility::parse(expandedSvars.value(key));
                raw.append(one);
                key = rules::ExpandLinkSpec(one).subAbility().trimmed();
            }
        }
        // t8-818c: an Optional$ / UnlessCost$ link may sit inside a coin or die branch rather than on the SubAbility$
        // chain (Crooked Scales' lose-the-flip Destroy), so the branches are walked too.
        bool branchAsks = false;
        {
            QSet<QString> seen;
            QStringList todo;
            // t8-818e: every key that names another link: the coin, die, choice and fallback branches too.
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
                const rules::ScriptAbility one = rules::ScriptAbility::parse(expandedSvars.value(key));
                branchAsks = rules::ExpandLinkSpec(one).hasOptional() || rules::ExpandLinkSpec(one).hasUnlessCost();
                todo << branchKeys(one);
            }
        }
        // t8-818c: a pass whose only links were declined (Optional$ True) leaves nothing in the chain, but the marker
        // must still stand so the later passes are asked.
        const bool askingPass =
            branchAsks || std::any_of(raw.cbegin(), raw.cend(), [](const rules::ScriptAbility &one) {
                return rules::ExpandLinkSpec(one).hasOptional() || rules::ExpandLinkSpec(one).hasUnlessCost();
            });
        if (lazy && !halted && (chain.size() > passStart || askingPass)) {
            // RP1: later passes are spliced raw from the SVars, so the first must have expanded as written (no
            // pick, confirm, branch or gate rewrote it).
            const qsizetype lead = rules::ExpandLinkSpec(link).hasValidTgts() ? 1 : 0;
            bool same = chain.size() - passStart == lead + raw.size();
            for (qsizetype i = 0; same && i < raw.size(); ++i) {
                same = chain.at(passStart + lead + i).api == raw.at(i).api &&
                       chain.at(passStart + lead + i).params == raw.at(i).params;
            }
            // t8-818a: a pass with a coin, die or choice was rewritten by its expansion; the marker then expands
            // each later pass the same way instead of splicing the raw SVars. An optional loop does it once the
            // player has said yes (t8-818d), so the next coin is not flipped before the answer.
            bool late = false;
            const bool optionalLoop = rules::isOptionalRepeat(link);
            if (!same || (askingPass && !optionalLoop)) {
                // t8-818c: so does a pass with an Optional$ / UnlessCost$ link (its question is asked then), but not in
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
                                    [&expandedSvars, optionalLoop](const rules::ScriptAbility &one) {
                                        QSet<QString> seenBranches;
                                        return rules::linkOrBranchTargets(one, expandedSvars, seenBranches) ||
                                               (optionalLoop && (rules::ExpandLinkSpec(one).hasOptional() ||
                                                                 rules::ExpandLinkSpec(one).hasUnlessCost())) ||
                                               one.api == QLatin1String("Repeat") || one.api == QLatin1String("Clash");
                                    });
            }
            if (!same && !late) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {},
                                       QStringLiteral("Repeat"), QStringLiteral("repeat:until.spliced-pass"),
                                       QStringLiteral("resolve"));
                halted = true;
                prompts.refusal = QStringLiteral("this repeated effect can't be planned; resolve it by hand");
                return;
            }
            rules::ScriptAbility marker = link;
            if ((rules::isOptionalRepeat(link) || rules::passAsks(link, face.svars)) &&
                rules::ExpandLinkSpec(link).hasMaxRepeat()) {
                // #2900: the count is worked out once, before any pass has changed what it counts
                repeatContext.players = players;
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
            marker.params.append({QStringLiteral("__RepeatLinks"), QString::number(chain.size() - passStart)});
            if (late) {
                resolvesegment::setLateLink(state.lateLinks, int(chain.size()),
                                            resolvesegment::LateLink::Why::RepeatPass);
            }
            chain.append(marker);
        }
    } else if (link.api == QLatin1String("Branch") && linkCheck.isEmpty()) {
        // BRANCH-SUB: both sides join the chain tagged with the condition; the plan loop below keeps the side that
        // holds.
        // F1-2: it stands when no earlier link writes a fact the count reads (link_facts.h, as the support check).
        rules::linkfacts::Writes earlierWrites;
        for (const rules::ScriptAbility &earlier : chain) {
            earlierWrites.add(earlier);
        }
        // LINK-FACTS-FIX: a count of types is only as good as the board's types; when a static ability may change
        // them, any earlier effect disturbs it (the same rule as the guarded effects, link_condition_gate.cpp).
        rules::linkfacts::Reads branchReads = rules::linkfacts::branchReads(link, linkSvars);
        if (branchReads.facts.types && earlierWrites.any && serverrules::anyTypeChangingStatic(players, library)) {
            branchReads.facts = rules::linkfacts::Facts::everything();
        }
        const bool disturbed = rules::linkfacts::conflicts(branchReads, earlierWrites);
        const rules::BranchPlan branch = rules::BranchPlan::parse(link, linkSvars);
        // F1-5: an arm planned now but measured later: only when the count can be read again when the step runs,
        // every link of both arms is a plain built-in form a guard can wrap, and every link after the Branch is
        // neutral (so a skipped arm leaves nothing built on it). The shared BranchGate reads the condition once,
        // when the first arm step is reached, so an arm that changes the count cannot flip the other arm.
        bool guardedBranch = false;
        bool pausableBranch = false;
        bool memoryReadable = false;
        QString earlierApi;
        for (const rules::ScriptAbility &earlier : chain) {
            if (disturbed && !rules::linkfacts::Writes::isNeutral(earlier.api)) {
                earlierApi = earlier.api;
                break;
            }
        }
        // T8-384: the cards an earlier link remembers are handed to the gate when its first step is planned,
        // unless a remember form leaves them pending (Token's groups). The parser's flow says the same.
        bool rememberedPlanned = false;
        bool rememberedPending = false;
        bool targetsMoved = false;
        for (const rules::ScriptAbility &earlier : chain) {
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
            const rules::ScriptAbility later = rules::ScriptAbility::parse(expandFace->svars.value(nextName));
            guardedBranch = later.isValid() && (rules::linkfacts::Writes::isNeutral(later.api) ||
                                                rules::linkfacts::Writes::isImprintedRest(later));
            nextName = rules::ExpandLinkSpec(later).subAbility().trimmed();
        }
        if (!earlierApi.isEmpty()) {
            // t8-1007: or the plan pauses before the first arm link and measures each arm's own gate on the live
            // board; the arms stay untagged (no BranchGate) and the plan loop does the pausing.
            if (!guardedBranch) {
                QList<rules::ScriptAbility> after;
                QString afterName = rules::ExpandLinkSpec(link).subAbility().trimmed();
                for (int hops = 0; hops < rules::kMaxSubAbilityHops && !afterName.isEmpty(); ++hops) {
                    const rules::ScriptAbility later = rules::ScriptAbility::parse(expandFace->svars.value(afterName));
                    if (!later.isValid()) {
                        break;
                    }
                    after.append(later);
                    afterName = rules::ExpandLinkSpec(later).subAbility().trimmed();
                }
                QList<rules::ScriptAbility> before;
                for (const rules::ScriptAbility &earlier : chain) {
                    before.append(earlier);
                }
                pausableBranch = rules::branchPausable(link, before, linkSvars, after);
            }
            if (!guardedBranch && !pausableBranch) {
                halted = true;
                prompts.refusal =
                    QStringLiteral("this condition depends on what %1 did first (branch:after-%2); resolve it by hand")
                        .arg(earlierApi, earlierApi.toLower());
                return;
            }
        }
        std::shared_ptr<guardedeffect::BranchGate> gate;
        const QString trueCompare =
            rules::ExpandLinkSpec(link).branchConditionSVarCompare(QStringLiteral("GE1")).trimmed();
        if (guardedBranch) {
            gate = std::make_shared<guardedeffect::BranchGate>();
            gate->check = rules::ExpandLinkSpec(link).branchConditionSVar().trimmed();
            gate->compare = trueCompare;
            gate->memoryReadable = memoryReadable;
            // With no earlier link disturbing the count (or none before the Branch), the planning board is the
            // board the Branch reads: take the shared verdict there and plan only the arm it selects.
            gate->precomputed = earlierApi.isEmpty();
            branchGates.append(gate);
        }
        // t8-1007b: the arm links of this Branch share one verdict, keyed on where the Branch starts in the chain.
        const QString pausedBranchId = QString::number(chain.size());
        for (const rules::ScriptAbility &sideLink : branch.links) {
            const int before = int(chain.size());
            // t8-1008: an arm link's "may" waits until the plan reads the Branch on the live board.
            const bool lateOptionalBefore = state.lateOptionalArm;
            state.lateOptionalArm = pausableBranch;
            expandLink(state, sideLink, depth + 1);
            state.lateOptionalArm = lateOptionalBefore;
            if (halted) {
                return;
            }
            if (pausableBranch) {
                // t8-1007b: the plan reads this Branch's gate once, at the first arm link it reaches, and keeps that
                // verdict for the arm's later links (a planned RemoveCounter must not flip the rest of the arm).
                for (int i = before; i < int(chain.size()); ++i) {
                    if (!chain[i].has(rules::pausedBranchKey())) {
                        chain[i].params.append({rules::pausedBranchKey(), pausedBranchId});
                    }
                }
            }
            if (gate) {
                const bool trueArm = rules::ExpandLinkSpec(sideLink).conditionSVarCompare().trimmed() == trueCompare;
                for (int i = before; i < int(chain.size()); ++i) {
                    branchTags.insert(i, {int(branchGates.size()) - 1, trueArm});
                }
            }
        }
    } else if (link.api == QLatin1String("Charm") && linkCheck.isEmpty()) {
        const QStringList modes = rules::ExpandLinkSpec(link).choices().split(',', Qt::SkipEmptyParts);
        if (card->getCastModesChosen() && !card->isOfferedAbility() && !card->isOfferedTrigger()) {
            // MODES-AT-CAST: the caster chose the modes when casting (CR 601.2b); they are fixed while the spell
            // is on the stack, so resolving uses them and asks nothing (a target that became illegal fizzles it).
            QStringList chosen;
            if (rules::ExpandLinkSpec(link).canRepeatModes().trimmed().compare(QLatin1String("True"),
                                                                               Qt::CaseInsensitive) == 0) {
                // CHARM-REPEAT: the same mode may be picked more than once; each pick runs in the order it was
                // made.
                for (const QString &mode : card->getCastModes()) {
                    if (modes.contains(mode) && expandFace->svars.contains(mode)) {
                        chosen.append(mode);
                    }
                }
            } else {
                for (const QString &mode : modes) {
                    if (card->getCastModes().contains(mode.trimmed()) && expandFace->svars.contains(mode.trimmed())) {
                        chosen.append(mode.trimmed());
                    }
                }
            }
            if (card->getTeamwork() == 0 && card->getExtraCostChoice() == 0) {
                // KW-TEAMWORK: the modes were chosen for a cost that the caster now says wasn't paid. Their number is
                // judged again; which mode to drop is the players' choice, so too many are not resolved.
                EffectPlanContext numberContext;
                numberContext.game = game;
                numberContext.caster = caster;
                numberContext.library = &library;
                numberContext.spell = card;
                numberContext.svars = &expandedSvars;
                numberContext.players = players;
                int allowed = 1;
                if (!effectsupport::amountOf(link, QStringLiteral("CharmNum"), numberContext, &allowed,
                                             QStringLiteral("1")) ||
                    chosen.size() > allowed) {
                    halted = true;
                    prompts.refusal = QStringLiteral("more modes were chosen than this spell takes without its "
                                                     "teamwork cost; resolve it by hand");
                    return;
                }
            }
            if (chosen.isEmpty()) {
                choiceResolvedToNoOp = true;
            }
            charmModeChosen = charmModeChosen || !chosen.isEmpty();
            if (!chosen.isEmpty()) {
                // #4646: noted when the plan commits, so a pause or refusal later in planning faces no dilemma;
                // kept on fizzle because modes are chosen on cast (CR 601.2b).
                state.deferredNotes.append({[game, chooserId = caster->getPlayerId()](GameEventStorage &) {
                                                game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma,
                                                                      chooserId, 0);
                                            },
                                            /*keepOnFizzle=*/true});
            }
            for (const QString &key : chosen) {
                const rules::ScriptAbility parsed = charmModeLink(key);
                expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
            }
            return;
        }
        // CHARM-NUM: CharmNum$ / MinCharmNum$ may be an SVar or Count$ expression (Count$Kicked, Count$Compare
        // ...), worked out now from the board and the spell's recorded kick count; one that can't be is manual.
        EffectPlanContext charmContext;
        charmContext.game = game;
        charmContext.caster = caster;
        charmContext.library = &library;
        charmContext.spell = card;
        charmContext.svars = &expandedSvars;
        charmContext.readLibraryCards = &prompts.readLibraryCards;
        charmContext.sourcePermanent = sourcePermanent;
        charmContext.players = players;
        charmContext.plannedAscend = spellAscends;
        int most = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("CharmNum"), charmContext, &most, QStringLiteral("1"))) {
            halted = true;
            prompts.refusal = QStringLiteral("can't work out how many modes this spell takes (CharmNum$ %1); "
                                             "resolve it by hand")
                                  .arg(rules::ExpandLinkSpec(link).charmNum().trimmed());
            return;
        }
        int least = most;
        if (!effectsupport::amountOf(link, QStringLiteral("MinCharmNum"), charmContext, &least,
                                     QString::number(most))) {
            halted = true;
            prompts.refusal = QStringLiteral("can't work out the fewest modes this spell takes (MinCharmNum$ %1); "
                                             "resolve it by hand")
                                  .arg(rules::ExpandLinkSpec(link).minCharmNum().trimmed());
            return;
        }
        most = qMax(0, most);
        least = qBound(0, least, most);
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.text = QStringLiteral("Choose %1")
                        .arg(most == 1 && least == 1 ? QStringLiteral("a mode") : QStringLiteral("modes"));
        bool readable = !modes.isEmpty();
        // A4 Charm Pawprint: each mode weighs `Pawprint$`; the picks' weights may add up to the budget at most.
        const int pawprintBudget = rules::ExpandLinkSpec(link).pawprint().trimmed().toInt();
        for (const QString &mode : modes) {
            int weight = 0;
            const QString key = mode.trimmed();
            const rules::ScriptAbility modeLink = rules::ScriptAbility::parse(expandFace->svars.value(key));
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
            bool legal = !effecthandlers::charmModeBarred(sourcePermanent, game, caster->getPlayerId(), link, key);
            rules::ScriptAbility step = modeLink;
            for (int hops = 0; hops < 8 && legal && step.isValid(); ++hops) {
                if (rules::ExpandLinkSpec(step).hasValidTgts() &&
                    rules::ExpandLinkSpec(step).targetMin().trimmed() != QLatin1String("0")) {
                    QStringList otherZones = targetZonesOf(step);
                    QList<Target> candidates;
                    bool unknownSeen = false;
                    collectLegalTargets(library, caster, card, sourcePermanent, step, otherZones, players,
                                        hasComputableX(expandFace->svars), std::nullopt, candidates, unknownSeen);
                    legal = !candidates.isEmpty() || unknownSeen;
                }
                const QString next = rules::ExpandLinkSpec(step).subAbility().trimmed();
                if (next.isEmpty() || !expandFace->svars.contains(next)) {
                    break;
                }
                step = rules::ScriptAbility::parse(expandFace->svars.value(next));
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
            halted = true;
            prompts.refusal = QStringLiteral("this spell's modes can't be read; resolve it by hand");
            return;
        }
        const bool repeatModes = rules::ExpandLinkSpec(link).canRepeatModes().trimmed().compare(
                                     QLatin1String("True"), Qt::CaseInsensitive) == 0;
        if (repeatModes ? (spec.options.isEmpty() && least > 0) : int(spec.options.size()) < least) {
            halted = true;
            prompts.refusal = QStringLiteral("this spell has no legal choice of modes (it needs %1, %2 can be chosen); "
                                             "resolve it by hand")
                                  .arg(least)
                                  .arg(spec.options.size());
            return;
        }
        // CHARM-REPEAT (CanRepeatModes$): the same mode may be picked more than once, up to CharmNum$ picks in all.
        spec.repeatable = repeatModes && !spec.options.isEmpty();
        spec.max = spec.repeatable ? most : qMin(most, int(spec.options.size()));
        spec.min = qMin(least, spec.max);
        spec.budget = qMax(0, pawprintBudget);
        spec.charmMode = true;
        // RANDOM-PICKS: `Random$ True` picks the modes with the server's RNG; `Random$ Compare` does so only
        // when `RandomCompareSVar$` compares true to `RandomCompare$` (LT1, EQ0, ...), and asks otherwise.
        const QString randomParam = rules::ExpandLinkSpec(link).random().trimmed();
        bool pickRandom = randomParam == QLatin1String("True");
        const auto refuseRandom = [&](const QString &why) {
            halted = true;
            const QString reason = QStringLiteral("can't pick the modes at random (%1); resolve it by hand").arg(why);
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            prompts.refusal = reason;
        };
        if (randomParam == QLatin1String("Compare")) {
            rules::ConditionCompare cmp;
            int left = 0;
            int right = 0;
            if (!rules::ConditionCompare::parse(rules::ExpandLinkSpec(link).randomCompare(), cmp) ||
                !effectsupport::evalAmount(rules::ExpandLinkSpec(link).randomCompareSVar(), charmContext, &left)) {
                refuseRandom(QStringLiteral("the comparison can't be read"));
                return;
            }
            right = cmp.value;
            if (!cmp.operandSVar.isEmpty() && !effectsupport::evalAmount(cmp.operandSVar, charmContext, &right)) {
                refuseRandom(QStringLiteral("the comparison's operand can't be read"));
                return;
            }
            pickRandom = cmp.test(left, right);
        }
        if (pickRandom) {
            if (!rng) {
                refuseRandom(QStringLiteral("the server has no RNG"));
                return;
            }
            keys.clear();
            QList<PromptOption> pool = spec.options;
            int budgetLeft = spec.budget;
            // RANDOM-PICKS (#1925): the draws stay on the spell, keyed by this link's place in the expanded
            // chain (a RepeatEach pass plans it at another place) and by what each draw is for, so a replan or
            // an undo-and-redo picks the same modes instead of drawing anew. Negative: dice rolls count from 0.
            const QString drawShape = link.api + QLatin1Char('|') + modes.join(QLatin1Char(',')) + QLatin1Char('#') +
                                      QString::number(chain.size()) + QLatin1Char('.') +
                                      QString::number(randomCharmsPlanned++);
            const auto draw = [&](const QString &what, int span) {
                const int key = -(10000000 + int(qHash(drawShape + QLatin1Char('.') + what) % 900000));
                return effectsupport::keptRandomPick(card, key, span);
            };
            // CHARM-NUM: MinCharmNum$ below CharmNum$ draws how many modes to take between the two (Forge's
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
                return;
            }
            {
                // Tell the table what the game drew: the modes are otherwise invisible. #4646: said when the plan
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
                    Event_GameSay said;
                    said.set_message(QStringLiteral("%1 chooses %2 at random.").arg(nameOf(card), label).toStdString());
                    state.deferredNotes.append({[said, sayerId = caster->getPlayerId()](GameEventStorage &out) {
                                                    out.enqueueGameEvent(said, sayerId);
                                                },
                                                /*keepOnFizzle=*/true});
                }
            }
        } else if (spec.max > 0 && !ask(spec, keys)) { // with no mode to choose nobody is asked
            return;
        }
        if (keys.isEmpty()) {
            choiceResolvedToNoOp = true;
        }
        charmModeChosen = charmModeChosen || !keys.isEmpty();
        if (!keys.isEmpty()) {
            // Choosing modes is facing a dilemma (Mode$ FacesDilemma); Random$ True only for a random pick.
            // Kept on fizzle because modes are chosen on cast (CR 601.2b).
            state.deferredNotes.append(
                {[game, chooserId = caster->getPlayerId(), random = pickRandom ? 1 : 0](GameEventStorage &) {
                     game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooserId, random);
                 },
                 /*keepOnFizzle=*/true}); // #4646: when the plan commits
        }
        expandLink(state, effecthandlers::charmMemoryLink(link, keys), depth + 1);
        if (spec.repeatable) {
            for (const QString &picked : keys) { // each pick runs, in the order made
                const rules::ScriptAbility parsed = charmModeLink(picked);
                expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed, depth + 1);
                if (halted) {
                    return;
                }
            }
        } else {
            for (const PromptOption &o : spec.options) {
                if (keys.contains(o.key)) {
                    const rules::ScriptAbility parsed = charmModeLink(o.key);
                    expandLink(state, link.kind == QLatin1String("SP") ? rules::stripModeCost(parsed) : parsed,
                               depth + 1);
                }
            }
        }
    } else if (link.api == QLatin1String("GenericChoice") && linkCheck.isEmpty() && choiceWaitsForReveal(link)) {
        // REVEAL-THEN-CHOICE: the choosers must see what the earlier PeekAndReveal shows, so the choice is not
        // asked while the chain is expanded. The link stays in the chain; the resolve runs the links before it,
        // pauses, and the resumed segment asks the choosers and splices the picked branches in (see the
        // GenericChoice handler of runResolveSegment).
        chain.append(link);
        followSubAbility(link);
        return;
    } else if (link.api == QLatin1String("GenericChoice") && linkCheck.isEmpty()) {
        // GENERIC-CHOICE: each chooser (the controller, or the players Defined$ names) picks one Choices$ SVar; the
        // picked sub-ability chain is spliced in, once per chooser, exactly as a Charm mode is. Nothing has changed
        // on the board until every answer is in, so cancel and undo need no cleanup.
        const QStringList choiceNames = rules::ExpandLinkSpec(link).choices().split(',', Qt::SkipEmptyParts);
        const QString whoChooses = rules::ExpandLinkSpec(link).defined().trimmed();
        QList<Server_Player *> choosers;
        const bool ownTarget = rules::ExpandLinkSpec(link).hasValidTgts();
        const QString ownValid = rules::ExpandLinkSpec(link).validTgts().trimmed();
        if (ownTarget && whoChooses.isEmpty() &&
            rules::TargetSpec::parse(ownValid).players != rules::TargetSpec::None) {
            // L6a: "target opponent chooses": the targeted player makes the pick. The arrow is read now, because
            // the choice is asked before the targets of the resolve are read.
            QList<Target> read;
            QStringList dropped;
            QString why;
            bool waitsForArrow = false;
            const QList<Server_Arrow *> drawn = arrowsFrom(caster, card);
            if (!drawn.isEmpty()) {
                why = readLinkTargets(library, caster, card, sourcePermanent, link, drawn, read, dropped, {}, false);
            } else {
                bool unknownSeen = false;
                collectLegalTargets(library, caster, card, sourcePermanent, link, {}, players, false, std::nullopt,
                                    read, unknownSeen);
                if (unknownSeen || read.size() != 1) {
                    why = QStringLiteral("this choice is made by a target player; draw an arrow to that player");
                    waitsForArrow = true;
                }
            }
            if (why.isEmpty() && (read.size() != 1 || !read.first().player)) {
                why = QStringLiteral("this choice needs one targeted player; resolve it by hand");
            }
            if (!why.isEmpty()) {
                halted = true;
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                       QStringLiteral("resolve"));
                prompts.refusal = waitsForArrow ? gaplog::waitingForPlayer(why) : why;
                return;
            }
            choosers.append(read.first().player);
        } else if (whoChooses.isEmpty()) {
            choosers.append(caster);
        } else {
            choosers = definedPlayers(whoChooses);
            if (!definedRefusal.isEmpty()) {
                halted = true;
                prompts.refusal = definedRefusal;
                return;
            }
        }
        QList<std::pair<QString, QString>> choiceOptions;
        bool readable = !choiceNames.isEmpty();
        for (const QString &name : choiceNames) {
            const QString key = name.trimmed();
            const rules::ScriptAbility choiceLink = rules::ScriptAbility::parse(expandFace->svars.value(key));
            readable = readable && choiceLink.isValid();
            if (!readable) {
                break;
            }
            choiceOptions.append({key, rules::ExpandLinkSpec(choiceLink).spellDescription(key)});
        }
        if (!readable) {
            halted = true;
            prompts.refusal = QStringLiteral("this effect's choices can't be read; resolve it by hand");
            return;
        }
        if (choosers.isEmpty()) {
            choiceResolvedToNoOp = true;
        }
        if (ownTarget) {
            // L6a: the choice's own target rides on a TargetOnly link ahead of the picked choice, so it is read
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
            chain.append(carrier.toAbility());
            expandedHasTarget = true;
        }
        // DR2h: TempRemember$ Chooser: the picked branch (and the fallback) read the chooser as `Remembered`. The
        // binding is written into the spliced link, so it lives and is undone with the chain. `Player.IsRemembered`
        // in a branch always names the chooser (it runs for them); a bare `Remembered` only with TempRemember$.
        const bool tempRemember = rules::ExpandLinkSpec(link).hasTempRemember();
        const QString fallbackName = rules::ExpandLinkSpec(link).fallbackAbility().trimmed();
        const auto boundBranch = [&](const QString &svarName, const Server_Player *chooser) {
            const rules::ScriptAbility parsed = rules::ScriptAbility::parse(expandFace->svars.value(svarName));
            rules::ScriptAbility bound = rules::bindTempRememberedChooser(parsed, chooser->getPlayerId(), tempRemember);
            if (tempRemember && rules::ExpandLinkSpec(bound).hasNoteCardsFor()) {
                // Stale notes: the chooser's pick replaces what they chose before, so a note an earlier cast left
                // under another branch's name does not count again (Seize the Spotlight never clears its notes).
                QStringList others;
                for (const QString &other : choiceNames) {
                    const QString siblingName =
                        rules::ExpandLinkSpec(rules::ScriptAbility::parse(expandFace->svars.value(other.trimmed())))
                            .cardsNotedFor()
                            .trimmed();
                    if (!siblingName.isEmpty() &&
                        siblingName != rules::ExpandLinkSpec(bound).cardsNotedFor().trimmed()) {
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
            const TempChooser saved = tempChooser;
            tempChooser = {true, chooser->getPlayerId(), tempRemember};
            // #4406: a picked branch that is not the optional Repeat, beside a sibling that is, runs without the
            // loop, so the memory the loop would have written is produced and empty (as a skipped link leaves it):
            // a later `Defined$ Remembered` link reads that empty set instead of finding no remembering link.
            if (!rules::isOptionalRepeat(rules::ScriptAbility::parse(expandFace->svars.value(svarName)))) {
                for (const QString &sibling : choiceNames) {
                    if (sibling.trimmed() != svarName && rules::isOptionalRepeat(rules::ScriptAbility::parse(
                                                             expandFace->svars.value(sibling.trimmed())))) {
                        delayedRemembers = true;
                        break;
                    }
                }
            }
            expandLink(state, boundBranch(svarName, chooser), depth + 1);
            tempChooser = saved;
        };
        if (!fallbackName.isEmpty() && !expandFace->svars.contains(fallbackName)) {
            halted = true;
            const QString why = QStringLiteral("this choice's fallback can't be read; resolve it by hand");
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                   QStringLiteral("resolve"));
            prompts.refusal = why;
            return;
        }
        for (Server_Player *chooser : choosers) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = chooser->getPlayerId();
            spec.text = rules::ExpandLinkSpec(link).choicePrompt(QStringLiteral("Choose one for %1").arg(nameOf(card)));
            for (const auto &[key, label] : choiceOptions) {
                if (!fallbackName.isEmpty()) {
                    // FallbackAbility$: a choice whose UnlessCost$ parts the chooser cannot pay is not offered.
                    const rules::UnlessSpec unless = rules::UnlessSpec::parse(
                        rules::ScriptAbility::parse(expandFace->svars.value(key)), &expandedSvars);
                    if (unless.isSupported() && unless.hasPart &&
                        !unlessPartPayable(unless, library, chooser, caster, sourcePermanent, offerEvent)) {
                        continue;
                    }
                }
                spec.options.append({key, label});
            }
            if (spec.options.isEmpty() && !fallbackName.isEmpty()) {
                // No choice can be done: the fallback runs for this chooser instead.
                charmModeChosen = true;
                expandBranch(fallbackName, chooser);
                if (halted) {
                    return;
                }
                continue;
            }
            spec.min = 1;
            spec.max = 1;
            // RANDOM-PICKS: NumRandomChoices$ N shows N of the choices, picked with the server's RNG, and the
            // chooser picks one of them (Davriel: "accept one of the offers" out of three shown).
            const QString randomCount = rules::ExpandLinkSpec(link).numRandomChoices().trimmed();
            if (!randomCount.isEmpty()) {
                bool countOk = false;
                const int n = randomCount.toInt(&countOk);
                const auto refuseOffer = [&]() {
                    halted = true;
                    const QString why =
                        QStringLiteral("can't pick this choice's options at random; resolve it by hand");
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                           QStringLiteral("resolve"));
                    prompts.refusal = why;
                };
                if (!countOk || n < 1 || n > int(spec.options.size())) {
                    refuseOffer();
                    return;
                }
                // The resolver plans the whole chain again after every answer, so the shown subset is kept on the
                // spell by offer number: drawing anew would offer different options and the stored answer would
                // be refused as stale.
                const int offerNumber = offersPlanned++;
                const QStringList shown = card->getRandomChoiceOffer(offerNumber);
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
                        return;
                    }
                } else {
                    if (!rng) {
                        refuseOffer();
                        return;
                    }
                    QList<PromptOption> pool = spec.options;
                    for (int i = 0; i < n; ++i) {
                        picked.append(randompick::takeOne(pool).key);
                    }
                    card->setRandomChoiceOffer(offerNumber, picked);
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
                // RANDOM-PICKS: the server picks one of the choices itself, for each chooser.
                if (!rng || spec.options.isEmpty()) {
                    halted = true;
                    const QString why = QStringLiteral("can't pick this choice at random; resolve it by hand");
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                           QStringLiteral("resolve"));
                    prompts.refusal = why;
                    return;
                }
                keys = {spec.options[randompick::index(int(spec.options.size()))].key};
            } else if (!ask(spec, keys)) {
                return;
            }
            // Choosing a mode for the spell or ability is facing a dilemma (Mode$ FacesDilemma).
            // #4646: noted when the plan commits, so a pause or refusal later in planning faces no dilemma;
            // kept on fizzle because modes are chosen on cast (CR 601.2b).
            state.deferredNotes.append(
                {[game, chooserId = chooser->getPlayerId(),
                  random = rules::ExpandLinkSpec(link).atRandom().trimmed() == QLatin1String("True") ? 1 : 0](
                     GameEventStorage &) {
                     game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, chooserId, random);
                 },
                 /*keepOnFizzle=*/true});
            charmModeChosen = true;
            if (rules::ExpandLinkSpec(link).setChosenMode().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
                // E3: the picked choice becomes the source's chosen mode (`ChosenMode<Name>`); the link records
                // it with its own undo step.
                expandLink(state, rules::ChosenModeRecordLink{.mode = keys.first()}.toAbility(), depth + 1);
            }
            expandBranch(keys.first(), chooser);
            if (halted) {
                return;
            }
        }
    } else if ((link.api == QLatin1String("RollDice") || link.api == QLatin1String("FlipCoin")) &&
               linkCheck.isEmpty()) {
        // DICE-AND-COINS: roll now, because the result picks the sub-ability that is spliced in (like a Charm
        // mode). The result is kept on the spell, so planning again after a prompt answer reads the same roll
        // instead of rolling anew.
        const rules::DiceSpec dice = rules::DiceSpec::parse(link, &expandedSvars);
        const auto refuseRoll = [&](const QString &reason) {
            halted = true;
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            prompts.refusal = reason;
        };
        // Amount$ and Modifier$ may be counts (`X`, `Count$...`), worked out as the dice are rolled.
        EffectPlanContext rollContext;
        rollContext.game = game;
        rollContext.caster = caster;
        rollContext.library = &library;
        rollContext.spell = card;
        rollContext.svars = &expandedSvars;
        rollContext.sourcePermanent = sourcePermanent;
        rollContext.players = players;
        rollContext.plannedAscend = spellAscends;
        int diceCount = dice.amount;
        int modifier = dice.modifier;
        if (!dice.amountText.isEmpty() && !effectsupport::evalAmount(dice.amountText, rollContext, &diceCount)) {
            refuseRoll(
                QStringLiteral("how many dice to roll (%1) can't be counted; resolve it by hand").arg(dice.amountText));
            return;
        }
        if (!dice.modifierText.isEmpty() && !effectsupport::evalAmount(dice.modifierText, rollContext, &modifier)) {
            refuseRoll(
                QStringLiteral("the roll's modifier (%1) can't be counted; resolve it by hand").arg(dice.modifierText));
            return;
        }
        if (diceCount < 0 || diceCount > 20 || qAbs(modifier) > 1000) {
            refuseRoll(QStringLiteral("this roll's dice count or modifier is out of range; resolve it by hand"));
            return;
        }
        // A coin flipped Amount$ times (or until a loss) announces and runs the branch of each flip; dice roll
        // together, add Modifier$ and run the branch of the total. The amount may be a count, so this comes
        // after it is worked out.
        // FOREACH-OPPONENT: one flip per opponent, in seat order.
        QList<Server_Player *> flipFor;
        if (dice.forEachOpponent) {
            for (Server_Player *each : std::as_const(players)) {
                if (each != caster) {
                    flipFor.append(each);
                }
            }
        }
        QList<Server_Player *> flipLost; // the opponents whose flip lost
        const int rounds = dice.forEachOpponent ? int(flipFor.size()) : (dice.isCoin ? diceCount : 1);
        // FlipUntilYouLose$ is capped so a bad RNG can't loop forever; running out of flips is recorded as a gap.
        const int maxFlips = dice.untilLose ? 100 : rounds;
        // Grant an Advantage: each such line on the roller's battlefield adds one die and ignores the lowest.
        int extraDice = 0;
        QList<const Server_Card *> exchangers; // may each exchange one d6 result with their base P/T
        QList<QPair<const Server_Card *, rules::RollAdjustStatic>> adjusters; // may each pay to move the result by 1
        if (!dice.isCoin && diceCount > 0) {
            const Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                    continue;
                }
                const rules::CardFace *heldFace = serverrules::faceOf(library, permanent);
                for (const rules::ScriptAbility &line :
                     heldFace ? heldFace->replacements : QList<rules::ScriptAbility>()) {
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
                        return;
                    }
                }
                for (const rules::ScriptAbility &line : heldFace ? heldFace->statics : QList<rules::ScriptAbility>()) {
                    const rules::RollAdjustStatic adjust = rules::RollAdjustStatic::parse(line);
                    if (adjust.isSupported()) {
                        adjusters.append({permanent, adjust});
                    } else if (adjust.present) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(permanent), {},
                                               QStringLiteral("RollDiceIncrement"),
                                               QStringLiteral("unsupported roll adjustment"),
                                               QStringLiteral("resolve"));
                        refuseRoll(QStringLiteral("%1 changes the result of a die in a way that isn't automated; "
                                                  "resolve it by hand")
                                       .arg(nameOf(permanent)));
                        return;
                    }
                }
            }
        }
        for (const Server_Card *exchanger : std::as_const(exchangers)) {
            // With Modifier$ the result isn't the die, and a static that sets base P/T isn't read back here.
            if (modifier != 0 || staticMaySetBasePt(players, library, exchanger)) {
                refuseRoll(QStringLiteral("%1 may exchange a result of this roll with its base power or toughness, "
                                          "which isn't automated here; resolve it by hand")
                               .arg(nameOf(exchanger)));
                return;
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
                return;
            }
        }
        if (dice.rerollResults) {
            // RerollResults$: the roller may reroll any number of the dice stored on the source permanent; each
            // rerolled die replaces its stored value. A roll replacement (advantage, a result exchange) would change
            // these rolls in ways not automated here.
            if (extraDice > 0 || !exchangers.isEmpty()) {
                refuseRoll(QStringLiteral("a roll replacement changes this reroll in a way that isn't automated; "
                                          "resolve it by hand"));
                return;
            }
            const QList<int> held = sourcePermanent ? sourcePermanent->getStoredDice() : QList<int>();
            if (held.isEmpty() || !sourcePermanent->getZone()) {
                return; // nothing stored, nothing to reroll
            }
            QStringList keys;
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.text = QStringLiteral("Choose the stored results of %1 to reroll").arg(nameOf(sourcePermanent));
            for (int i = 0; i < held.size(); ++i) {
                spec.options.append({QStringLiteral("d%1").arg(i), QString::number(held.at(i))});
            }
            spec.min = 0;
            spec.max = int(held.size());
            if (!ask(spec, keys)) {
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
                const int rollNumber = rollsPlanned++;
                int one = 0;
                if (const std::optional<int> keptRoll = card->getRolledResult(rollNumber)) {
                    one = *keptRoll;
                } else {
                    one = static_cast<int>(rng->rand(1, dice.sides));
                    card->setRolledResult(rollNumber, one);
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
                                               .arg(sourcePermanent->getZone()->getPlayer()->getPlayerId())
                                               .arg(sourcePermanent->getId())});
            chain.append(rolled);
            return;
        }
        if (diceCount + extraDice > 40) {
            refuseRoll(QStringLiteral("this roll has too many dice; resolve it by hand"));
            return;
        }
        if (maxFlips == 0) {
            choiceResolvedToNoOp = true; // no coin is flipped (an amount of 0, or no opponent to flip for)
        }
        QMap<int, int> onceCounts; // COIN-COUNT-X: flips per result, when the branches run once after all flips
        for (int flip = 0; flip < maxFlips; ++flip) {
            int result = 0;
            QStringList diceValues;
            QList<int> kept; // the dice that count (an Advantage line's ignored die is left out)
            const int count = dice.isCoin ? 1 : diceCount + extraDice;
            QList<int> rolledDice;
            for (int die = 0; die < count; ++die) {
                const int rollNumber = rollsPlanned++;
                int one = 0;
                if (const std::optional<int> keptRoll = card->getRolledResult(rollNumber)) {
                    one = *keptRoll;
                } else {
                    one = static_cast<int>(rng->rand(1, dice.sides));
                    card->setRolledResult(rollNumber, one);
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
                    expandedSvars.insert(rules::evenResultsName(), QStringLiteral("Number$0"));
                    expandedSvars.insert(rules::oddResultsName(), QStringLiteral("Number$0"));
                    zeros << rules::evenResultsName() + QStringLiteral("=0")
                          << rules::oddResultsName() + QStringLiteral("=0");
                }
                const auto zeroStore = [&](const QString &name) {
                    expandedSvars.insert(name, QStringLiteral("Number$0"));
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
                    expandedSvars.insert(dice.resultSVar, QStringLiteral("Number$0"));
                }
                rules::ScriptAbility none = link;
                none.params.append({rules::rolledParam(), QStringLiteral("0")});
                none.params.append({rules::rolledDiceParam(), QString()});
                if (!zeros.isEmpty()) {
                    none.params.append({rules::rolledStoreParam(), zeros.join(',')});
                }
                chain.append(none);
                break;
            }
            // Each exchanger may swap one result with its base power or toughness, before anything reads the results.
            QStringList basePtSets;
            for (const Server_Card *exchanger : std::as_const(exchangers)) {
                QPair<int, int> base;
                if (const auto planned = plannedBasePt.constFind(exchanger); planned != plannedBasePt.cend()) {
                    base = *planned;
                } else {
                    bool known = serverrules::basePtOf(library, exchanger, base.first, base.second);
                    bool bothSet = false;
                    game->buffs().eotSetPtOf(caster->getPlayerId(), exchanger->getId(), base.first, base.second,
                                             &bothSet);
                    if (!known && !bothSet) {
                        continue; // no base P/T to exchange yet (a `*/*` still entering)
                    }
                }
                PromptSpec spec;
                spec.kind = PromptSpec::PickMode;
                spec.text = QStringLiteral("Exchange a die result with the base power or toughness of %1?")
                                .arg(nameOf(exchanger));
                spec.options.append({QStringLiteral("keep"), QStringLiteral("Don't exchange")});
                for (int i = 0; i < kept.size(); ++i) {
                    if (base.first >= 0) {
                        spec.options.append(
                            {QStringLiteral("P%1").arg(i),
                             QStringLiteral("The %1 for base power %2").arg(kept.at(i)).arg(base.first)});
                    }
                    if (base.second >= 0) {
                        spec.options.append(
                            {QStringLiteral("T%1").arg(i),
                             QStringLiteral("The %1 for base toughness %2").arg(kept.at(i)).arg(base.second)});
                    }
                }
                spec.min = 1;
                spec.max = 1;
                if (!ask(spec, keys)) {
                    return;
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
                plannedBasePt.insert(exchanger, base);
                basePtSets.append(QStringLiteral("%1:%2:%3:%4")
                                      .arg(caster->getPlayerId())
                                      .arg(exchanger->getId())
                                      .arg(power ? QLatin1Char('P') : QLatin1Char('T'))
                                      .arg(rolled));
            }
            // Each adjuster may pay its cost to move the single die's result by 1 (any number of times unless it
            // is limited to once a turn), before anything reads it. The cost is paid when the roll is announced
            // (the handler), so what earlier rolls of this pass already planned to spend is kept in state.
            QStringList adjustSets;
            for (const auto &[holder, adjust] : std::as_const(adjusters)) {
                const bool counter = adjust.cost == rules::RollAdjustStatic::RemoveCounter;
                while (kept.size() == 1 && rolledDice.size() == 1) {
                    QPair<int, int> spent = plannedAdjust.value(holder, QPair<int, int>(0, 0));
                    if (counter ? holder->getCounter(holder->counterIdForType(QStringLiteral("P1P1"))) - spent.first < 1
                                : (!serverrules::canPayLife(caster) || !serverrules::canLoseLife(caster) ||
                                   caster->getLifeTotal() - plannedLifePaid.value(caster->getPlayerId()) < 1)) {
                        break;
                    }
                    if (adjust.oncePerTurn &&
                        (spent.second > 0 ||
                         holder->getActivationCount(rules::rollAdjustActivationKey(), game->getTurnEpoch()) > 0)) {
                        break;
                    }
                    const int die = kept.first();
                    PromptSpec spec;
                    spec.kind = PromptSpec::PickMode;
                    spec.text =
                        counter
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
                    if (!ask(spec, keys)) {
                        return;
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
                    plannedAdjust.insert(holder, spent);
                    if (!counter) {
                        plannedLifePaid[caster->getPlayerId()] += 1;
                    }
                    adjustSets.append(QStringLiteral("%1:%2:%3:%4")
                                          .arg(caster->getPlayerId())
                                          .arg(holder->getId())
                                          .arg(counter ? QLatin1Char('C') : QLatin1Char('L'))
                                          .arg(adjust.oncePerTurn ? 1 : 0));
                }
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
            if (!dice.chosenSVar.isEmpty()) {
                // "Roll two dice and choose one result": the roller keeps one; the rest add up to OtherSVar$.
                int pick = 0;
                if (kept.size() > 1) {
                    PromptSpec spec;
                    spec.kind = PromptSpec::PickMode;
                    spec.text = QStringLiteral("Choose one result for %1").arg(nameOf(card));
                    for (int i = 0; i < kept.size(); ++i) {
                        spec.options.append({QStringLiteral("d%1").arg(i), QString::number(kept.at(i))});
                    }
                    spec.min = 1;
                    spec.max = 1;
                    if (!ask(spec, keys)) {
                        return;
                    }
                    pick = qBound(0, keys.first().mid(1).toInt(), int(kept.size()) - 1);
                }
                int others = 0;
                for (int i = 0; i < kept.size(); ++i) {
                    others += i == pick ? 0 : kept.at(i);
                }
                expandedSvars.insert(dice.chosenSVar, QStringLiteral("Number$%1").arg(kept.at(pick)));
                stores.append(QStringLiteral("%1=%2").arg(dice.chosenSVar).arg(kept.at(pick)));
                if (!dice.otherSVar.isEmpty()) {
                    expandedSvars.insert(dice.otherSVar, QStringLiteral("Number$%1").arg(others));
                    stores.append(QStringLiteral("%1=%2").arg(dice.otherSVar).arg(others));
                }
            }
            if (dice.evenOdd) {
                int evens = 0;
                for (const int one : std::as_const(kept)) {
                    evens += one % 2 == 0 ? 1 : 0;
                }
                expandedSvars.insert(rules::evenResultsName(), QStringLiteral("Number$%1").arg(evens));
                expandedSvars.insert(rules::oddResultsName(),
                                     QStringLiteral("Number$%1").arg(int(kept.size()) - evens));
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
                    expandedSvars.insert(name, QStringLiteral("Number$%1").arg(value));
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
            rules::ScriptAbility rolled = link;
            rolled.params.append({rules::rolledParam(), QString::number(result)});
            if (dice.storeResults) {
                // StoreResults$: the dice stay on the source permanent, which must be on the battlefield to hold them.
                if (!sourcePermanent || !sourcePermanent->getZone() ||
                    sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    refuseRoll(QStringLiteral("these results are stored on a permanent that isn't on the battlefield; "
                                              "resolve it by hand"));
                    return;
                }
                rolled.params.append(
                    {rules::rolledHostParam(), QStringLiteral("%1:%2")
                                                   .arg(sourcePermanent->getZone()->getPlayer()->getPlayerId())
                                                   .arg(sourcePermanent->getId())});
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
                expandedSvars.insert(dice.resultSVar, QStringLiteral("Number$%1").arg(result));
            }
            if (rules::ExpandLinkSpec(link).hasValidTgts()) {
                expandedHasTarget = true; // L6a: the branch reads the flip's target (Defined$ Targeted)
            }
            if ((dice.headsCountOnce || dice.winsOnce) && flip > 0) {
                // COIN-COUNT-X: one spell target, taken by the first flip; the later flips are the same flip of the
                // same ability, so they must not each ask for another.
                for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt", "TgtZone"}) {
                    rolled.params.removeIf([&](const auto &pair) { return pair.first == QLatin1String(key); });
                }
            }
            chain.append(rolled);
            const auto runBranch = [&](int branchResult) {
                const QString branch = dice.branchFor(branchResult);
                if (branch.isEmpty()) {
                    return;
                }
                const rules::ScriptAbility branchLink = rules::ScriptAbility::parse(expandFace->svars.value(branch));
                if (!branchLink.isValid()) {
                    halted = true;
                    const QString reason =
                        QStringLiteral("this roll's result effect (%1) can't be read; resolve it by hand").arg(branch);
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, reason,
                                           QStringLiteral("resolve"));
                    prompts.refusal = reason;
                    return;
                }
                if (rules::ExpandLinkSpec(branchLink).hasValidTgts()) {
                    expandedHasTarget = true;
                }
                expandLink(state, branchLink, depth + 1);
            };
            if (dice.winsOnce) {
                // Flip until a loss, then the win branch runs once with Wins bound to the flips won.
                ++onceCounts[result];
                if (result == 2 || flip + 1 == maxFlips) {
                    const int count = onceCounts.value(1);
                    if (count > 0) {
                        const bool hadSaved = expandedSvars.contains(dice.countSVar);
                        const QString saved = expandedSvars.value(dice.countSVar);
                        expandedSvars.insert(dice.countSVar, QStringLiteral("Number$%1").arg(count));
                        chain.append(rules::StoreSVarLink{
                            .svar = dice.countSVar,
                            .type = QStringLiteral("Number"),
                            .expression = QString::number(count),
                        }
                                         .toAbility());
                        runBranch(1);
                        if (hadSaved) {
                            expandedSvars.insert(dice.countSVar, saved);
                        } else {
                            expandedSvars.remove(dice.countSVar);
                        }
                        if (halted) {
                            return;
                        }
                    }
                }
            } else if (dice.headsCountOnce) {
                // COIN-COUNT-X: every coin is flipped and announced first; on the last flip the Heads branch runs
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
                                if (!expansionRemembered.players.contains(lost)) {
                                    expansionRemembered.players.append(lost);
                                }
                            }
                            expansionRemembered.playersProduced = true;
                        }
                        const QString countName =
                            side == 2 && !dice.loseCountSVar.isEmpty() ? dice.loseCountSVar : dice.countSVar;
                        if (count <= 0) {
                            continue;
                        }
                        const bool hadSaved = expandedSvars.contains(countName);
                        const QString saved = expandedSvars.value(countName);
                        expandedSvars.insert(countName, QStringLiteral("Number$%1").arg(count));
                        chain.append(rules::StoreSVarLink{
                            .svar = countName,
                            .type = QStringLiteral("Number"),
                            .expression = QString::number(count),
                        }
                                         .toAbility());
                        runBranch(side);
                        if (hadSaved) {
                            expandedSvars.insert(countName, saved);
                        } else {
                            expandedSvars.remove(countName);
                        }
                        if (halted) {
                            return;
                        }
                    }
                }
            } else if (dice.subsForEach) {
                // "for each result": every kept die runs its own branch, in roll order (the same branch may run
                // twice, like a coin flipped twice).
                for (const int one : std::as_const(kept)) {
                    runBranch(one);
                    if (halted) {
                        return;
                    }
                }
            } else {
                runBranch(result);
                if (halted) {
                    return;
                }
            }
            if (dice.untilLose && result == 2) {
                break; // tails is the loss that ends the flipping
            }
            if (dice.untilLose && flip + 1 == maxFlips) {
                gaplog::noteResolveGap(
                    game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                    QStringLiteral("flipped %1 times without a loss; the flipping stopped there").arg(maxFlips),
                    QStringLiteral("resolve"));
            }
        }
    } else if (linkCheck.isEmpty() && minigames::clashWaitsForHandMove(link, chain)) {
        // #4403: an earlier link moves cards out of a hand, and what it moves may change the library the clash reveals.
        // The marker stands in the chain and the plan pauses before it, then expands the clash on resume (its own
        // sub-links follow it there).
        resolvesegment::setLateLink(state.lateLinks, int(chain.size()),
                                    resolvesegment::LateLink::Why::ClashAfterHandMove);
        chain.append(link);
        return;
    } else if (linkCheck.isEmpty() &&
               minigames::expand(
                   link, face, library, caster, players, chain, ask,
                   [&](const auto &b) { expandLink(state, b, depth + 1); }, definedPlayers, halted, prompts.refusal)) {
    } else if (linkCheck.isEmpty() && voteWaitsForEarlierQuestion(link, chain)) {
        // t8-995b (CR 608.2c): an earlier link of this chain asks its question when the chain runs, so the vote waits
        // for it: the marker stands in the chain and the plan pauses before it, then expands the vote on resume (the
        // vote's own sub-links follow it there). Nothing is asked or written now. #4412: the links after the vote stay
        // in the chain and run in the resumed segment after the vote's branches.
        resolvesegment::setLateLink(state.lateLinks, int(chain.size()),
                                    resolvesegment::LateLink::Why::VoteAfterQuestion);
        chain.append(link);
        followSubAbility(link);
        return;
    } else if (linkCheck.isEmpty() &&
               voteexpand::playerVote(
                   link, face, caster, players, ask, [&](const auto &b) { expandLink(state, b, depth + 1); },
                   [&](const QHash<int, int> &counts) {
                       // VOTE-PLAYER: the result record, read by a later RepeatEach over players with
                       // AmountFromVotes$. Planning-time only: the votes are prompt answers, so planning again
                       // reads the same ones and nothing is stored.
                       playerVoteCounts = counts;
                       playerVoted = true;
                   },
                   halted, prompts.refusal)) {
    } else if (linkCheck.isEmpty() &&
               voteexpand::cardVote(
                   link, face, caster, players, ask, [&](const auto &b) { expandLink(state, b, depth + 1); }, votePool,
                   [&](const QList<Server_Card *> &winners, const QHash<const Server_Card *, int> &counts) {
                       // CARD-VOTE: the cards with the most votes become this resolve's Remembered set, so
                       // VoteSubAbility$ reads them as `Defined$ Remembered`. With RememberVotedObjects$ it is
                       // every voted card, and the counts go with them (a RepeatEach's AmountFromVotes$).
                       if (rules::ExpandLinkSpec(link).rememberVotedObjects().trimmed() == QLatin1String("True")) {
                           delayedVotedAll = true;
                       }
                       for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
                           delayedVoteCounts.insert(it.key(), it.value());
                       }
                       for (Server_Card *winner : winners) {
                           if (!delayedCards.contains(winner)) {
                               delayedCards.append(winner);
                           }
                       }
                       delayedRemembers = true;
                   },
                   halted, prompts.refusal)) {
    } else if (voteexpand::splice(
                   link, face, caster, players, ask, [&](const auto &b) { expandLink(state, b, depth + 1); },
                   [&](const QList<voteexpand::VotePass> &passes) {
                       // EachVote$: each vote's choice is planned as a RepeatEach iteration over its voter, so
                       // `Remembered` (Defined$, RememberedPlayerOwn / Ctrl choices) names the voter, and the pass is
                       // framed with the voter as the remembered player while it runs.
                       // The counts are read before anything runs, so they are judged against the chain
                       // before the vote, as a RepeatEach judges them before its first pass.
                       const QList<rules::ScriptAbility> beforeVote = chain;
                       // StoreVoteNum$: `VoteNum` is inlined per pass below; the plan reads it as a number, as
                       // the support check does.
                       QMap<QString, QString> votedSvars = expandFace->svars;
                       if (!votedSvars.contains(QStringLiteral("VoteNum"))) {
                           votedSvars.insert(QStringLiteral("VoteNum"), QStringLiteral("Number$0"));
                       }
                       const int group = repeatGroups++;
                       int pass = 0;
                       for (const voteexpand::VotePass &vote : passes) {
                           const rules::RepeatEachPlan plan =
                               voteexpand::eachVotePlan(vote.key, vote.votes >= 0 ? votedSvars : expandFace->svars);
                           if (!plan.isSupported() || plan.over != rules::RepeatEachPlan::Over::Players ||
                               plan.deferred) {
                               halted = true;
                               prompts.refusal =
                                   QStringLiteral("this vote's choice can't be run for each vote; resolve it by hand");
                               return;
                           }
                           if (plan.countsDisturbedBy(beforeVote)) {
                               halted = true;
                               prompts.refusal = QStringLiteral(
                                   "this counts cards an earlier part of the effect may change; resolve it by hand");
                               return;
                           }
                           const int passFrom = int(chain.size());
                           for (const rules::ScriptAbility &voted :
                                plan.instantiate(vote.voter->getPlayerId(), [&](const QString &name) {
                                    return repeatPlayerStat(vote.voter, name, &plan.countSvars);
                                })) {
                               expandLink(state, vote.votes >= 0 ? voteexpand::withVoteNum(voted, vote.votes) : voted,
                                          depth + 1);
                               if (halted) {
                                   return;
                               }
                           }
                           tagPass(passFrom, int(chain.size()), group, pass++);
                           repeatPassPlayers[group].append(vote.voter);
                       }
                   },
                   halted, prompts.refusal)) {
    } else if (linkCheck.isEmpty() &&
               bidlifeexpand::expand(
                   link, face, caster, players, chain, ask, [&](const auto &b) { expandLink(state, b, depth + 1); },
                   [&](Server_Player *winner, int bid) {
                       // BID-LIFE: the high bidder is the remembered player and the high bid is
                       // `Count$ChosenNumber` for BidSubAbility$.
                       expansionRemembered.players.append(winner);
                       expansionRemembered.playersProduced = true;
                       delayedChosenNumber = bid;
                   },
                   [&] {
                       // CR 608.2b: a bid's own target that is gone (or was never drawn) fizzles the effect at
                       // resolve; nobody is made to bid on it.
                       if (link.api != QLatin1String("BidLife") || !rules::ExpandLinkSpec(link).hasValidTgts()) {
                           return false;
                       }
                       const QList<Server_Arrow *> bidArrows = arrowsFrom(caster, card);
                       if (bidArrows.isEmpty()) {
                           return true;
                       }
                       QList<Target> bidTargets;
                       QStringList bidDropped;
                       const QString bidWhy = readLinkTargets(library, caster, card, sourcePermanent, link, bidArrows,
                                                              bidTargets, bidDropped, targetZonesOf(link), true);
                       return bidWhy.isEmpty() && bidTargets.isEmpty();
                   }(),
                   halted, prompts.refusal)) {
    } else if (linkCheck.isEmpty() &&
               secretnumberexpand::expand(
                   link, *expandFace,
                   [&] {
                       // SECRET-NUMBERS: the choosers in turn order from the caster. TargetedAndYou's player is the
                       // one an arrow of an earlier link (Expert-Level Safe's TargetOnly) names. CR 608.2b: an
                       // illegal target is left out, and the target pass fizzles a spell with no legal one.
                       const QString who = rules::ExpandLinkSpec(link).defined().trimmed();
                       secretnumberexpand::Choosers chosen{voteexpand::votersFrom(caster, players)};
                       QList<Server_Player *> &choosers = chosen.players;
                       if (who == QLatin1String("Opponent")) {
                           choosers.removeAll(caster);
                       } else if (who == QLatin1String("TargetedAndYou")) {
                           Server_Player *targeted = nullptr;
                           const QList<Server_Arrow *> arrows = arrowsFrom(caster, card);
                           for (const rules::ScriptAbility &earlier : chain) {
                               QList<Target> found;
                               QStringList dropped;
                               if (!rules::ExpandLinkSpec(earlier).hasValidTgts() || arrows.isEmpty() ||
                                   !readLinkTargets(library, caster, card, sourcePermanent, earlier, arrows, found,
                                                    dropped, targetZonesOf(earlier), true)
                                        .isEmpty()) {
                                   continue;
                               }
                               for (const Target &each : found) {
                                   targeted = each.player && !each.card ? each.player : targeted;
                               }
                           }
                           choosers.erase(
                               std::remove_if(choosers.begin(), choosers.end(),
                                              [&](Server_Player *p) { return p != caster && p != targeted; }),
                               choosers.end());
                           // The spell's only target: one arrow that names nobody now, or none because the target
                           // left. With more arrows another target may be legal, so the caster still chooses.
                           const int vanished = card->getVanishedTargets();
                           const bool lostArrow =
                               allTargetsVanished(card, arrows.size()) && !card->isOfferedTrigger() && !charmModeChosen;
                           chosen.targetsGone = !targeted && (lostArrow || (arrows.size() == 1 && vanished == 0));
                           if (!targeted && arrows.isEmpty() && !lostArrow) {
                               choosers.clear(); // no target to read yet: nobody is asked and the link refuses
                           }
                       }
                       return chosen;
                   }(),
                   chain, ask, [&](const auto &b) { expandLink(state, b, depth + 1); },
                   [&](const QList<secretnumberexpand::Pass> &passes) {
                       // Each result runs as a RepeatEach pass over its chooser, with their number written into the
                       // links that read it.
                       const QList<rules::ScriptAbility> before = chain;
                       QHash<Server_Player *, int> lifeLost; // planned by the passes so far, for `.../HalfUp` reads
                       QList<rules::ScriptAbility> others;   // any other link a pass added
                       const int group = repeatGroups++;
                       int pass = 0;
                       for (const secretnumberexpand::Pass &each : passes) {
                           const rules::RepeatEachPlan plan = voteexpand::eachVotePlan(
                               each.key, rules::secretNumberSvars(expandFace->svars, each.number));
                           if (!plan.isSupported() || plan.over != rules::RepeatEachPlan::Over::Players ||
                               plan.deferred || plan.countsDisturbedBy(before + others)) {
                               halted = true;
                               prompts.refusal = QStringLiteral(
                                   "this choice's result can't be run for each player; resolve it by hand");
                               return;
                           }
                           const int passFrom = int(chain.size());
                           for (const rules::ScriptAbility &planned :
                                plan.instantiate(each.player->getPlayerId(), [&](const QString &name) {
                                    const int value = repeatPlayerStat(each.player, name, &plan.countSvars);
                                    // The numbers lost by the earlier passes are not off the total yet (Goblin
                                    // Game).
                                    return name == QLatin1String("LifeTotal")
                                               ? qMax(0, value - lifeLost.value(each.player))
                                               : value;
                                })) {
                               const rules::ScriptAbility filled =
                                   secretnumberexpand::withChosenNumber(planned, expandFace->svars, each.number);
                               expandLink(state, filled, depth + 1);
                               if (halted) {
                                   return;
                               }
                               if (filled.api == QLatin1String("LoseLife") &&
                                   rules::ExpandLinkSpec(filled).lifeAmount().startsWith(QLatin1String("Number$"))) {
                                   lifeLost[each.player] += each.number;
                               } else {
                                   others.append(filled);
                               }
                           }
                           tagPass(passFrom, int(chain.size()), group, pass++);
                           repeatPassPlayers[group].append(each.player);
                       }
                   },
                   [&](const QList<Server_Player *> &top) {
                       expansionRemembered.players = top;
                       expansionRemembered.playersProduced = true;
                   },
                   halted, prompts.refusal)) {
    } else if (link.api == QLatin1String("ChoosePlayer") && linkCheck.isEmpty() && pickGatedOnCopy(link)) {
        // DEMONSTRATE: the pick follows an optional copy that was declined, so nobody is chosen (CR 702.144a).
    } else if (link.api == QLatin1String("ChoosePlayer") && linkCheck.isEmpty()) {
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
            for (Server_Player *p : players) {
                if (choices.opponentsOnly && p == caster) {
                    continue;
                }
                const std::optional<bool> more = serverrules::controlsMoreLandsThanYou(library, p, caster);
                if (!more) {
                    halted = true;
                    const QString reason =
                        QStringLiteral("can't read the land counts to choose a player; resolve it by hand");
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, reason,
                                           QStringLiteral("resolve"));
                    prompts.refusal = reason;
                    return;
                }
                if (*more) {
                    choosable.append(p);
                }
            }
        } else {
            // CHOICES-PLAYER: the shared player reader names the choosable players from the planning context
            // (you, each player, opponents, the ones with the most life, ...). A form it refuses stops the
            // resolve, never a shorter list.
            choosable = definedPlayers(choicesText);
            if (!definedRefusal.isEmpty()) {
                halted = true;
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                                       definedRefusal, QStringLiteral("resolve"));
                prompts.refusal = definedRefusal;
                return;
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
            const QList<Server_Player *> named = definedPlayers(chooserWord);
            if (named.size() != 1) {
                halted = true;
                const QString why =
                    definedRefusal.isEmpty()
                        ? QStringLiteral("this effect's chooser is %1; resolve it by hand").arg(chooserWord)
                        : definedRefusal;
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                       QStringLiteral("resolve"));
                prompts.refusal = why;
                return;
            }
            spec.responderId = named.first()->getPlayerId();
        }
        const bool nobodyToChoose = spec.options.isEmpty() && rules::ExpandLinkSpec(link).hasCantChooseSubAbility();
        if (nobodyToChoose) {
            choosePlayerBranch = rules::ExpandLinkSpec(link).cantChooseSubAbility().trimmed();
        } else if (spec.options.isEmpty()) {
            halted = true;
            prompts.refusal = QStringLiteral("there is no player to choose");
            return;
        } else if (rules::ExpandLinkSpec(link).hasChooseSubAbility()) {
            choosePlayerBranch = rules::ExpandLinkSpec(link).chooseSubAbility().trimmed();
        }
        if (nobodyToChoose) {
            // nobody is picked; the CantChooseSubAbility$ branch runs instead
        } else if (rules::ExpandLinkSpec(link).random().trimmed() == QLatin1String("True")) {
            // RANDOM-PICKS: the server picks one of the choosable players itself, nobody is asked.
            if (!rng) {
                halted = true;
                const QString why = QStringLiteral("can't pick a player at random; resolve it by hand");
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                       QStringLiteral("resolve"));
                prompts.refusal = why;
                return;
            }
            chosenPlayer = choosable[randompick::index(int(choosable.size()))];
        } else if (rememberedCardGate(link) && choosable.size() == 1) {
            // DEMONSTRATE: "choose an opponent" with one opponent left is no choice; nobody is asked.
            chosenPlayer = choosable.first();
        } else {
            if (!ask(spec, keys)) {
                return;
            }
            chosenPlayer = findLivePlayer(game, keys.first().mid(1).toInt());
        }
        if (!nobodyToChoose) {
            playerWasChosen = true;
            playerPickedHere = true;
        }
        if (!nobodyToChoose && rules::ExpandLinkSpec(link).rememberChosen().trimmed() == QLatin1String("True")) {
            // CHOICES-PLAYER: the chosen player joins the resolve's remembered players, so a later
            // `Choices$ Player.!IsRemembered`, `Player.IsRemembered` or `Defined$ Remembered` reads it.
            expansionRemembered.players.append(chosenPlayer);
            expansionRemembered.playersProduced = true;
        }
    } else {
        bool run = true;
        bool notAsked = false; // the "you may" was left out: the link must not happen
        // LKI-PAID: an Optional$ Sacrifice with SacValid$ asks its own "up to Amount" pick instead.
        // KW-SUSPEND: an Optional$ Play gated by ConditionCheckSVar$ asks in PlayHandler::plan, once the condition
        // is known to hold (the suspend cast is offered only when the last time counter was removed).
        // FORGET-PLAYED: a ForgetPlayed$ Play, and a conditional move of the remembered library card behind it,
        // also ask in their handlers: after the card was revealed, and only if it can be cast or moved.
        // SETSTATE-REVEAL: an Optional$ turn-up that reveals first or judges the new face asks in
        // SetStateHandler::plan, after the reveal and the face check (a declined "may" still reveals).
        const bool askedByHandler =
            link.api == QLatin1String("ChangeCombatants") || // each creature's "may reselect" is its pick
            // Clone asks "become a copy of ...?" itself once both cards are known. The exception is a card named by
            // CloneTarget$ Remembered or Imprinted: planFramedBecomer leaves the question to this prompt.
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
              // T8-601: an `Amount$ X` ("up to X") Play picks and confirms in PlayHandler::plan, once its cards
              // are known (a dig reveals them first), not in a blind "Do you want to Play?" up front.
              (rules::ExpandLinkSpec(link).hasAmount() && !rules::ExpandLinkSpec(link).amount().trimmed().isEmpty() &&
               rules::ExpandLinkSpec(link).amount().trimmed() != QLatin1String("All") &&
               !rules::ExpandLinkSpec(link).amount().trimmed().at(0).isDigit()) ||
              // PLAY-CONTROLLER: the player who casts it is the one asked, in PlayHandler::plan.
              (rules::ExpandLinkSpec(link).hasController() &&
               rules::ExpandLinkSpec(link).controller().trimmed() != QLatin1String("You")))) ||
            rules::movesRememberedFromLibraryIf(link) || rules::asksExiledCardMove(link) ||
            // T8-816: the chosen card's "may" is asked by the move itself, where it is reached and the card is chosen.
            rules::isRecordedChosenMove(link) ||
            // M374: each scrying player's own "may" is asked by the Scry handler.
            rules::scryAsksEachPlayer(link) ||
            // An Optional$ TgtChoose Discard's "may" is each discarding player's own up-to-N pick (the Discard arm).
            rules::optionalDiscardPick(link) ||
            // An Optional$ Mode$ Hand Discard of a player group: each player's own yes/no (the Discard arm).
            rules::optionalHandDiscardEach(link) ||
            // KW-CIPHER: the untargeted Haunting encode asks its own "may" once a creature to encode on is known, so
            // with no creature there is no question.
            (link.api == QLatin1String("ChangeZone") &&
             rules::ExpandLinkSpec(link).haunting().trimmed() == QLatin1String("True") &&
             !rules::ExpandLinkSpec(link).hasValidTgts() &&
             rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True"));
        // T8-371: a DealDamage whose OptionalDecider$ is the target's controller asks that player the "may".
        const bool targetControllerDecides = rules::dealDamageTargetControllerDecider(link);
        // t8-1008: an arm link of a Branch planned after a pause asks its plain "may" when the plan reaches it, once
        // the Branch's gate has been read on the live board (a false Branch asks nothing: CR 608.2c, 608.2d).
        const bool lateOptional =
            state.lateOptionalArm && linkCheck.isEmpty() && !askedByHandler && !targetControllerDecides &&
            rules::ExpandLinkSpec(link).hasNamed(rules::BranchPlan::sideKey()) && rules::lateOptionalArmForm(link);
        if (lateOptional) {
            // A declined link records its memory as known, as below (a number with no earlier one is a known 0).
            if (rules::ExpandLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True")) {
                optionalRememberAmount = true;
            }
            if (rules::ExpandLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True") ||
                rules::ExpandLinkSpec(link).rememberPut().trimmed() == QLatin1String("True") ||
                rules::ExpandLinkSpec(link).rememberCards().trimmed() == QLatin1String("True")) {
                optionalRememberCards = true;
            }
        }
        if (linkCheck.isEmpty() && !lateOptional &&
            (rules::ExpandLinkSpec(link).optional().trimmed() == QLatin1String("True") || targetControllerDecides) &&
            // G9a: a trigger's own cost is the one question ("you may pay ..."), not asked twice.
            !rules::ExpandLinkSpec(link).hasUnlessTriggerCost() &&
            !(link.api == QLatin1String("Sacrifice") && rules::ExpandLinkSpec(link).hasSacValid()) && !askedByHandler &&
            // Planeswalk and ChaosEnsues are logged no-ops without a planar deck: nothing to opt out of, so no
            // question is asked.
            link.api != QLatin1String("Planeswalk") && link.api != QLatin1String("ChaosEnsues") &&
            // GRAVE-EACH: the "may" is each pick, which can take none and is asked when the cards are known.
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
                rules::ExpandLinkSpec(link).hasConditionPresent() && !chain.isEmpty()) {
                const QString gateWhy = QStringLiteral(
                    "the copy's condition depends on an earlier step, so whether to ask can't be told up front; "
                    "do it by hand");
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, link.api, gateWhy,
                                       QStringLiteral("resolve"));
                halted = true;
                prompts.refusal = gateWhy;
                return;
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
            // t8-800: "target player searches their library ...: you may" (Auditore Ambush): the targeted player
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
                const QString earlierRefusal = definedRefusal;
                definedRefusal.clear();
                const QList<Server_Player *> copyControllers = definedPlayers(controllerParam);
                QString why = definedRefusal;
                definedRefusal = earlierRefusal;
                if (why.isEmpty() && copyControllers.size() > 1) {
                    why = QStringLiteral("this effect needs one player to decide whether to copy");
                }
                if (!why.isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, link.api, why,
                                           QStringLiteral("resolve"));
                    halted = true;
                    prompts.refusal = why;
                    return;
                }
                if (copyControllers.isEmpty()) {
                    // The named player has left the game: nobody is left to choose, so the copy is declined.
                    run = false;
                    choiceResolvedToNoOp = true;
                } else {
                    spec.responderId = copyControllers.first()->getPlayerId();
                }
            }
            if (forTargetCtrl) {
                Server_Player *responder = nullptr;
                bool nobodyTargeted = false; // an "up to one target" with no target
                // The searching link names its own player target (it is not in the chain yet).
                // T8-908: a ChangeZone that targets the card whose controller decides names that target itself too.
                const bool ownTargetController =
                    link.api == QLatin1String("ChangeZone") && rules::ExpandLinkSpec(link).hasValidTgts() &&
                    rules::ExpandLinkSpec(link).definedPlayer().trimmed() == QLatin1String("TargetedController");
                const QList<rules::ScriptAbility> targetLinks =
                    (targetSearchDecides || ownTargetController) ? QList<rules::ScriptAbility>{link} : chain;
                for (const rules::ScriptAbility &prev : targetLinks) {
                    if (!rules::ExpandLinkSpec(prev).hasValidTgts()) {
                        continue;
                    }
                    const QStringList otherZones = targetZonesOf(prev);
                    int earlyMin = 1;
                    int earlyMax = 1;
                    targetRange(prev, earlyMin, earlyMax);
                    QList<Server_Arrow *> earlyArrows = arrowsFrom(caster, card);
                    if (targetSearchDecides) {
                        // A Charm with both modes also has the other mode's arrow: only the player one is this link's.
                        earlyArrows.erase(std::remove_if(earlyArrows.begin(), earlyArrows.end(),
                                                         [](const Server_Arrow *arrow) {
                                                             return !dynamic_cast<const Server_Player *>(
                                                                 arrow->getTargetItem());
                                                         }),
                                          earlyArrows.end());
                    }
                    if (earlyArrows.isEmpty() && (card->isOfferedTrigger() || charmModeChosen)) {
                        // An offered trigger or chosen Charm mode has its targets picked at resolve, after this
                        // prompt is built, so nobody can be named to decide yet (and "up to one" must not be read
                        // as "no target"). Leave it to the players rather than skip the copy.
                        const QString pickWhy = QStringLiteral(
                            "the targets are picked as this resolves, so who decides on the copy isn't known; "
                            "do it by hand");
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), card->getName(), {}, link.api,
                                               pickWhy, QStringLiteral("resolve"));
                        halted = true;
                        prompts.refusal = pickWhy;
                        return;
                    }
                    QString why = arrowCountReason(card, prev, earlyMin, earlyMax, earlyArrows.size());
                    QList<Target> earlyTargets;
                    if (why.isEmpty()) {
                        QStringList earlyDropped;
                        why = readLinkTargets(library, caster, card, sourcePermanent, prev, earlyArrows, earlyTargets,
                                              earlyDropped, otherZones, false);
                    }
                    if (!why.isEmpty() && ownTargetController) {
                        // CR 608.2b / #4038: only a target that is gone (its arrow vanished) or became illegal fizzles
                        // the link without asking anyone. A target that was never chosen, or too many arrows, is the
                        // player's to fix: refuse so they can draw or remove arrows.
                        const bool neverChosen = earlyArrows.isEmpty() && card->getVanishedTargets() == 0;
                        const bool tooMany = earlyArrows.size() > earlyMax;
                        const bool shortNotVanished = !earlyArrows.isEmpty() && earlyArrows.size() < earlyMin &&
                                                      !vanishedCoversShortfall(card, earlyMin, earlyArrows.size());
                        if (neverChosen || tooMany || shortNotVanished) {
                            halted = true;
                            prompts.refusal = why;
                            prompts.missingTargets = neverChosen && needsDrawnTarget(prev, earlyMin);
                            return;
                        }
                        nobodyTargeted = true;
                        why.clear();
                        break;
                    }
                    if (!why.isEmpty()) {
                        halted = true;
                        prompts.refusal = why;
                        prompts.missingTargets = earlyArrows.isEmpty() && card->getVanishedTargets() == 0 &&
                                                 needsDrawnTarget(prev, earlyMin);
                        return;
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
                    choiceResolvedToNoOp = true;
                } else if (!responder) {
                    halted = true;
                    prompts.refusal = QStringLiteral("this effect needs a targeted permanent or spell's controller");
                    return;
                }
                if (nobodyTargeted) {
                    // nothing to copy for
                } else if (responder->getConceded()) {
                    run = false;
                    choiceResolvedToNoOp = true;
                    noOpPlayerTargets += targetSearchDecides ? 1 : 0;
                } else {
                    spec.responderId = responder->getPlayerId();
                }
            } else if (link.api == QLatin1String("ChangeZone") && rules::ExpandLinkSpec(link).hasValidTgts() &&
                       rules::ExpandLinkSpec(link).origin().trimmed() == QLatin1String("Library") &&
                       rules::ExpandLinkSpec(link).definedPlayer().trimmed() == QLatin1String("TriggeredPlayer") &&
                       rules::ExpandLinkSpec(link).chooser().trimmed() == QLatin1String("TriggeredPlayer")) {
                // t8-308-s2 (Oath of Lieges): the trigger's player is the searcher, so the "may" is theirs, not the
                // caster's. It is asked only when a target is legal: with none, the trigger does nothing (CR 603.3d).
                const QList<Server_Player *> searchers = definedPlayers(QStringLiteral("TriggeredPlayer"));
                if (searchers.size() != 1 || !searchers.first() || searchers.first()->getConceded()) {
                    run = false;
                    choiceResolvedToNoOp = true;
                } else {
                    const QString valid = rules::ExpandLinkSpec(link).validTgts().trimmed();
                    const rules::TargetSpec tgtSpec = rules::TargetSpec::parse(valid, true);
                    bool anyTarget = false;
                    for (Server_Player *each : players) {
                        QString why;
                        if (playerTargetLegality(tgtSpec, valid, caster, each, why, &library, card) !=
                            Legality::Illegal) {
                            anyTarget = true;
                            break;
                        }
                    }
                    if (!anyTarget) {
                        run = false;
                        choiceResolvedToNoOp = true;
                    } else {
                        spec.responderId = searchers.first()->getPlayerId();
                    }
                }
            } else if (link.api == QLatin1String("AddOrRemoveCounter") &&
                       rules::ExpandLinkSpec(link).hasDefinedPlayer()) {
                // T8-632: the DefinedPlayer$ (the triggered player) decides, so the "may" goes to them too.
                const QList<Server_Player *> deciders =
                    definedPlayers(rules::ExpandLinkSpec(link).definedPlayer().trimmed());
                if (deciders.isEmpty()) {
                    // The named player has left the game: nobody is left to choose, so the optional counter step is
                    // skipped and the rest of the chain (the sacrifice, the damage) still resolves.
                    run = false;
                    choiceResolvedToNoOp = true;
                } else if (deciders.size() != 1 || !deciders.first()) {
                    halted = true;
                    prompts.refusal = QStringLiteral("can't tell who chooses the counters; do it by hand");
                    return;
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
                optionalRememberCards = true;
            }
            if (rules::ExpandLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True")) {
                optionalRememberAmount = true;
            }
            // #2744: a condition that already fails leaves nothing to say yes to. The link stays in the chain (it
            // may hold the targets) and does nothing.
            const auto alreadyFails = [&]() {
                EffectPlanContext gateContext;
                gateContext.game = game;
                gateContext.caster = caster;
                gateContext.library = &library;
                gateContext.spell = card;
                gateContext.svars = &expandedSvars;
                gateContext.readLibraryCards = &prompts.readLibraryCards;
                gateContext.sourcePermanent = sourcePermanent;
                gateContext.players = players;
                gateContext.plannedAscend = spellAscends;
                if (card->isOfferedTrigger() && !wardOffer) {
                    gateContext.triggeredCard = card->getOfferedEventCard();
                    gateContext.triggeredSpell = card->getOfferedEventSpell();
                    gateContext.triggeredSourceSa = card->getOfferedEventSourceSa();
                }
                return guardedeffect::knownToFail(link, chain, gateContext);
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
                               ? QStringLiteral("put %1 on %2 or remove one from it").arg(counter, card->getName())
                               : QStringLiteral("put or remove %1").arg(counter);
                }
                spec = confirmPrompt(spec.responderId,
                                     QStringLiteral("Do you want to %1?").arg(desc.isEmpty() ? link.api : desc));
                if (!ask(spec, keys)) {
                    return;
                }
                run = keys.first() == QLatin1String("yes");
                if (!run) {
                    choiceResolvedToNoOp = true;
                    noOpPlayerTargets += targetSearchDecides ? 1 : 0;
                }
            }
        }
        rules::ScriptAbility toRun = link;
        if (lateOptional) {
            toRun.params.append({QStringLiteral("OptionalLateDescription"), QStringLiteral("1")});
        }
        if (link.api == QLatin1String("CopySpellAbility") && rememberedCardGate(link)) {
            // DEMONSTRATE: "if you do" the earlier optional copy. The copy is in the chain exactly when it was
            // accepted, so the gate is settled here: the link is left out when it was declined and runs ungated
            // otherwise.
            if (pickGatedOnCopy(link)) {
                run = false;
            } else {
                toRun.params.removeIf([](const QPair<QString, QString> &pair) {
                    return pair.first == QLatin1String("ConditionDefined") ||
                           pair.first == QLatin1String("ConditionPresent") ||
                           pair.first == QLatin1String("ConditionCompare");
                });
            }
        }
        rules::UnlessSpec unless = rules::UnlessSpec::parse(link, &expandedSvars);
        // UnlessPayer$ TargetedController (COUNTER-UNLESS) is asked once the targets are read, further down.
        // CR 603.4: a trigger whose intervening-if is false on resolution does nothing, so nobody is asked to pay.
        std::optional<resolvesegment::LateLink::Why> toRunLate;
        const bool lateUnless = run && !conditionLapsed && linkCheck.isEmpty() && unless.isSupported() &&
                                (unless.payer != rules::UnlessSpec::Payer::Targeted || unless.readsEarlierMemory) &&
                                (unless.readsChosenNumber || unless.pricesEarlierCard || unless.readsEarlierMemory) &&
                                state.lateUnlessAllowed;
        if (lateUnless) {
            // t8-796a: what is owed reads the number an earlier ChooseNumber link picks, which the plan only knows
            // when it reaches this link. The link stays whole, recorded as late; the plan asks the payer then.
            toRunLate = unlessPerPass ? resolvesegment::LateLink::Why::UnlessPerPass
                                      : resolvesegment::LateLink::Why::UnlessReadsPick;
        } else if (run && !conditionLapsed && linkCheck.isEmpty() && unless.isSupported() &&
                   (unless.payer != rules::UnlessSpec::Payer::Targeted || state.lateTargetedPayer)) {
            // UnlessCost$ (PROMPT-S6): the payer may pay; the effect then does not happen (UnlessSwitched$: it
            // happens only if they do). A payer who has left the game never pays.
            toRun = rules::UnlessSpec::stripped(link);
            Server_Player *singlePayer = caster;
            if (unless.payer == rules::UnlessSpec::Payer::Triggering) {
                singlePayer =
                    card->getOfferedEventPlayer() >= 0 ? findLivePlayer(game, card->getOfferedEventPlayer()) : nullptr;
            } else if (unless.payer == rules::UnlessSpec::Payer::Targeted) {
                singlePayer = state.lateTargetedPayer;
            }
            QList<Server_Player *> payers;
            if (unless.payer == rules::UnlessSpec::Payer::Any || unless.payer == rules::UnlessSpec::Payer::Defined) {
                // UnlessPayer$ Player: any player may pay, asked in turn order from the active player (rule 101.4),
                // stopping at the first who pays. L1a: a Defined payer is the players that form names, in the same
                // order (Opponent: each opponent in turn until one pays).
                // Seat order (backwards while turn order is reversed), starting at the active player's seat; a
                // player who has conceded is skipped, so the next live player in turn order is asked first.
                const QList<int> seats = game->seatsFrom(game->turn().getActivePlayer(), game->turnOrderStep());
                QList<Server_Player *> named = players;
                if (unless.payer == rules::UnlessSpec::Payer::Defined) {
                    const QString earlierRefusal = definedRefusal;
                    definedRefusal.clear();
                    named = definedPlayers(unless.payerText);
                    QString payerRefusal = definedRefusal;
                    definedRefusal = earlierRefusal;
                    if (payerRefusal.isEmpty() &&
                        rules::PlayerSpec::parse(unless.payerText).kind == rules::PlayerSpec::Kind::RememberedPlayer &&
                        rules::PlayerSpec::parse(unless.payerText).rememberedId < 0) {
                        // L1a: a RepeatEach card whose controller the server never worked out names no payer.
                        payerRefusal = QStringLiteral("can't tell who controls the card this effect is on; "
                                                      "resolve it by hand");
                    }
                    if (!payerRefusal.isEmpty()) {
                        // A payer that can't be worked out is a refusal, never a skipped question.
                        halted = true;
                        const QString reason = payerRefusal;
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api,
                                               reason, QStringLiteral("resolve"));
                        prompts.refusal = reason;
                        return;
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
            bool paid = false;
            int paidBy = -1;
            int upkeepAgeCounters = 0; // the AGE counters this upkeep's cost was charged for, planned ones included
            for (Server_Player *payer : std::as_const(payers)) {
                if (payer->getConceded()) {
                    continue;
                }
                // #2351: counted for every payer of every unless cost, whatever the pool says, so a replay names
                // the same question the same way.
                const int question = unlessQuestions++;
                // UNLESS-VARIABLE-MANA: `UnlessCost$ X` is worked out now, from the spell as it was cast.
                EffectPlanContext unlessContext;
                unlessContext.game = game;
                unlessContext.caster = caster;
                unlessContext.library = &library;
                unlessContext.spell = card;
                unlessContext.svars = &expandedSvars;
                unlessContext.remembered = &state.expansionRemembered;
                unlessContext.readLibraryCards = &prompts.readLibraryCards;
                unlessContext.sourcePermanent = sourcePermanent;
                unlessContext.triggeredCard =
                    card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventCard() : nullptr;
                unlessContext.triggeredSpell =
                    card->isOfferedTrigger() && !wardOffer ? card->getOfferedEventSpell() : nullptr;
                unlessContext.players = players;
                unlessContext.plannedAscend = spellAscends;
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
                // KW-CUMULATIVE-UPKEEP: counters of the type on the source now, plus those earlier links of this
                // resolve put on it (the age counter goes on first, and counts, after counter replacements).
                int perCounterTimes = 0;
                // CR 608.2b / 400.7: a source that has left the battlefield (or came back as a new object) is no
                // longer the permanent the upkeep was charged for. It has no age counters to charge for, so the cost
                // owes nothing and the part that would act on it does nothing; the ability still resolves.
                if (!unless.perCounter.isEmpty() && sourcePermanent) {
                    const int counterId = sourcePermanent->counterIdForType(unless.perCounter);
                    perCounterTimes = counterId >= 0 ? sourcePermanent->getCounter(counterId) : 0;
                    Server_Player *sourceController =
                        sourcePermanent->getZone()
                            ? qobject_cast<Server_Player *>(sourcePermanent->getZone()->getPlayer())
                            : nullptr;
                    if (!sourceController) {
                        sourceController = caster;
                    }
                    for (const rules::ScriptAbility &earlier : std::as_const(chain)) {
                        if (earlier.api == QLatin1String("PutCounter") &&
                            rules::ExpandLinkSpec(earlier).defined(QStringLiteral("Self")).trimmed() ==
                                QLatin1String("Self") &&
                            Server_Card::normalizeCounterType(rules::ExpandLinkSpec(earlier).counterType()) ==
                                Server_Card::normalizeCounterType(unless.perCounter)) {
                            if (counterId < 0) {
                                halted = true;
                                const QString reason =
                                    QStringLiteral("%1 can't hold another kind of counter (%2); resolve it by hand")
                                        .arg(nameOf(sourcePermanent), unless.perCounter);
                                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                                       earlier.api, reason, QStringLiteral("resolve"));
                                prompts.refusal = reason;
                                return;
                            }
                            if (const effectsupport::EventGateResult gate = effectsupport::counterGate(
                                    game, library, players,
                                    effectsupport::CounterPlacement::onCard(
                                        sourcePermanent, sourceController,
                                        rules::ExpandLinkSpec(earlier).counterType().trimmed(), caster, card),
                                    nameOf(card), earlier.api);
                                !gate.allowed()) {
                                halted = true;
                                prompts.refusal = gate.reason;
                                return;
                            }
                            const auto rawAdded = effectsupport::readCount(earlier, QStringLiteral("CounterNum"),
                                                                           unlessContext, QStringLiteral("1"));
                            if (!rawAdded) {
                                halted = true;
                                const QString reason =
                                    QStringLiteral("this effect has no counter amount the server can read");
                                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                                       earlier.api, reason, QStringLiteral("resolve"));
                                prompts.refusal = reason;
                                return;
                            }
                            const int landing = effectsupport::replacedCounterCount(
                                library, players, sourcePermanent, sourceController,
                                rules::ExpandLinkSpec(earlier).counterType().trimmed(), *rawAdded, caster);
                            perCounterTimes += qMax(0, landing);
                        }
                    }
                    upkeepAgeCounters = perCounterTimes;
                }
                // G9c: an amount named by an SVar (`PayLife<X>`, `Sac<X/Creature>`) is worked out now. A free X
                // (`Count$xPaid`) is asked below, once the payer has said they pay, up to what they can pay.
                bool askedBefore = false;
                // Asked while the pool was short, so takeUnlessMana may re-ask for mana.
                bool askedWithShortMana = false;
                int waterbendTaps = 0; // t8-1037: permanents the payer taps toward a Waterbend cost
                bool amountsKnown = true;
                // t8-796b: energy an earlier link of this chain gives (or takes from) the caster is already held when
                // PayEnergy is judged, though the counters are only put on once the chain has been planned.
                int plannedEnergy = state.plannedEnergyBase;
                if (payer == caster) {
                    for (const rules::ScriptAbility &earlier : std::as_const(chain)) {
                        if (earlier.api != QLatin1String("PutCounter") ||
                            rules::playerCounterName(rules::ExpandLinkSpec(earlier).counterType()) !=
                                QLatin1String("energy") ||
                            rules::ExpandLinkSpec(earlier).hasValidTgts() ||
                            rules::ExpandLinkSpec(earlier).defined().trimmed() != QLatin1String("You") ||
                            std::any_of(earlier.params.cbegin(), earlier.params.cend(), [](const auto &pair) {
                                return pair.first.startsWith(QLatin1String("Condition"));
                            })) {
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
                                library, players, caster, QStringLiteral("energy"), amount, caster);
                        }
                    }
                }
                const auto isFreeX = [&](const rules::CostPart &each) {
                    return rules::UnlessSpec::isVariableAmount(each) && each.amountText == unless.xText;
                };
                const auto resolveAmount = [&](rules::CostPart &each) {
                    int amount = 0;
                    if (each.kind == QLatin1String("LifeTotalHalfUp")) {
                        // t8-317: half the payer's life, rounded up, worked out now for this payer.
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
                    // S3a1: a life cost per counter (`PayLife<N>`) is owed once for each counter; none owes
                    // nothing.
                    const QString where = unless.part.description.section(QLatin1Char('/'), 0, 0);
                    if (unless.part.kind == QLatin1String("GainControl") ||
                        (unless.part.kind == QLatin1String("AddCounter") && !where.isEmpty() &&
                         where != QLatin1String("CARDNAME"))) {
                        // t8-644: each counter is its own pick of a permanent (paymentLinks repeats them).
                        unless.repeatPayments = perCounterTimes;
                    } else {
                        unless.part.amount = qMax(0, unless.part.amount) * perCounterTimes;
                    }
                }
                // t8-1037: `Waterbend<N>`: each untapped artifact or creature the payer controls pays {1} of the cost,
                // the rest is paid from the pool. The payer says pay, then how many to tap (when that is a choice);
                // a Tap link picks them and the owed mana is lowered by that many.
                if (amountsKnown && unless.waterbend > 0) {
                    if (!unlessPoolLeft.contains(payer->getPlayerId())) {
                        unlessPoolLeft.insert(payer->getPlayerId(), CostPayer::poolOf(payer));
                    }
                    const rules::ManaPool &pool = unlessPoolLeft[payer->getPlayerId()];
                    const rules::ValidSelector tappable =
                        rules::ValidSelector::parse(QStringLiteral("Artifact,Creature"));
                    int available = 0;
                    for (const Server_Card *each : serverrules::permanentsOf(payer)) {
                        if (!each->getTapped() &&
                            tappable.matches(serverrules::factsOf(library, each, true)) != rules::Match::No) {
                            ++available;
                        }
                    }
                    const int most = qMin(unless.waterbend, available);
                    int least = -1;
                    for (int taps = 0; taps <= most && least < 0; ++taps) {
                        if (taps == unless.waterbend ||
                            unlessManaCovers(rules::Cost::parse(QString::number(unless.waterbend - taps)), pool,
                                             unlessConv(payer, library))) {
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
                        if (!each->getTapped() && landOrArtifactCreature.matches(
                                                      serverrules::factsOf(library, each, true)) != rules::Match::No) {
                            ++untappedPayables;
                            const rules::ValidSelector landOrArtifact =
                                rules::ValidSelector::parse(QStringLiteral("Land,Artifact"));
                            if (landOrArtifact.matches(serverrules::factsOf(library, each, true)) != rules::Match::No) {
                                hasUntappedLandOrArtifact = true;
                            }
                        }
                    }
                    // Ask whenever any untapped land or artifact exists (it may produce mana), or the old count covers
                    // the cost.
                    if (least < 0 && !hasUntappedLandOrArtifact && untappedPayables + pool.total() < unless.waterbend) {
                        keys = QStringList{QStringLiteral(
                            "decline")}; // too few untapped permanents and too little mana to pay: not asked
                    } else {
                        askedShort = least < 0;
                        if (least < 0) {
                            least = most; // assume we tap all available permanents when asking
                        }
                        const QString raw = rules::ExpandLinkSpec(link).unlessCost().trimmed();
                        PromptSpec whole = twoOptionPrompt(
                            PromptSpec::UnlessPay, payer->getPlayerId(),
                            QStringLiteral("Pay %1, or the effect of %2 happens?").arg(raw, nameOf(card)),
                            QStringLiteral("pay"), QStringLiteral("decline"), QStringLiteral("Pay %1").arg(raw),
                            QStringLiteral("Don't pay"));
                        if (askedShort) {
                            // Short pool: the one question is asked later, with the tap-your-mana-first notice, so
                            // a decline is final and a Pay answer is not stored for a later, different question.
                            keys = QStringList{QStringLiteral("pay")};
                        } else if (!ask(whole, keys)) {
                            return;
                        }
                        if (!askedShort && !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
                            return; // answers left over from a plan where the pool was short: the last one decides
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
                                              .arg(raw, nameOf(card));
                            PromptOption option;
                            option.key = QStringLiteral("x");
                            option.label = QStringLiteral("Permanents");
                            option.max = most;
                            option.suggested = least;
                            number.options.append(option);
                            QStringList amounts;
                            if (!ask(number, amounts)) {
                                return;
                            }
                            waterbendTaps = qBound(least, amounts.isEmpty() ? least : amounts.first().toInt(), most);
                        }
                    }
                    // Asked while the pool is short: let takeUnlessMana ask again, so Pay with untapped mana is not a
                    // decline.
                    askedBefore = !askedShort;
                }
                if (amountsKnown && !unless.xText.isEmpty()) {
                    if (!unlessPoolLeft.contains(payer->getPlayerId())) {
                        unlessPoolLeft.insert(payer->getPlayerId(), CostPayer::poolOf(payer));
                    }
                    const rules::ManaPool &pool = unlessPoolLeft[payer->getPlayerId()];
                    const rules::ManaConversion conversion = unlessConv(payer, library);
                    // The floating pool bounds how much X (or how many repeats) can be paid now, before the payer
                    // taps sources. A short pool must not decline the cost unasked (#4238): the retry question below
                    // lets them tap mana first, and only a payer with nothing that could pay is declined.
                    const bool poolBoundsX = unless.variable || unless.manaX || unless.manaTimes;
                    int capacity = INT_MAX;
                    int poolCapacity = INT_MAX;
                    if (unless.variable) {
                        poolCapacity = qMin(poolCapacity, pool.total());
                    }
                    for (const rules::CostPart &each : unless.allParts()) {
                        if (isFreeX(each)) {
                            capacity = qMin(capacity, unlessPartCapacity(each, library, payer, caster, sourcePermanent,
                                                                         offerEvent, plannedEnergy));
                        }
                    }
                    if (unless.manaX) {
                        // t6-cost-trigger: an X mana shard is generic, so the pool bounds the announced X. The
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
                        // t8-721: the announced count is bounded by what the pool can pay for that many units
                        // (and by `AnnounceMax$`), chosen the way the payment below chooses.
                        int low = 0;
                        int high = unless.timesMax >= 0 ? unless.timesMax : pool.total();
                        while (low < high) {
                            const int middle = (low + high + 1) / 2;
                            if (!unlessChosenSpend(rules::Cost().plus(unless.cost, middle), pool, conversion)
                                     .isEmpty()) {
                                low = middle;
                            } else {
                                high = middle - 1;
                            }
                        }
                        poolCapacity = qMin(poolCapacity, low);
                    }
                    capacity = qMin(capacity, poolCapacity);
                    const QString raw = rules::ExpandLinkSpec(link).unlessCost().trimmed();
                    bool othersPayable = unlessPartPayable(unless, library, payer, caster, sourcePermanent, offerEvent,
                                                           plannedEnergy, unlessGraveTaken.value(payer->getPlayerId()));
                    const bool shortPool = (unless.hasMana && !unlessManaCovers(unless.cost, pool, conversion)) ||
                                           (poolBoundsX && poolCapacity < 1);
                    if (shortPool) {
                        // #4238: a short floating pool does not mean the payer can't pay; they may tap sources
                        // first. Ask them like the plain mana-only UnlessCost, declining only when nothing they
                        // control could pay.
                        othersPayable = othersPayable && unlessPayerMightPayMana(payer, library);
                    }
                    if (!othersPayable || (capacity < 1 && !(shortPool && poolBoundsX))) {
                        keys = QStringList{QStringLiteral("decline")}; // nothing can be paid: nothing asked
                    } else {
                        PromptSpec whole = twoOptionPrompt(
                            PromptSpec::UnlessPay, payer->getPlayerId(),
                            unless.switched
                                ? QStringLiteral("Pay %1 to get the effect of %2?").arg(raw, nameOf(card))
                                : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(raw, nameOf(card)),
                            QStringLiteral("pay"), QStringLiteral("decline"), QStringLiteral("Pay %1").arg(raw),
                            QStringLiteral("Don't pay"));
                        if (unless.mandatory) {
                            keys = QStringList{QStringLiteral("pay")}; // G9b: a payable Mandatory cost isn't asked
                        } else if (!ask(whole, keys)) {
                            return;
                        }
                        if (capacity < 1) {
                            // #4238: the pool cannot pay even the smallest announced amount, but the payer controls
                            // something that could produce mana. Ask them to tap it first, then pay again (or
                            // decline), like the plain mana-only UnlessCost's retry question. A plan that already
                            // has enough mana takes the leftover answer below instead.
                            if (keys.first() == QLatin1String("pay")) {
                                PromptSpec retry = whole;
                                const QString repay = unlessRetryKey(true, question, payer->getPlayerId());
                                const QString redecline = unlessRetryKey(false, question, payer->getPlayerId());
                                retry.options = {{repay, QStringLiteral("Pay %1").arg(raw)},
                                                 {redecline, QStringLiteral("Don't pay")}};
                                retry.text = QStringLiteral("Not enough mana is floating to pay %1; tap your mana "
                                                            "first, then pay again, or decline.")
                                                 .arg(raw);
                                for (;;) {
                                    QStringList retryKeys;
                                    if (!ask(retry, retryKeys)) {
                                        return;
                                    }
                                    keys = QStringList{retryKeys.first() == repay ? QStringLiteral("pay")
                                                                                  : QStringLiteral("decline")};
                                    if (keys.first() != QLatin1String("pay")) {
                                        break;
                                    }
                                    // Still nothing can be paid from the pool on this plan: ask again.
                                }
                            }
                        } else {
                            if (keys.first() == QLatin1String("pay") &&
                                !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
                                return; // a tap-first answer from an earlier plan decides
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
                                              .arg(raw, nameOf(card))
                                              .arg(capacity)
                                        : QStringLiteral("Choose X for %1 (at most %2)")
                                              .arg(nameOf(card))
                                              .arg(capacity);
                                PromptOption option;
                                option.key = QStringLiteral("x");
                                option.label = QStringLiteral("X");
                                option.max = capacity;
                                option.suggested = 0;
                                number.options.append(option);
                                QStringList amounts;
                                if (!ask(number, amounts)) {
                                    return;
                                }
                                const int chosen = amounts.isEmpty() ? 0 : qBound(0, amounts.first().toInt(), capacity);
                                card->setXPaid(chosen);
                                bool all = resolveAmount(unless.part);
                                for (rules::CostPart &each : unless.extraParts) {
                                    all = all && resolveAmount(each);
                                }
                                amountsKnown = all;
                            }
                            askedWithShortMana = shortPool && keys.first() == QLatin1String("pay");
                            if (!shortPool && !state.takeLeftoverRetryAnswers(whole, raw, payer, question, keys)) {
                                return; // a re-ask answer from a plan where the pool was short decides
                            }
                        }
                    }
                    askedBefore = true;
                }
                if (amountsKnown && !(askedBefore && keys.first() == QLatin1String("decline")) &&
                    !unlessOwed(unless, rules::ExpandLinkSpec(link).unlessCost().trimmed(), unlessContext, owedCost,
                                costText, owedFree, perCounterTimes, &owedUnpayable, &hiddenPrice)) {
                    amountsKnown = false;
                }
                if (unless.waterbend > 0 && askedBefore && amountsKnown) {
                    const int rest = unless.waterbend - waterbendTaps;
                    owedCost = rest > 0 ? rules::Cost::parse(QString::number(rest)) : rules::Cost();
                    owedFree = rest <= 0;
                    costText = QStringLiteral("Waterbend<%1>").arg(unless.waterbend);
                }
                if (!amountsKnown) {
                    halted = true;
                    const QString reason = QStringLiteral("can't work out what the payer owes (UnlessCost$ %1); "
                                                          "resolve it by hand")
                                               .arg(rules::ExpandLinkSpec(link).unlessCost().trimmed());
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, reason,
                                           QStringLiteral("resolve"));
                    prompts.refusal = reason;
                    return;
                }
                QString askText;
                if (link.api == QLatin1String("Counter") &&
                    (state.lateTargetedTargetCard || state.lateTargetedTargetPlayer)) {
                    // A late counter-unless names the spell whose controller is asked (not the card doing the
                    // countering).
                    const QString what = state.lateTargetedTargetCard ? nameOf(state.lateTargetedTargetCard)
                                                                      : state.lateTargetedTargetPlayer->getPlayerName();
                    askText =
                        unless.switched
                            ? QStringLiteral("Pay %1 to have %2 countered (%3)?").arg(costText, what, nameOf(card))
                            : QStringLiteral("Pay %1, or %2 is countered (%3)?").arg(costText, what, nameOf(card));
                } else {
                    askText = unless.switched
                                  ? QStringLiteral("Pay %1 to get the effect of %2?").arg(costText, nameOf(card))
                                  : QStringLiteral("Pay %1, or the effect of %2 happens?").arg(costText, nameOf(card));
                }
                PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, payer->getPlayerId(), askText,
                                                  QStringLiteral("pay"), QStringLiteral("decline"),
                                                  QStringLiteral("Pay %1").arg(costText), QStringLiteral("Don't pay"));
                spec.hidesAmounts = hiddenPrice; // a card still in hand prices it: only the payer reads the cost
                if (askedBefore) {
                    // G9c: a free X was asked above; keys hold the answer.
                } else if (owedUnpayable) {
                    keys = QStringList{QStringLiteral("decline")}; // the priced card has no cost: nothing to pay or ask
                } else if (owedFree || (unless.hasPart && !unless.hasMana && unless.paymentLinks().isEmpty() &&
                                        !unlessPricesOwnMana(unless))) {
                    keys = QStringList{QStringLiteral("pay")}; // nothing is owed: no question, the payer has paid
                    owedFree = true;
                } else if (!unlessPartPayable(unless, library, payer, caster, sourcePermanent, offerEvent,
                                              plannedEnergy, unlessGraveTaken.value(payer->getPlayerId())) ||
                           (unless.hasPart && unless.hasMana &&
                            unlessManaUnpayable(owedCost, payer,
                                                unlessPoolLeft.contains(payer->getPlayerId())
                                                    ? unlessPoolLeft[payer->getPlayerId()]
                                                    : CostPayer::poolOf(payer),
                                                unlessConv(payer, library), library))) {
                    recordTriggeredSourceGap(unless, payer);
                    keys = QStringList{QStringLiteral("decline")}; // UNLESS-COSTS: they can't pay; nothing asked
                } else if (unless.mandatory) {
                    keys = QStringList{QStringLiteral("pay")}; // G9b: `Mandatory <part>` that can be paid is paid
                } else if (!ask(spec, keys)) {
                    return;
                }
                paid = keys.first() == QLatin1String("pay");
                if (paid && !owedFree) {
                    if (!takeUnlessMana(spec, owedCost, costText, payer, question, !askedBefore || askedWithShortMana,
                                        keys, paid)) {
                        return;
                    }
                }
                if (paid) {
                    if (paid && waterbendTaps > 0) {
                        // t8-1037: the permanents tapped to waterbend are picked and tapped through the Tap link, so
                        // undo untaps them with the rest of the resolve.
                        chain.append(rules::TapLink{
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
            if (rules::ExpandLinkSpec(link).hasCumulativeUpkeep() && sourcePermanent &&
                game->getAutomateCardEffects()) {
                // KW-CUMULATIVE-UPKEEP: the expanded upkeep link was answered (paid, declined, or a cost that
                // can't be paid, which counts as declined). Noted before a declined upkeep sacrifices the source,
                // so the offer keeps its last-known facts and AGE counters; a source that is gone by then is
                // matched through the leaver watcher. The mana is what this payment spent.
                TriggerEvent upkeepEvent;
                upkeepEvent.kind = rules::TriggerSpec::Event::PayCumulativeUpkeep;
                upkeepEvent.subject = sourcePermanent;
                upkeepEvent.subjectZoneChanges = sourcePermanent->getZoneChanges();
                serverrules::applyPublicIdentity(upkeepEvent, sourcePermanent);
                upkeepEvent.controllerId = paidBy >= 0        ? paidBy
                                           : payers.isEmpty() ? caster->getPlayerId()
                                                              : payers.first()->getPlayerId();
                upkeepEvent.turnPlayerId = game->turn().getActivePlayer();
                upkeepEvent.upkeepPaid = paid;
                upkeepEvent.facts = factsOf(library, sourcePermanent, true, true);
                if (upkeepEvent.facts.countersKnown && upkeepAgeCounters > 0) {
                    // This upkeep's age counter is planned, not on the permanent yet: the unless cost already
                    // counted it, and a Paid$ False trigger reads the counters as last known after the sacrifice.
                    upkeepEvent.facts.counters.insert(QStringLiteral("AGE"), upkeepAgeCounters);
                }
                // #4646: noted when the plan commits (still before the steps run, so before the sacrifice).
                state.deferredNotes.append(
                    {[game, upkeepEvent](GameEventStorage &) { game->noteTriggerEvent(upkeepEvent); },
                     /*keepOnFizzle=*/false});
            }
            // #4121: only a chain that names the sacrificed card remembers it. Any other reads `Remembered` as its own
            // cards (Living Lore's exiled card), and the sacrificed one is none of them.
            const bool remembersSacrificed = unless.switched && chainNamesSacrificed(link, expandFace->svars);
            if (paid && unless.hasPart) {
                // UNLESS-COSTS: each part is paid through its own effect link, first; G9c: all of them, so the
                // whole cost is undone as one unit with the effect. L1a: a payer other than the caster is named by
                // id, the one form every payment link reads, so they pick and pay only their own cards (#2783).
                const int named = unless.payer == rules::UnlessSpec::Payer::You ? -1 : paidBy;
                for (const rules::CostPart &each : unless.allParts()) {
                    if (each.kind == QLatin1String("ExileFromGrave") && each.amount >= 1) {
                        unlessGraveTaken[paidBy] += each.amount;
                    }
                }
                // t8-838: a Forage cost is one of two payments; with both possible the payer picks.
                rules::UnlessSpec::ForageChoice forage = rules::UnlessSpec::ForageChoice::SacrificeFood;
                if (unless.hasForage()) {
                    const ForageOptions options = forageOptionsOf(library, caster, sourcePermanent);
                    if (options.food && options.exileThree) {
                        const PromptSpec which = twoOptionPrompt(
                            PromptSpec::PickMode, caster->getPlayerId(),
                            QStringLiteral("Forage: sacrifice a Food, or exile three cards from your graveyard?"),
                            QStringLiteral("food"), QStringLiteral("exile"), QStringLiteral("Sacrifice a Food"),
                            QStringLiteral("Exile three cards from your graveyard"));
                        QStringList picked;
                        if (!ask(which, picked)) {
                            return;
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
                        // t8-319: a coin flipped as payment is rolled and announced like any flip, now.
                        expandLink(state, payment, depth + 1);
                        if (halted) {
                            return;
                        }
                        continue;
                    }
                    rules::ScriptAbility paidLink = payment;
                    if (remembersSacrificed && payment.api == QLatin1String("Sacrifice")) {
                        // T8-935: the card sacrificed to pay a switched unless is the `Sacrificed` card of the links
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
                    chain.append(paidLink);
                }
            }
            run = unless.switched ? paid : !paid;
            if (remembersSacrificed && unless.hasPart && unless.part.kind == QLatin1String("Sac")) {
                // T8-935: paid or declined, the sacrificed card is known afterwards (none when declined).
                optionalRememberCards = true;
            }
            if (!run) {
                choiceResolvedToNoOp = true;
                unlessRememberDamaged =
                    unlessRememberDamaged ||
                    rules::ExpandLinkSpec(link).rememberDamaged().trimmed() == QLatin1String("True");
                stopChain = unless.stopsChain;
            }
            // S3a2: UnlessResolveSubs$ WhenPaid / WhenNotPaid: the SubAbility$ links follow only that answer.
            stopChain = stopChain || !unless.subsRunWhen(paid);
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
                notAsked && std::any_of(chain.cbegin(), chain.cend(), [](const rules::ScriptAbility &earlier) {
                    return !rules::linkfacts::Writes::isNeutral(earlier.api);
                });
            if (toRunLate) {
                resolvesegment::setLateLink(state.lateLinks, int(chain.size()), *toRunLate);
            }
            chain.append(mayTurnTrue ? guardedeffect::neverHappening(toRun) : toRun);
            // EXCESS-DAMAGE: the links after this one read the SVar it stores its excess damage in.
            if (rules::ExpandLinkSpec(toRun).hasExcessSVar()) {
                producedSvars.insert(rules::ExpandLinkSpec(toRun).excessSVar().trimmed(), QStringLiteral("Number$0"));
            }
            if (rules::ExpandLinkSpec(toRun).hasValidTgts()) {
                expandedHasTarget = true;
            }
        }
    }
    if (!stopChain) {
        const int owner = int(chain.size()) - 1;
        const int firstSub = int(chain.size());
        if (!choosePlayerBranch.isEmpty() && !halted) {
            const rules::ScriptAbility branch =
                rules::ScriptAbility::parse(expandFace->svars.value(choosePlayerBranch));
            if (branch.isValid()) {
                expandLink(state, branch, depth + 1);
            } else {
                skippedWarnings.append(QStringLiteral("unparsed SubAbility %1").arg(choosePlayerBranch));
            }
        }
        followSubAbility(link);
        if (deferSubs && chain.size() > firstSub) {
            unlessSubRanges.append({owner, firstSub, int(chain.size()) - firstSub});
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
