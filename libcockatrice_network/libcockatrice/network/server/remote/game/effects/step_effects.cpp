// What each planned step of a resolve does when it runs (resolve_step.h): one stateless StepOp per kind.

#include "step_effects.h"

#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_damage.h"
#include "../effect_support_draw.h"
#include "../effect_support_identity.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_offer_lifecycle.h"
#include "../effect_support_repeat.h"
#include "../effect_support_replacement_gates.h"
#include "../server_etb_counters.h"
#include "../server_mutators.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/fight_link_spec.h>
#include <libcockatrice/rules/link_specs/resolve_segment_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>

using namespace resolveinternal;

namespace resolvearms
{

namespace
{

class DrawOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class LifeOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class LeaveBattlefieldOp final : public StepOp
{
public:
    bool dropsSurvivors() const override
    {
        return true;
    }
    void execute(Step &step, StepRun &run) const override;
};

class MillOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class DamageOp final : public StepOp
{
public:
    bool isDamage() const override
    {
        return true;
    }
    void execute(Step &step, StepRun &run) const override;
};

class CardCounterOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class NamedCounterOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class PlayerCounterOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class CreateTokensOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class DiscardOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class PumpOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class CounterOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class HandlerOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class RegenerateOp final : public StepOp
{
public:
    bool isShield() const override
    {
        return true;
    }
    void execute(Step &step, StepRun &run) const override;
};

class PreventOp final : public StepOp
{
public:
    void execute(Step &step, StepRun &run) const override;
};

class UmbraOp final : public StepOp
{
public:
    bool isShield() const override
    {
        return true;
    }
    void execute(Step &step, StepRun &run) const override;
};

void DrawOp::execute(Step &step, StepRun &run) const
{
    auto &ges = run.ges;
    auto &record = run.record;
    auto &stepRemaps = run.stepRemaps;
    for (Server_Player *p : step.players) {
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> deckTop = deck ? deck->getCards().mid(0, step.amount) : QList<Server_Card *>();
        // The same Drawn events a hand-made draw raises (offered after the resolve, withdrawn by its
        // undo).
        const ResolveUndoStep undoStep = p->drawCardsWithUndo(ges, step.amount, &record.steps);
        for (int i = 0; i < qMin(deckTop.size(), undoStep.drawnCardIds.size()); ++i) {
            stepRemaps.insert(deckTop.at(i),
                              {p->getPlayerId(), QString::fromLatin1(ZoneNames::HAND), undoStep.drawnCardIds.at(i)});
        }
        if (step.reveal && !undoStep.drawnCardIds.isEmpty()) {
            effectsupport::noteRevealedDraw(ges, p, undoStep.drawnCardIds);
        }
    }
}

void LifeOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &noteDamage = run.noteDamage;
    resolvearms::executeLifeStep(
        game, step, caster, ges, record.steps,
        [&](const Step &hurt, Server_Player *victim, int amount) { noteDamage(hurt, victim, nullptr, amount); });
}

void LeaveBattlefieldOp::execute(Step &step, StepRun &run) const
{
    auto &leaveRunner = run.leaveRunner;
    (*leaveRunner)(step);
}

void MillOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &library = run.library;
    auto &players = run.players;
    auto &notices = run.notices;
    auto &stepRemaps = run.stepRemaps;
    resolvearms::executeMillStep(
        game, library, players, step, ges, record.steps, notices, stepRemaps,
        [](const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards) {
            return redirectNotice(redirector, zone, cards);
        });
}

void DamageOp::execute(Step &step, StepRun &run) const
{
    auto &killed = run.killed;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &dealt = run.dealt;
    auto &noteDamage = run.noteDamage;
    if (!followSubject(step.subject, step.controller)) {
        return;
    }
    const int before = step.card->getDamage();
    mutators::setCardDamage(step.controller, ges, step.card->getId(), before + step.amount);
    const int delta = step.card->getDamage() - before;
    dealt[step.card] += delta;
    if (delta > 0 && step.dealsDamage) {
        noteDamage(step, step.controller, step.card, delta);
    }
    if (delta > 0 && !killed.contains(step.card)) {
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Damage;
        undoStep.playerId = step.controller->getPlayerId();
        undoStep.cardId = step.card->getId();
        undoStep.delta = delta;
        record.steps.append(undoStep);
    }
}

void CardCounterOp::execute(Step &step, StepRun &run) const
{
    auto &ges = run.ges;
    auto &record = run.record;
    auto &notices = run.notices;
    auto &noteDamage = run.noteDamage;
    if (!followSubject(step.subject, step.controller)) {
        return;
    }
    const int before = step.card->getCounter(step.counterId);
    if (serverrules::onBattlefield(step.card)) {
        effecthandlers::removeCounters(ges, step.controller, step.card->getZone(), step.card, step.counterId,
                                       step.amount, &record.steps);
    }
    const int delta = step.card->getCounter(step.counterId) - before;
    if (delta < 0 && step.dealsDamage) {
        noteDamage(step, step.controller, step.card, -delta);
    }
    if (before > 0 && step.card->getCounter(step.counterId) == 0) {
        Event_GameLogNotice notice = effecthandlers::makeNotice(Event_GameLogNotice::LOYALTY_ZERO, nameOf(step.card),
                                                                {}, std::nullopt, step.card->getId());
        notices.append(notice);
    }
}

void NamedCounterOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &tokenGroupCards = run.tokenGroupCards;
    auto &noteDamage = run.noteDamage;
    if (step.tokenGroup >= 0) {
        // TOKEN-ATEOT: counters on the tokens a RememberTokens link of this resolve made.
        const QList<Server_Card *> groupTokens = tokenGroupCards.value(step.tokenGroup);
        for (int tokenIndex = 0; tokenIndex < groupTokens.size(); ++tokenIndex) {
            if (step.x < 0 && tokenIndex != -1 - step.x) {
                continue; // PER-DEFINED-KIND: this step is for one token of the group
            }
            Server_Card *token = groupTokens.at(tokenIndex);
            Server_CardZone *tokenZone = token->getZone();
            auto *holder = tokenZone ? qobject_cast<Server_Player *>(tokenZone->getPlayer()) : nullptr;
            if (!holder || tokenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                continue; // the token already left
            }
            const int tokenCounterId = token->counterIdForType(step.counterType);
            const int tokenBefore = token->getCounter(tokenCounterId);
            Command_SetCardCounter tokenCmd;
            tokenCmd.set_zone(ZoneNames::TABLE);
            tokenCmd.set_card_id(token->getId());
            tokenCmd.set_counter_type(step.counterType.toStdString());
            tokenCmd.set_counter_value(qMax(0, tokenBefore + step.amount));
            ResponseContainer tokenRc(0);
            const int tokenPlacerBefore = step.placerId >= 0 ? game->setCounterActor(step.placerId) : -1;
            holder->cmdSetCardCounter(tokenCmd, tokenRc, ges);
            if (step.placerId >= 0) {
                game->setCounterActor(tokenPlacerBefore);
            }
            const int tokenDelta = token->getCounter(tokenCounterId) - tokenBefore;
            if (tokenDelta != 0) {
                ResolveUndoStep tokenUndo;
                tokenUndo.kind = ResolveUndoStep::CardCounter;
                tokenUndo.playerId = holder->getPlayerId();
                tokenUndo.cardId = token->getId();
                tokenUndo.counterId = tokenCounterId;
                tokenUndo.counterType = Server_Card::normalizeCounterType(step.counterType);
                tokenUndo.delta = tokenDelta;
                record.steps.append(tokenUndo);
            }
        }
        return;
    }
    if (!followSubject(step.subject, step.controller)) {
        return;
    }
    const int counterId = step.card->counterIdForType(step.counterType);
    const int before = step.card->getCounter(counterId);
    if (step.amount < 0) {
        // A removal has one chokepoint, on the battlefield or in exile / a graveyard alike.
        Server_CardZone *cardZone = step.card->getZone();
        if (cardZone && cardZone->getPlayer() == step.controller) {
            effecthandlers::removeCounters(ges, step.controller, cardZone, step.card, step.counterType, -step.amount,
                                           &record.steps);
        }
        return;
    }
    if (Server_CardZone *cardZone = step.card->getZone();
        cardZone && cardZone->getName() != QLatin1String(ZoneNames::TABLE)) {
        // KW-SUSPEND / L6c: a card in exile or a graveyard (no coordinates, so no client command): set it
        // directly.
        if (cardZone->getPlayer() != step.controller) {
            return; // the card moved since the plan; nothing to change
        }
        (void)mutators::setCardCounterByType(ges, step.controller->getPlayerId(), cardZone, step.card, step.counterType,
                                             qMax(0, before + step.amount));
        const int exileDelta = step.card->getCounter(counterId) - before;
        if (exileDelta != 0) {
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::CardCounter;
            undoStep.playerId = step.controller->getPlayerId();
            undoStep.cardId = step.card->getId();
            undoStep.counterId = counterId;
            undoStep.counterType = Server_Card::normalizeCounterType(step.counterType);
            undoStep.counterZone = cardZone->getName();
            undoStep.delta = exileDelta;
            record.steps.append(undoStep);
        }
        return;
    }
    const int placerBefore = step.placerId >= 0 ? game->setCounterActor(step.placerId) : -1;
    // ALREADY REPLACED: the plan ran the counter replacements on step.amount (it shows, remembers and
    // divides that number), so addCounters must not apply them again.
    // A card that is not on this player's battlefield gets nothing.
    Server_CardZone *controllerTable = step.controller->getZones().value(ZoneNames::TABLE);
    if (step.card->getZone() == controllerTable) {
        effecthandlers::addCounters(ges, step.controller, controllerTable, step.card, step.counterType, step.amount,
                                    {step.placerId >= 0 ? findLivePlayer(game, step.placerId) : run.caster, run.card},
                                    nullptr, false, false, true);
    }
    if (step.placerId >= 0) {
        game->setCounterActor(placerBefore);
    }
    const int delta = step.card->getCounter(counterId) - before;
    if (delta != 0) {
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CardCounter;
        undoStep.playerId = step.controller->getPlayerId();
        undoStep.cardId = step.card->getId();
        undoStep.counterId = counterId;
        undoStep.counterType = Server_Card::normalizeCounterType(step.counterType);
        undoStep.delta = delta;
        if (step.removeAction != 0 && delta > 0) {
            // RemovePhase$ End of Turn: as many counters as were put come off at the next end step.
            EndStepDuty duty;
            duty.playerId = step.controller->getPlayerId();
            duty.cardId = step.card->getId();
            duty.setCard(step.card);
            duty.creatorId = record.casterPlayerId; // the spell's controller, not the permanent's (CR 603.7)
            duty.action = step.removeAction;
            duty.source = record.spellName;
            duty.conditionSourceZoneChanges = delta;
            game->addEndStepDuty(duty);
            undoStep.data.insert(QStringLiteral("removeDuty"), duty.source);
        }
        record.steps.append(undoStep);
    }
    if (step.dealsDamage && delta > 0) {
        // T8-543: counters from Infect or Wither are still damage dealt (CR 120.3d), so DamageDone
        // triggers see the damage amount, not the (possibly replaced) counter count.
        noteDamage(step, step.controller, step.card, step.damageAmount > 0 ? step.damageAmount : delta);
    }
}

void PlayerCounterOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &noteDamage = run.noteDamage;
    for (Server_Player *p : step.players) {
        const int counterId = p->getPoisonCounterId(); // the only player counter damage puts
        const Server_Counter *counter = p->getCounters().value(counterId, nullptr);
        if (!counter) {
            continue;
        }
        const int before = counter->getCount();
        p->changeCounter(counterId, step.amount, ges);
        const int delta = counter->getCount() - before;
        if (delta != 0) {
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::Counter;
            undoStep.playerId = p->getPlayerId();
            undoStep.counterId = counterId;
            undoStep.delta = delta;
            record.steps.append(undoStep);
            game->notePlayerCounterEvent(p->getPlayerId(), QStringLiteral("poison"), delta);
        }
        if (step.dealsDamage && delta > 0) {
            noteDamage(step, p, nullptr, step.damageAmount > 0 ? step.damageAmount : delta);
        }
    }
}

void CreateTokensOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &card = run.card;
    auto &library = run.library;
    auto &players = run.players;
    auto &sourcePermanent = run.sourcePermanent;
    auto &notices = run.notices;
    auto &tokenGroupCards = run.tokenGroupCards;
    Server_Player *owner = step.controller ? step.controller : caster;
    Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
    ResolveUndoStep undoStep;
    undoStep.kind = ResolveUndoStep::CreateTokens;
    undoStep.playerId = owner->getPlayerId();
    if (step.blockIn) {
        undoStep.combatBefore = std::make_shared<CombatState>(game->getCombat()); // undo puts it back
    }
    // Working out a token's facts reads the whole board, so tokens made together have it done once. Not for
    // tokens that enter tapped, attacking or with counters: that may read the turn history in between.
    std::optional<Server_Game::TokenFactsBatch> factsTogether;
    if (!step.tapped && !step.attackIn && step.tokenCounterType.isEmpty()) {
        factsTogether.emplace(game);
    }
    for (const auto &[name, amount] : step.tokens) {
        const rules::TokenAppearance look = rules::tokenAppearance(library.findToken(name)->faces[0]);
        for (int i = 0; i < amount; ++i) {
            QString tokenName = look.name;
            QString tokenTypes = look.types;
            if (!step.tokenChosenType.isEmpty()) {
                // The chosen creature type joins the script's type line ("Creature" -> "Creature Elf").
                tokenTypes = (tokenTypes.isEmpty() ? QStringLiteral("Creature") : tokenTypes) + QLatin1Char(' ') +
                             step.tokenChosenType;
                tokenName = step.tokenChosenType + QStringLiteral(" Token");
            }
            rules::TokenAppearance made = look;
            made.name = tokenName;
            made.types = tokenTypes;
            if (!step.tokenChosenColor.isEmpty()) {
                made.color = step.tokenChosenColor;
            }
            const QList<Server_Card *> created =
                effecthandlers::createTokens(ges, owner, table, made, name, 1, nullptr, step.tokenPt);
            Server_Card *token = created.isEmpty() ? nullptr : created.first();
            if (!token) {
                break; // refused: the token would enter under a chosen opponent's control
            }
            if (step.tapped) {
                mutators::setCardTapped(owner, ges, token->getId(), true, false);
            }
            // TOKEN-COUNTERS: `WithCountersType$`: the counters go on in this same step, before the
            // token is checked for lethal damage, so a 0/0 token with +1/+1 counters survives, and undo
            // removes them with the token.
            if (!step.tokenCounterType.isEmpty() && step.tokenCounterAmount > 0) {
                (void)effecthandlers::addCounters(ges, owner, table, token, step.tokenCounterType,
                                                  step.tokenCounterAmount, {owner, run.card});
            }
            undoStep.createdTokenIds.append(token->getId());
            if (!step.tokenGainedTriggers.isEmpty()) {
                // Before any trigger scan: a gained "enters" trigger fires for this very entry.
                token->setGainedTriggers(step.tokenGainedTriggers);
            }
            if (step.tokenGroup >= 0) {
                tokenGroupCards[step.tokenGroup].append(token);
            }
            if (step.endStepAction != 0) {
                EndStepDuty duty;
                duty.playerId = owner->getPlayerId();
                duty.cardId = token->getId();
                duty.setCard(token);
                duty.action = step.endStepAction;
                duty.condition = step.endStepCondition;
                duty.source = nameOf(card);
                game->addEndStepDuty(duty);
            }
            if (step.attackIn && tokenTypes.split(QLatin1Char(' ')).contains(QStringLiteral("Creature"))) {
                const QString defenderName =
                    combat::enterAttacking(game, ges, owner, token, step.attackPlayerId, step.attackCardId);
                if (!defenderName.isEmpty()) {
                    Event_GameLogNotice notice =
                        effecthandlers::makeNotice(Event_GameLogNotice::ENTERED_ATTACKING, nameOf(token), defenderName,
                                                   std::nullopt, token->getId());
                    notices.append(notice);
                }
            }
        }
    }
    factsTogether.reset();
    if (step.blockIn && !undoStep.createdTokenIds.isEmpty()) {
        // TOKEN-BLOCKING: each new token blocks the named attacker; the block reaches its whole band and
        // the block triggers are offered after.
        CombatState &combatState = game->getCombat();
        QList<combat::BlockChange> changes;
        for (int tokenId : undoStep.createdTokenIds) {
            combatState.setBlocker(step.blockAttackerPlayerId, step.blockAttackerCardId, owner->getPlayerId(), tokenId,
                                   true, &changes);
        }
        if (!changes.isEmpty()) {
            combat::sendChanged(game, ges);
            combat::offerBlockTriggers(game, library, ges, changes);
        }
    }
    if (step.imprintOnSource) {
        // IMPRINT-TOKENS: the made tokens join the source permanent's imprinted set (Defined$ Imprinted),
        // the policy CopyPermanent shares (effectsupport::imprintMadeTokens). Undo puts the earlier set
        // back.
        QList<Server_Card *> tokens;
        for (int tokenId : undoStep.createdTokenIds) {
            if (Server_Card *token = table->getCard(tokenId)) {
                tokens.append(token);
            }
        }
        effectsupport::imprintMadeTokens(sourcePermanent, tokens, undoStep);
    }
    if (!step.rememberExiledOnTokens.isEmpty()) {
        // TokenRemembered$ ExiledCards: each token remembers the cards the cost exiled. Undo removes the
        // tokens, so the memory goes with them.
        for (int tokenId : undoStep.createdTokenIds) {
            if (Server_Card *token = table->getCard(tokenId)) {
                token->setRemembered(step.rememberExiledOnTokens, token->getRememberedPlayers(), true);
            }
        }
        serverrules::invalidateActiveEvalCache(game);
    }
    if (step.rememberSourceOnTokens && sourcePermanent) {
        // TOKEN-REMEMBER-SOURCE: each token remembers the permanent that made it, so the token's own
        // static reads that card as `Remembered` (`Remembered$CardCounters.<KIND>`). Undo removes the
        // tokens, so the memory goes with them.
        for (int tokenId : undoStep.createdTokenIds) {
            Server_Card *token = table->getCard(tokenId);
            if (!token) {
                continue;
            }
            QList<Server_Card *> kept =
                token->isRememberedKnown() ? token->getRememberedCards() : QList<Server_Card *>();
            if (!kept.contains(sourcePermanent)) {
                kept.append(sourcePermanent);
            }
            token->setRemembered(kept, token->getRememberedPlayers(), true);
        }
        serverrules::invalidateActiveEvalCache(game);
    }
    if (!undoStep.createdTokenIds.isEmpty()) {
        record.steps.append(undoStep);
        if (!step.buffs.isEmpty()) {
            Step grant{stepkind::Pump, {}, 0};
            for (int tokenId : undoStep.createdTokenIds) {
                EndOfTurnBuff buff = step.buffs.first();
                buff.targetPlayerId = owner->getPlayerId();
                buff.targetCardId = tokenId;
                grant.buffs.append(buff);
            }
            resolvearms::executePumpStep(game, grant, record.steps, ges);
        }
    }
}

void DiscardOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &pausing = run.pausing;
    QVariantList fromIds; // ids the cards had in hand, for undoing an earlier Bounce/Draw in this resolve
    for (const Server_Card *c : step.discarded) {
        fromIds.append(c->getId());
    }
    const int before = int(record.steps.size());
    step.holdMadness = pausing; // the resolve asks first; finishPausedResolve opens the madness question
    resolvearms::executeDiscardStep(game, step, ges, record.steps);
    if (record.steps.size() == before + 1 && record.steps.last().kind == ResolveUndoStep::Discard &&
        record.steps.last().discardedCardIds.size() == fromIds.size()) {
        record.steps.last().data.insert(QStringLiteral("fromIds"), fromIds);
    }
}

void PumpOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &tokenGroupCards = run.tokenGroupCards;
    if (step.tokenGroup >= 0) {
        // W16-REMEMBER-TOKENS & PumpAll after CreateTokens: each matching token still on the battlefield
        // gets a copy of the template buff.
        Step grant{stepkind::Pump, {}, 0};
        for (Server_Card *token : tokenGroupCards.value(step.tokenGroup)) {
            Server_CardZone *tokenZone = token->getZone();
            auto *holder = tokenZone ? qobject_cast<Server_Player *>(tokenZone->getPlayer()) : nullptr;
            if (!holder || tokenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                continue;
            }
            if (!step.tokenScripts.isEmpty() && !step.tokenScripts.contains(token->getTokenScript())) {
                continue;
            }
            EndOfTurnBuff buff = step.buffs.first();
            buff.targetPlayerId = holder->getPlayerId();
            buff.targetCardId = token->getId();
            grant.buffs.append(buff);
        }
        resolvearms::executePumpStep(game, grant, record.steps, ges);
        return;
    }
    resolvearms::followPumpedPermanents(step);
    resolvearms::executePumpStep(game, step, record.steps, ges);
}

void CounterOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &library = run.library;
    auto &notices = run.notices;
    resolvearms::executeCounterStep(
        game, library, step, caster, ges, record.steps, notices,
        [](const Server_Card *redirector, const QString &zone, const QList<ResolveSnapshotCard> &cards) {
            return redirectNotice(redirector, zone, cards);
        });
}

void HandlerOp::execute(Step &step, StepRun &run) const
{
    auto &ges = run.ges;
    auto &record = run.record;
    auto &damageOrder = run.damageOrder;
    auto &dealt = run.dealt;
    auto &tokenGroupCards = run.tokenGroupCards;
    if (auto *late = dynamic_cast<RememberWithTokensEffect *>(step.effect.get())) {
        late->bind(&tokenGroupCards);
    }
    step.effect->bindTokens(tokenGroupCards);
    const int markedBefore = int(record.steps.size());
    step.effect->execute(ges, record.steps);
    // A handler's damage is marked like a DealDamage hit, so it joins the ledger the lethal move's
    // undo reads: bringing the creature back takes that damage with it.
    for (int i = markedBefore; i < int(record.steps.size()); ++i) {
        const ResolveUndoStep &marked = record.steps.at(i);
        if (marked.kind != ResolveUndoStep::Damage) {
            continue;
        }
        for (Server_Card *damaged : damageOrder) {
            if (damaged->getId() == marked.cardId) {
                dealt[damaged] += marked.delta;
                break;
            }
        }
    }
    if (step.effect->tokenGroup >= 0) {
        // Q5b: a handler's tokens (a CopyPermanent's) are filed like a Token link's.
        tokenGroupCards[step.effect->tokenGroup].append(step.effect->madeTokens());
    }
}

void RegenerateOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &library = run.library;
    regenerateCard(game, library, step.controller, step.card, record, ges, caster->getPlayerId());
}

void PreventOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &library = run.library;
    effectsupport::usePreventShields(game, step.controller, step.card, step.amount, record, ges, caster->getPlayerId(),
                                     step.source, &library, false, step.unpreventable);
}

void UmbraOp::execute(Step &step, StepRun &run) const
{
    auto &game = run.game;
    auto &ges = run.ges;
    auto &record = run.record;
    auto &caster = run.caster;
    auto &card = run.card;
    auto &library = run.library;
    auto &players = run.players;
    auto &dealt = run.dealt;
    auto &notices = run.notices;
    const int before = step.card ? step.card->getDamage() : 0;
    const QString reason = umbraSave(game, library, players, step.card, step.umbraAura, step.umbraSacrifice, record,
                                     ges, caster->getPlayerId());
    if (!reason.isEmpty()) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, reason,
                               QStringLiteral("resolve"));
        Event_GameLogNotice notice =
            effecthandlers::makeNotice(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, nameOf(card), reason);
        notices.append(notice);
    } else if (step.card) {
        // The damage this resolve marked was just healed, so the ledger the leave steps read follows.
        dealt[step.card] -= qMax(0, before - step.card->getDamage());
    }
}

const DrawOp drawOp{};
const LifeOp lifeOp{};
const LeaveBattlefieldOp leaveBattlefieldOp{};
const MillOp millOp{};
const DamageOp damageOp{};
const CardCounterOp cardCounterOp{};
const NamedCounterOp namedCounterOp{};
const PlayerCounterOp playerCounterOp{};
const CreateTokensOp createTokensOp{};
const DiscardOp discardOp{};
const PumpOp pumpOp{};
const CounterOp counterOp{};
const HandlerOp handlerOp{};
const RegenerateOp regenerateOp{};
const PreventOp preventOp{};
const UmbraOp umbraOp{};

} // namespace

} // namespace resolvearms

namespace stepkind
{
const resolvearms::StepOp *const Draw = &resolvearms::drawOp;
const resolvearms::StepOp *const Life = &resolvearms::lifeOp;
const resolvearms::StepOp *const LeaveBattlefield = &resolvearms::leaveBattlefieldOp;
const resolvearms::StepOp *const Mill = &resolvearms::millOp;
const resolvearms::StepOp *const Damage = &resolvearms::damageOp;
const resolvearms::StepOp *const CardCounter = &resolvearms::cardCounterOp;
const resolvearms::StepOp *const NamedCounter = &resolvearms::namedCounterOp;
const resolvearms::StepOp *const PlayerCounter = &resolvearms::playerCounterOp;
const resolvearms::StepOp *const CreateTokens = &resolvearms::createTokensOp;
const resolvearms::StepOp *const Discard = &resolvearms::discardOp;
const resolvearms::StepOp *const Pump = &resolvearms::pumpOp;
const resolvearms::StepOp *const Counter = &resolvearms::counterOp;
const resolvearms::StepOp *const Handler = &resolvearms::handlerOp;
const resolvearms::StepOp *const Regenerate = &resolvearms::regenerateOp;
const resolvearms::StepOp *const Prevent = &resolvearms::preventOp;
const resolvearms::StepOp *const Umbra = &resolvearms::umbraOp;
} // namespace stepkind
