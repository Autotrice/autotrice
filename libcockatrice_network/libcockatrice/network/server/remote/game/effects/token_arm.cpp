#include "../effect_support_counter_mill.h"
#include "../effect_support_token_planner.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/link_specs/token_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace resolveinternal;

namespace resolvearms
{

/// A Token link: plans its CreateTokens steps and their enter plans. @p outcome is Return when the returned string
/// (possibly empty: a prompt is pending) leaves the resolve.
QString planTokenArm(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     bool countsTargetedPlayers,
                     TokenArmState &state,
                     int linkIndex,
                     ArmOutcome &outcome)
{
    const rules::TokenLinkSpec linkSpec{link};
    const rules::CardScriptLibrary &library = arm.library;
    Server_Card *card = arm.card;
    Server_Player *caster = arm.caster;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    const QList<Server_Player *> &players = arm.players;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    Server_Game *game = handlerContext.game;
    const std::function<bool(const PromptSpec &, QStringList &)> &ask = arm.ask;
    PromptCursor &prompts = arm.prompts;
    RememberedCards &remembered = arm.remembered;
    int &tokensPlanned = *handlerContext.tokensPlanned;
    int &nextTokenGroup = *handlerContext.nextTokenGroup;
    QList<rules::CardFacts> &plannedTokenFacts = *handlerContext.plannedTokenFacts;
    QList<Step> &steps = arm.steps;
    Server_Player *const targetedController = handlerContext.targetedController;
    outcome = ArmOutcome::Continue;
    const int baseTokensPlanned = tokensPlanned;
    effectsupport::TokenPlan tokenPlan;
    tokenPlan.total = tokensPlanned;
    EffectPlanContext tokenContext = handlerContext;
    tokenContext.targetedPlayersUnion = countsTargetedPlayers;
    if (const QString reason = effectsupport::planTokens(library, link, tokenPlan, &tokenContext, true);
        !reason.isEmpty()) {
        outcome = ArmOutcome::Return;
        return reason;
    }
    if (!tokenPlan.counterType.isEmpty() && tokenPlan.counterAmount > 0) {
        // TOKEN-COUNTERS: the counters land as the token is made; a counter line the server can't read
        // could apply to it, so refuse rather than put the wrong number (as the copy handler does).
        if (const Server_Card *replacer =
                effectsupport::counterBlocker(library, players,
                                              effectsupport::CounterPlacement::onNewPermanent(
                                                  nullptr, tokenPlan.counterType, nullptr, handlerContext.spell))) {
            outcome = ArmOutcome::Return;
            return QStringLiteral("%1 changes how counters are put on permanents; create the tokens by hand")
                .arg(effecthandlers::nameOf(replacer));
        }
    }
    if (tokenPlan.owner.kind == rules::PlayerSpec::Kind::TargetedController && !targetedController) {
        outcome = ArmOutcome::Return;
        return QStringLiteral("this effect needs a targeted permanent or spell's controller");
    }
    QList<Server_Player *> tokenOwners;
    if (const QString ownerRefusal = definedresolver::resolvePlayers(tokenPlan.owner, handlerContext, tokenOwners);
        !ownerRefusal.isEmpty()) {
        outcome = ArmOutcome::Return;
        return ownerRefusal;
    }
    if (tokenPlan.owner.kind == rules::PlayerSpec::Kind::TargetedAndYou && !handlerContext.targetPlayer) {
        outcome = ArmOutcome::Return;
        return QStringLiteral("the targeted player is not here; create the tokens by hand");
    }
    if (tokenPlan.owner.kind == rules::PlayerSpec::Kind::TargetedPlayer && tokenOwners.isEmpty()) {
        outcome = ArmOutcome::Return;
        return QStringLiteral("the targeted player is not here; create the tokens by hand");
    }
    if (tokenPlan.owner.kind == rules::PlayerSpec::Kind::Promised && tokenOwners.isEmpty()) {
        outcome = ArmOutcome::Return;
        return QStringLiteral("the player the gift was promised to is gone; resolve it by hand");
    }
    if (tokenPlan.owner.kind == rules::PlayerSpec::Kind::TriggeredCardController && tokenOwners.isEmpty()) {
        outcome = ArmOutcome::Return;
        return QStringLiteral(
            "the event card's controller is not known or has left the game; create the tokens by hand");
    }
    // IMPRINT-TOKENS: the made tokens go onto the source permanent, where a later link reads them as
    // `Defined$ Imprinted`. Only a permanent on the battlefield can hold them.
    const bool imprintTokens = linkSpec.imprintTokens().trimmed() == QLatin1String("True");
    if (imprintTokens && (!sourcePermanent || !sourcePermanent->getZone() ||
                          sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                               QStringLiteral("the source of the imprint is not on the battlefield"),
                               QStringLiteral("resolve"));
        outcome = ArmOutcome::Return;
        return QStringLiteral("the source of the imprint is not on the battlefield; resolve it by hand");
    }
    // TokenRemembered$ ExiledCards: the cards the cost's payment link exiled earlier in this plan. Without
    // them (a cost paid by hand, or no payment link) the tokens would remember nothing: stay manual.
    QList<Server_Card *> exiledForTokens;
    if (tokenPlan.rememberExiled) {
        exiledForTokens = remembered.cards;
        if (exiledForTokens.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                                   QStringLiteral("the cards the cost exiled are not known"),
                                   QStringLiteral("resolve"));
            outcome = ArmOutcome::Return;
            return QStringLiteral("the cards the cost exiled are not known; create the tokens by hand");
        }
        // They are the token's memory, not this resolve's.
        remembered.cards.clear();
    }
    // TOKEN-REMEMBER-SOURCE: the token keeps the permanent that made it as its memory, for its own static
    // (`Remembered$CardCounters.<KIND>`). Only a permanent on the battlefield can be read back there.
    const bool rememberSource = tokenPlan.rememberSource;
    if (rememberSource && (!sourcePermanent || !sourcePermanent->getZone() ||
                           sourcePermanent->getZone()->getName() != QLatin1String(ZoneNames::TABLE))) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                               QStringLiteral("the source of the token's memory is not on the battlefield"),
                               QStringLiteral("resolve"));
        outcome = ArmOutcome::Return;
        return QStringLiteral("the source of the token's memory is not on the battlefield; create the tokens by hand");
    }
    // AddTriggersFrom$ ExiledCards: whose triggered abilities the tokens get, read off the cards the cost
    // exiled. A cost paid by hand leaves nothing to read.
    QList<QPair<QString, QString>> gainedTriggers;
    if (tokenPlan.addTriggersFromExiled) {
        const QList<RememberedObject> exiled = card ? card->getPaidExiledObjects() : QList<RememberedObject>();
        if (exiled.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                                   QStringLiteral("the cards the cost exiled are not known"),
                                   QStringLiteral("resolve"));
            outcome = ArmOutcome::Return;
            return QStringLiteral("the cards the cost exiled are not known; create the tokens by hand");
        }
        for (const RememberedObject &object : exiled) {
            // CR 400.7: a card that left exile since the cost is a new object, no longer an exiled card.
            if (!serverrules::rememberedObjectPresent(game, object)) {
                continue;
            }
            const rules::CardFace *face = object.object ? serverrules::faceOf(library, object.card) : nullptr;
            if (!face) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {},
                                       link.api, QStringLiteral("an exiled card's abilities are not known"),
                                       QStringLiteral("resolve"));
                outcome = ArmOutcome::Return;
                return QStringLiteral("an exiled card's abilities are not known; create the tokens by hand");
            }
            for (int i = 0; i < face->triggers.size(); ++i) {
                const rules::ScriptAbility &line = face->triggers.at(i);
                const QStringList zones = rules::triggerZoneNames(line);
                if (!zones.isEmpty() && !zones.contains(QLatin1String("Battlefield"))) {
                    continue; // works only elsewhere, so it does nothing on a token
                }
                if (!rules::checkTriggerLine(*face, line).isEmpty()) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {},
                                           link.api, QStringLiteral("a gained trigger can't be run"),
                                           QStringLiteral("resolve"));
                    outcome = ArmOutcome::Return;
                    return QStringLiteral(
                        "an exiled card has a trigger the server can't run; create the tokens by hand");
                }
                gainedTriggers.append({face->name, QStringLiteral("#T%1").arg(i)});
            }
        }
    }
    // TokenTypes$ ChosenType / TokenColors$ ChosenColor: the host's own choice, read now. With none made (or an
    // unreadable colour) the token would be the wrong thing, so the link stays manual.
    QString chosenTokenType;
    QString chosenTokenColor;
    if (tokenPlan.chosenType) {
        chosenTokenType = sourcePermanent ? sourcePermanent->getChosenType().trimmed() : QString();
        if (chosenTokenType.isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                                   QStringLiteral("the source has no chosen creature type"), QStringLiteral("resolve"));
            outcome = ArmOutcome::Return;
            return QStringLiteral("the source has no chosen creature type; create the tokens by hand");
        }
    }
    if (tokenPlan.chosenColor) {
        const QString stored = sourcePermanent ? sourcePermanent->getChosenColor().trimmed() : QString();
        QStringList found;
        bool readable = !stored.isEmpty();
        for (const QString &part : rules::splitTrimmed(stored, QLatin1Char(','), Qt::KeepEmptyParts)) {
            const int color = static_cast<int>(rules::wubrgLowerNames().indexOf(part.toLower()));
            const QString letter = color < 0 ? QString() : rules::wubrgLowerLetters().mid(color, 1);
            readable = readable && !letter.isEmpty();
            if (!letter.isEmpty() && !found.contains(letter)) {
                found.append(letter);
            }
        }
        if (!readable) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {}, link.api,
                                   QStringLiteral("the source has no readable chosen colour"),
                                   QStringLiteral("resolve"));
            outcome = ArmOutcome::Return;
            return QStringLiteral("the source has no readable chosen colour; create the tokens by hand");
        }
        chosenTokenColor = found.size() == 1 ? found.first() : QStringLiteral("m");
    }
    int batchSum = 0;
    for (const auto &made : tokenPlan.tokens) {
        batchSum += made.second;
    }
    int runningTotal = baseTokensPlanned;
    QList<PreMoveEnterItem> tokenEnterItems;
    int createStepCount = 0;
    for (Server_Player *plannedOwner : tokenOwners) {
        effectsupport::TokenPlan perOwnerPlan = tokenPlan;
        perOwnerPlan.total = runningTotal + batchSum;
        // DOUBLE-TOKEN: replacement effects that change how many tokens are created under plannedOwner's
        // control.
        bool askingToken = false;
        Server_Player *movedTo = nullptr;
        Server_Card *copiedPermanent = nullptr;
        if (const QString reason =
                effectsupport::applyTokenReplacements(library, handlerContext.players, plannedOwner, perOwnerPlan,
                                                      handlerContext.ask, &askingToken, &movedTo, &copiedPermanent);
            !reason.isEmpty()) {
            outcome = ArmOutcome::Return;
            return askingToken ? prompts.refusal : reason; // empty when the cursor holds the question
        }
        // t8-438a (Crafty Cutpurse): the tokens are created under another player's control instead.
        Server_Player *tokenOwner = movedTo ? movedTo : plannedOwner;
        runningTotal = perOwnerPlan.total;
        if (copiedPermanent) {
            // t8-438b (Mirrormind Crown, Moonlit Meditation): the player chose to create copies of the
            // permanent the replacement's holder is attached to, as many as the tokens would have been.
            int copies = 0;
            for (const auto &made : perOwnerPlan.tokens) {
                copies += made.second;
            }
            if (perOwnerPlan.tapped || perOwnerPlan.attacking != rules::TokenEffect::Attacking::None ||
                perOwnerPlan.atEot != rules::TokenEffect::EndStep::None || perOwnerPlan.rememberTokens ||
                perOwnerPlan.addTriggersFromExiled || perOwnerPlan.rememberExiled || imprintTokens || rememberSource ||
                !perOwnerPlan.pt.isEmpty() || !perOwnerPlan.counterType.isEmpty() ||
                !perOwnerPlan.pumpKeywords.isEmpty() || perOwnerPlan.blockingTriggeredAttacker ||
                !chosenTokenType.isEmpty() || !chosenTokenColor.isEmpty()) {
                outcome = ArmOutcome::Return;
                return QStringLiteral("%1 would copy tokens that enter with special instructions; create them "
                                      "by hand")
                    .arg(copiedPermanent->getName());
            }
            if (copies <= 0) {
                continue;
            }
            QString copyReason;
            const std::shared_ptr<PlannedEffect> copyEffect =
                effecthandlers::makeCopyTokensOfPermanent(library, tokenOwner, copiedPermanent, copies, &copyReason);
            if (!copyEffect) {
                outcome = ArmOutcome::Return;
                return copyReason;
            }
            for (int n = 0; n < copies; ++n) {
                rules::CardFacts facts = serverrules::factsOf(library, copiedPermanent, tokenOwner == caster);
                facts.controllerId = tokenOwner->getPlayerId();
                plannedTokenFacts.append(facts);
            }
            Step copyStep{stepkind::Handler, {}, 0};
            copyStep.effect = copyEffect;
            steps.append(copyStep);
            continue;
        }
        for (const auto &made : perOwnerPlan.tokens) {
            for (int n = 0; n < made.second; ++n) {
                rules::CardFacts facts =
                    effectsupport::plannedTokenFacts(library, made.first, tokenOwner == caster, perOwnerPlan.tapped,
                                                     perOwnerPlan.pt, chosenTokenType, chosenTokenColor);
                facts.controllerId = tokenOwner->getPlayerId();
                plannedTokenFacts.append(facts);
            }
        }
        Step step{stepkind::CreateTokens, {}, 0};
        step.controller = tokenOwner;
        step.endStepAction = static_cast<int>(perOwnerPlan.atEot);
        step.endStepCondition = static_cast<int>(perOwnerPlan.atEotCondition);
        step.tokenGroup = nextTokenGroup++;
        step.imprintOnSource = imprintTokens;
        step.rememberSourceOnTokens = rememberSource;
        step.rememberExiledOnTokens = exiledForTokens;
        step.tokenChosenType = chosenTokenType;
        step.tokenChosenColor = chosenTokenColor;
        step.tokenGainedTriggers = gainedTriggers;
        if (perOwnerPlan.rememberTokens) {
            remembered.pendingTokenGroups.append(step.tokenGroup);
            int groupCount = 0;
            for (const auto &made : perOwnerPlan.tokens) {
                groupCount += made.second;
            }
            remembered.tokenGroupCounts.insert(step.tokenGroup, groupCount);
            if (perOwnerPlan.counterAmount > 0 && !perOwnerPlan.counterType.isEmpty()) {
                remembered.tokenGroupsWithCounters.insert(step.tokenGroup);
            }
        }
        step.tapped = perOwnerPlan.tapped;
        // Rule 506.3a: only creatures can attack. After replacements the tokens may be noncreature (Flitwing's
        // Clues for the Cats that would have entered attacking): they are still created, never put in combat.
        bool anyCreatureToken = false;
        for (const auto &made : perOwnerPlan.tokens) {
            const auto tokScript = library.findToken(made.first);
            anyCreatureToken = anyCreatureToken ||
                               (made.second > 0 && tokScript && !tokScript->faces.isEmpty() &&
                                tokScript->faces[0].types.split(QLatin1Char(' ')).contains(QStringLiteral("Creature")));
        }
        if (perOwnerPlan.attacking != rules::TokenEffect::Attacking::None && anyCreatureToken &&
            perOwnerPlan.total > 0 && game->turn().getActivePlayer() == tokenOwner->getPlayerId() &&
            game->turn().getActivePhase() >= combat::FIRST_PHASE &&
            game->turn().getActivePhase() <= combat::LAST_PHASE && game->getCombat().isActive()) {
            // TOKEN-ATTACKING (rule 508.4): made during combat, the tokens join it attacking, never declared.
            using Attacking = rules::TokenEffect::Attacking;
            const CombatState &combatNow = game->getCombat();
            auto attackOf = [&](const Server_Card *attacker) -> const CombatAttack * {
                auto *zone = attacker ? attacker->getZone() : nullptr;
                auto *ctrl = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                return ctrl ? combatNow.findAttack(ctrl->getPlayerId(), attacker->getId()) : nullptr;
            };
            int defPlayer = -1;
            int defCard = -1;
            if (perOwnerPlan.attacking == Attacking::Player) {
                Server_Player *rememberedPlayer = effecthandlers::findLivePlayer(game, perOwnerPlan.attackPlayerId);
                if (!rememberedPlayer || rememberedPlayer == tokenOwner) {
                    outcome = ArmOutcome::Return;
                    return QStringLiteral("the player these tokens attack is no longer in the game; put them "
                                          "into combat by hand");
                }
                defPlayer = rememberedPlayer->getPlayerId();
                if (perOwnerPlan.attackPlaneswalkers) {
                    PromptSpec spec;
                    spec.kind = PromptSpec::PickMode;
                    spec.text = QStringLiteral("Attack the player or a planeswalker they control");
                    spec.options.append(
                        {QStringLiteral("p"), QString::fromStdString(rememberedPlayer->getUserInfo()->name())});
                    if (Server_CardZone *theirTable = rememberedPlayer->getZones().value(ZoneNames::TABLE)) {
                        for (Server_Card *c : theirTable->getCards()) {
                            if (!serverrules::exists(c)) {
                                continue; // PHASING
                            }
                            const rules::CardFacts facts = serverrules::factsOf(library, c, false);
                            if (facts.typesKnown && facts.types.contains(QStringLiteral("Planeswalker"))) {
                                spec.options.append({QStringLiteral("c%1").arg(c->getId()), c->getName()});
                            }
                        }
                    }
                    if (spec.options.size() > 1) {
                        spec.max = 1;
                        spec.min = 1;
                        QStringList keys;
                        if (!ask(spec, keys)) {
                            outcome = ArmOutcome::Return;
                            return prompts.refusal;
                        }
                        if (!keys.isEmpty() && keys.first().startsWith(QLatin1Char('c'))) {
                            defCard = keys.first().mid(1).toInt();
                        }
                    }
                }
            } else if (perOwnerPlan.attacking == Attacking::Source) {
                const CombatAttack *source = attackOf(sourcePermanent ? sourcePermanent : card);
                if (source) {
                    defPlayer = source->defenderPlayerId;
                    defCard = source->defenderCardId;
                } else {
                    QList<Server_Player *> opponents;
                    for (Server_Player *p : players) {
                        if (p != tokenOwner) {
                            opponents.append(p);
                        }
                    }
                    if (opponents.size() == 1) {
                        defPlayer = opponents.first()->getPlayerId();
                    } else if (opponents.size() > 1) {
                        PromptSpec spec;
                        spec.kind = PromptSpec::PickPlayer;
                        spec.text = QStringLiteral("Choose the player the tokens attack");
                        for (Server_Player *p : opponents) {
                            spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                                 QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
                        }
                        QStringList keys;
                        if (!ask(spec, keys)) {
                            outcome = ArmOutcome::Return;
                            return prompts.refusal;
                        }
                        if (!keys.isEmpty()) {
                            defPlayer = keys.first().mid(1).toInt();
                        }
                    }
                }
            } else {
                const CombatAttack *triggered = attackOf(card->getOfferedEventCard());
                if (!triggered) {
                    outcome = ArmOutcome::Return;
                    return QStringLiteral("the attacker these tokens follow is no longer attacking; put them "
                                          "into combat by hand");
                }
                defPlayer = triggered->defenderPlayerId;
                defCard = perOwnerPlan.attacking == Attacking::TriggeredTarget ? triggered->defenderCardId : -1;
            }
            if (defPlayer >= 0 && effecthandlers::findLivePlayer(game, defPlayer)) {
                step.attackIn = true;
                step.attackPlayerId = defPlayer;
                step.attackCardId = defCard;
            }
        }
        if (perOwnerPlan.blockingTriggeredAttacker && perOwnerPlan.total > 0) {
            // TOKEN-BLOCKING (Brimaz): made during combat, the tokens block the attacker the trigger named.
            const Server_Card *attacker = card->getOfferedEvent().attackerPtr();
            auto *attackerZone = attacker ? attacker->getZone() : nullptr;
            auto *attackerCtrl = attackerZone ? qobject_cast<Server_Player *>(attackerZone->getPlayer()) : nullptr;
            const CombatAttack *blocked =
                attackerCtrl && game->getCombat().isActive()
                    ? game->getCombat().findAttack(attackerCtrl->getPlayerId(), attacker->getId())
                    : nullptr;

            // FIX: Only attempt to block if the attacker is still in combat and valid.
            bool canBlock = false;
            if (blocked && attackerCtrl != tokenOwner) {
                // Check if all tokens are creatures before attempting to set up blocking.
                bool allTokensAreCreatures = true;
                for (const auto &made : perOwnerPlan.tokens) {
                    const auto tokScript = library.findToken(made.first);
                    if (made.second > 0 &&
                        (!tokScript || tokScript->faces.isEmpty() ||
                         !tokScript->faces[0].types.split(QLatin1Char(' ')).contains(QStringLiteral("Creature")))) {
                        allTokensAreCreatures = false;
                        break;
                    }
                }
                if (allTokensAreCreatures) {
                    canBlock = true;
                } else {
                    // If tokens are not creatures, log a gap but do not fail the whole effect.
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(card), {},
                                           link.api, "only creature tokens can block", "resolve");
                }
            }

            if (canBlock) {
                step.blockIn = true;
                step.blockAttackerPlayerId = attackerCtrl->getPlayerId();
                step.blockAttackerCardId = attacker->getId();
            } else {
                // If we cannot block for any reason, ensure tokens are created but don't block.
                // This handles the case where the attacker is gone or invalid.
                // We might want to log this specific case too if needed, but the main goal is not to fail.
                // The existing logic already ensures tokens are created in the step.
            }
        }
        step.tokens = perOwnerPlan.tokens;
        step.tokenPt = perOwnerPlan.pt;
        step.tokenCounterType = perOwnerPlan.counterType;
        step.tokenCounterAmount = perOwnerPlan.counterAmount;
        if (!perOwnerPlan.pumpKeywords.isEmpty()) {
            // W11-TOKEN-PUMP: a template buff; the CreateTokens step gives each new token a copy.
            EndOfTurnBuff grant;
            grant.addKeywords = perOwnerPlan.pumpKeywords;
            if (!perOwnerPlan.pumpUntilEndOfTurn) {
                grant.duration = serverrules::Duration::permanent();
            }
            grant.sourceName = effecthandlers::nameOf(card);
            step.buffs.append(grant);
        }
        bool ownerHasTokens = false;
        for (const auto &made : perOwnerPlan.tokens) {
            if (made.second <= 0) {
                continue;
            }
            ownerHasTokens = true;
            const auto tokScript = library.findToken(made.first);
            const QString label = tokScript ? rules::tokenAppearance(tokScript->faces[0]).name : made.first;
            for (int n = 0; n < made.second; ++n) {
                PreMoveEnterItem enterItem;
                enterItem.controller = tokenOwner;
                enterItem.tokenScript = made.first;
                enterItem.displayName = label;
                enterItem.token = true;
                enterItem.effectTapped = perOwnerPlan.tapped;
                enterItem.tokenChosenType = chosenTokenType;
                enterItem.tokenChosenColor = chosenTokenColor;
                tokenEnterItems.append(enterItem);
            }
        }
        if (ownerHasTokens) {
            ++createStepCount;
            if (imprintTokens) {
                // A later link reading `Imprinted` is planned after the pause, on the real tokens. The group makes
                // them this resolve's imprinted cards, not the source permanent's earlier ones.
                state.tokenImprintPending = true;
                remembered.pendingImprintGroups.append(step.tokenGroup);
            }
        }
        steps.append(step);
    }
    if (!tokenEnterItems.isEmpty()) {
        const auto pass = state.repeatPass.constFind(linkIndex);
        const int group = pass == state.repeatPass.constEnd() ? -1 : pass->first;
        const bool defer = group >= 0 && state.onlyMakesTokens(group) && state.batcher.accepts(group);
        if (!defer) {
            state.batcher.flush(steps); // publish its used Effects before this batch is planned
        }
        QList<EnterPlan> tokenPlans;
        QString staleError;
        QSet<int> usedEffectCopies;
        if (!EnterBatch::planPreMove(game, library, tokenEnterItems, ask, tokenPlans, state.leaving, &staleError,
                                     handlerContext.plannedEffectCopyIds, &usedEffectCopies)) {
            outcome = ArmOutcome::Return;
            return staleError.isEmpty() ? prompts.refusal : staleError;
        }
        if (defer) {
            state.batcher.defer(group, tokenPlans, createStepCount);
            state.batcher.noteUsedEffectCopies(usedEffectCopies);
        } else {
            state.batcher.commitNow(steps, std::move(tokenPlans), createStepCount);
            if (handlerContext.plannedEffectCopyIds) {
                handlerContext.plannedEffectCopyIds->unite(usedEffectCopies);
            }
        }
    }
    tokensPlanned = runningTotal;
    return {};
}

} // namespace resolvearms

namespace resolvearms
{
namespace
{

class TokenArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("TokenArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("Token")};
    }
    [[nodiscard]] bool claims(const rules::ScriptAbility &, const ArmLink &at) const override
    {
        return !at.targeted || at.countsTargetedPlayers || at.tokenOwnerReadsTarget;
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        ArmLink &at = *ctx.arm;
        ArmOutcome outcome;
        const QString reason =
            planTokenArm(at.context, link, at.countsTargetedPlayers, at.token, at.linkIndex, outcome);
        at.returns = outcome == ArmOutcome::Return;
        out.counts = !at.returns;
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makeTokenArmHandler()
{
    return std::make_shared<TokenArmHandler>();
}

} // namespace resolvearms
