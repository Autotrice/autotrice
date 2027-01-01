#include "replacement_body.h"

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_damage.h"
#include "../effect_support_draw.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_token_planner.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_cost_parts.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_lost_abilities.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "damage_planner.h"
#include "library_ledger.h"
#include "resolve_arms.h"
#include "resolve_internal.h"
#include "token_replace.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/replacement_body_link_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{

namespace
{

/// Runs a body effect between two cache invalidations: the scope planning used must not outlive the board change.
class BodyEffect : public PlannedEffect
{
public:
    BodyEffect(Server_Game *_game, std::shared_ptr<PlannedEffect> _inner) : game(_game), inner(std::move(_inner))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        serverrules::invalidateActiveEvalCache(game);
        inner->execute(ges, undoSteps);
        serverrules::invalidateActiveEvalCache(game);
    }
    void finish() override
    {
        inner->finish();
    }

private:
    Server_Game *game;
    std::shared_ptr<PlannedEffect> inner;
};

/// S2a1: a plain `DB$ Token` link of a Moved body. The appearances are read at plan time; undo is the resolver's
/// CreateTokens step, which takes the tokens back.
class TokenBodyEffect : public PlannedEffect
{
public:
    struct Batch
    {
        QString script;
        rules::TokenAppearance look;
        int amount;
    };

    TokenBodyEffect(Server_Player *_owner, QList<Batch> _batches) : owner(_owner), batches(std::move(_batches))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CreateTokens;
        undoStep.playerId = owner->getPlayerId();
        for (const Batch &batch : batches) {
            for (int i = 0; i < batch.amount; ++i) {
                const rules::TokenAppearance &look = batch.look;
                Server_Card *token =
                    owner->createTokenCard(table, {look.name, QString(), batch.script, look.types}, -1, look.row,
                                           look.annotation, true, ges, false, look.color, look.pt);
                if (!token) {
                    break;
                }
                undoStep.createdTokenIds.append(token->getId());
            }
        }
        if (!undoStep.createdTokenIds.isEmpty()) {
            undoSteps.append(undoStep);
        }
    }

private:
    Server_Player *owner;
    QList<Batch> batches;
};

/// t5b: the `ReplaceCount$DamageAmount` forms a DamageDone body can read, bound to the damage it replaces.
QString boundDamageAmountText(const QString &text, int amount)
{
    static const QString prefix = QStringLiteral("ReplaceCount$DamageAmount");
    const QString trimmed = text.trimmed();
    if (!trimmed.startsWith(prefix)) {
        return {};
    }
    const auto counted = [](int value) { return QStringLiteral("Number$") + QString::number(value); };
    const QString suffix = trimmed.mid(prefix.size());
    if (suffix.isEmpty()) {
        return counted(amount);
    }
    if (suffix == QLatin1String("/Twice")) {
        return counted(amount * 2);
    }
    if (suffix == QLatin1String("/Thrice")) {
        return counted(amount * 3);
    }
    if (suffix == QLatin1String("/HalfUp")) {
        return counted((amount + 1) / 2);
    }
    if (suffix == QLatin1String("/HalfDown")) {
        return counted(amount / 2);
    }
    static const QRegularExpression minus(QStringLiteral("^/Minus\\.(\\d+)$"));
    static const QRegularExpression plus(QStringLiteral("^/Plus\\.(\\d+)$"));
    if (const QRegularExpressionMatch m = minus.match(suffix); m.hasMatch()) {
        return counted(qMax(0, amount - m.captured(1).toInt()));
    }
    if (const QRegularExpressionMatch m = plus.match(suffix); m.hasMatch()) {
        return counted(amount + m.captured(1).toInt());
    }
    return {};
}

/// t5b: @p svars with every `ReplaceCount$DamageAmount` value bound to @p amount (and `X` defined when the script
/// does not define it itself).
QMap<QString, QString> bindDamageAmounts(const QMap<QString, QString> &svars, int amount)
{
    QMap<QString, QString> out = svars;
    for (auto it = out.begin(); it != out.end(); ++it) {
        const QString bound = boundDamageAmountText(it.value(), amount);
        if (!bound.isEmpty()) {
            it.value() = bound;
        }
    }
    if (!out.contains(QStringLiteral("X"))) {
        out.insert(QStringLiteral("X"), QStringLiteral("Number$") + QString::number(amount));
    }
    return out;
}

/// t8-911: a Discard link of a draw replacement body: each named player discards the cards they picked at plan time,
/// through the resolver's own discard step (so discard triggers and the undo come with it).
class DiscardBodyEffect : public PlannedEffect
{
public:
    DiscardBodyEffect(Server_Game *_game, Server_Player *_player, QList<Server_Card *> _cards, int _causeControllerId)
        : game(_game), player(_player), cards(std::move(_cards)), causeControllerId(_causeControllerId)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        resolvearms::Step step{resolvearms::Step::Discard, {player}, 0};
        for (Server_Card *card : cards) {
            if (hand && hand->getCard(card->getId()) == card) {
                step.discarded.append(card);
            }
        }
        if (step.discarded.isEmpty()) {
            return;
        }
        step.causeControllerId = causeControllerId;
        resolvearms::executeDiscardStep(game, step, ges, undoSteps);
    }

private:
    Server_Game *game;
    Server_Player *player;
    QList<Server_Card *> cards;
    int causeControllerId;
};

/// t5b: a GainLife link of a DamageDone replacement body.
class GainLifeBodyEffect : public PlannedEffect
{
public:
    GainLifeBodyEffect(QList<Server_Player *> _players, int _amount) : players(std::move(_players)), amount(_amount)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (Server_Player *p : players) {
            mutators::changeLife(p, ges, amount, &undoSteps);
        }
    }

private:
    QList<Server_Player *> players;
    int amount;
};

/// t5b: a Mill link of a DamageDone replacement body. Like Step::Mill, each card goes through the graveyard
/// replacements: a redirect changes where it goes and is recorded as MillExile with that zone, so undo finds it.
class MillBodyEffect : public PlannedEffect
{
public:
    MillBodyEffect(QList<Server_Player *> _players,
                   int _amount,
                   const rules::CardScriptLibrary *_library,
                   QList<Server_Player *> _allPlayers)
        : players(std::move(_players)), amount(_amount), library(_library), allPlayers(std::move(_allPlayers))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (Server_Player *p : players) {
            Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
            Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
            if (!deck || !grave) {
                continue;
            }
            ResolveUndoStep step;
            step.playerId = p->getPlayerId();
            bool shuffleLibrary = false;
            for (int c = 0; c < amount && !deck->getCards().isEmpty(); ++c) {
                Server_Card *milled = deck->getCards().at(0);
                // Judged against the board as it is now, card by card.
                const effectsupport::MoveVerdict verdict =
                    effectsupport::automatedMove(*library, allPlayers, milled, p, p, QStringLiteral("Library"),
                                                 QStringLiteral("Graveyard"))
                        .verdict;
                // A blocker that turned up since planning, or a library-top redirect: to the graveyard.
                const bool toLibrary = verdict.zone == QLatin1String(ZoneNames::DECK);
                Server_CardZone *to = nullptr;
                if (!verdict.blocker && verdict.redirector &&
                    (!toLibrary || verdict.libraryPosition == -1 || verdict.shuffle)) {
                    to = p->getZones().value(verdict.zone);
                }
                const bool isRedirected = to != nullptr;
                shuffleLibrary = shuffleLibrary || (isRedirected && verdict.shuffle);
                CardToMove top;
                top.set_card_id(0); // the library is addressed by position, not card id
                if (mutators::moveCard(p, ges, deck, {&top}, isRedirected ? to : grave,
                                       isRedirected && toLibrary && !verdict.shuffle ? -1 : 0, 0) != Response::RespOk) {
                    break; // record only the cards that actually moved
                }
                // One undo step per run of cards with the same destination, so undoing them in reverse order
                // rebuilds the library as it was.
                const ResolveUndoStep::Kind kind = isRedirected ? ResolveUndoStep::MillExile : ResolveUndoStep::Mill;
                const QString zoneName = isRedirected ? verdict.zone : QString();
                if ((step.kind != kind || step.data.value(QStringLiteral("zone")).toString() != zoneName) &&
                    !step.milledCardIds.isEmpty()) {
                    undoSteps.append(step);
                    step.milledCardIds.clear();
                    step.data.clear();
                }
                step.kind = kind;
                if (isRedirected) {
                    step.data.insert(QStringLiteral("zone"), zoneName);
                }
                step.milledCardIds.append(milled->getId());
            }
            if (!step.milledCardIds.isEmpty()) {
                undoSteps.append(step);
            }
            if (shuffleLibrary) {
                // The shuffle handler's undo keeps the order from before it, so the mill undo can put the cards
                // back on top afterwards.
                Server_CardZone *millDeck = p->getZones().value(ZoneNames::DECK);
                QVariantList order;
                for (const Server_Card *card : millDeck ? millDeck->getCards() : QList<Server_Card *>()) {
                    order.append(card->getId());
                }
                Command_Shuffle shuffleCmd;
                shuffleCmd.set_zone_name(ZoneNames::DECK);
                ResponseContainer shuffleRc(0);
                p->cmdShuffle(shuffleCmd, shuffleRc, ges);
                ResolveUndoStep shuffleStep =
                    effecthandlers::handlerStep(QStringLiteral("Shuffle"), p->getPlayerId(), -1);
                shuffleStep.data.insert(QStringLiteral("order"), order);
                undoSteps.append(shuffleStep);
            }
        }
    }

private:
    QList<Server_Player *> players;
    int amount;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> allPlayers;
};

/// t5b: a Draw link of a DamageDone replacement body.
class DrawBodyEffect : public PlannedEffect
{
public:
    DrawBodyEffect(QList<Server_Player *> _players, int _amount) : players(std::move(_players)), amount(_amount)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (Server_Player *p : players) {
            if (p->getZones().value(ZoneNames::HAND)) {
                p->drawCardsWithUndo(ges, amount, &undoSteps);
            }
        }
    }

private:
    QList<Server_Player *> players;
    int amount;
};

/// t5b: a PutCounter link of a DamageDone replacement body. The counters land on @p card; counter replacement
/// (CR 614.5) applies like it does to any other counter placement.
class PutCounterBodyEffect : public PlannedEffect
{
public:
    PutCounterBodyEffect(Server_Game *_game,
                         const rules::CardScriptLibrary *_library,
                         Server_Player *_controller,
                         Server_Card *_card,
                         QString _counterType,
                         int _amount,
                         bool _movedCard = false)
        : game(_game), library(_library), controller(_controller), card(_card), counterType(std::move(_counterType)),
          amount(_amount), movedCard(_movedCard)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *battlefield = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        // A Moved body's follow-up names the card that moved ("exile it instead and put a counter on it"): the card
        // is already where the move sent it, and a counter on a card in exile stays while the card does.
        const bool inMovedZone = movedCard && zone && zone->getName() == QLatin1String(ZoneNames::EXILE);
        if (!battlefield || (zone->getName() != QLatin1String(ZoneNames::TABLE) && !inMovedZone)) {
            return;
        }
        const QString kind = Server_Card::normalizeCounterType(counterType);
        const QList<Server_Player *> livePlayers = serverrules::livePlayers(game);
        // #2297: the counters are an AddCounter event. A counter line the server can't apply to it keeps this by
        // hand: nothing is placed and the gap is recorded.
        if (const effectsupport::EventGateResult gate =
                effectsupport::counterGate(game, *library, livePlayers,
                                           effectsupport::CounterPlacement::onCard(card, battlefield, kind, controller),
                                           nameOf(card), QStringLiteral("PutCounter"));
            !gate.allowed()) {
            return;
        }
        const int landing =
            effectsupport::replacedCounterCount(*library, livePlayers, card, battlefield, kind, amount, controller);
        if (landing <= 0) {
            return;
        }
        const int before = card->getCounter(card->counterIdForType(kind));
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = battlefield->getPlayerId();
        if (mutators::setCardCounterByType(ges, battlefield->getPlayerId(), zone, card, kind, before + landing,
                                           &step)) {
            if (inMovedZone) {
                step.counterZone = zone->getName();
            }
            undoSteps.append(step);
        }
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Server_Player *controller;
    Server_Card *card;
    QString counterType;
    int amount;
    bool movedCard;
};

/// t5b: a RemoveCounter link of a DamageDone replacement body. It takes counters off @p card through the ordinary
/// counter command, so the change is undone like any other counter step.
class RemoveCounterBodyEffect : public PlannedEffect
{
public:
    RemoveCounterBodyEffect(Server_Card *_card, QString _counterType, int _amount)
        : card(_card), counterType(std::move(_counterType)), amount(_amount)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!controller || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
            return;
        }
        effecthandlers::removeCounters(ges, controller, zone, card, Server_Card::normalizeCounterType(counterType),
                                       amount, &undoSteps);
    }

private:
    Server_Card *card;
    QString counterType;
    int amount;
};

/// t8-597: the self-exile tail of an Effect-held body: the Effect that holds the line is used up. Undo puts it back.
class RetireEffectBodyEffect : public PlannedEffect
{
public:
    RetireEffectBodyEffect(Server_Game *_game, int _effectId) : game(_game), effectId(_effectId)
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep step;
        if (effectsupport::retireEffectStatic(game, effectId, step)) {
            undoSteps.append(step);
        }
    }

private:
    Server_Game *game;
    int effectId;
};

/// t8-482: a HealDamage link of a DamageDone replacement body (Wolverine, Fierce Fighter): the damage already on
/// @p card is removed. The replacement still deals its own damage (`ReplacementResult$ Updated`), so this runs first.
class HealDamageBodyEffect : public PlannedEffect
{
public:
    explicit HealDamageBodyEffect(Server_Card *_card) : card(_card)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!controller || zone->getName() != QLatin1String(ZoneNames::TABLE) || card->getDamage() <= 0) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Damage;
        step.playerId = controller->getPlayerId();
        if (mutators::setCardDamage(controller, ges, card->getId(), 0, &step) == Response::RespOk && step.delta != 0) {
            undoSteps.append(step);
        }
    }

private:
    Server_Card *card;
};

/// T8-003: the counters a Moved body's ChangeZone puts on the card where it lands (`WithCountersType$`). They belong
/// to the move itself, not to a counter-placing effect, so no AddCounter replacement applies; the step names the zone
/// so the undo takes the counters back before the card is moved back.
class MovedCountersBodyEffect : public PlannedEffect
{
public:
    MovedCountersBodyEffect(Server_Card *_card, QString _counterType, int _amount)
        : card(_card), counterType(std::move(_counterType)), amount(_amount)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card ? card->getZone() : nullptr;
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!holder || amount <= 0) {
            return;
        }
        const QString kind = Server_Card::normalizeCounterType(counterType);
        const int before = card->getCounter(card->counterIdForType(kind));
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = holder->getPlayerId();
        if (mutators::setCardCounterByType(ges, holder->getPlayerId(), zone, card, kind, before + amount, &step)) {
            step.counterZone = zone->getName();
            undoSteps.append(step);
        }
    }

private:
    Server_Card *card;
    QString counterType;
    int amount;
};

/// S2b: deals the damage a redirect body (`ReplaceEffect | VarName$ Affected` or `ReplaceSplitDamage`) sent
/// elsewhere, through the shared DamagePlanner event path. Its prevention, replacement, amount lines, card/player
/// damage, keywords and DamageDone event are the planner's.
class RedirectDamageEffect : public PlannedEffect
{
public:
    RedirectDamageEffect(Server_Game *_game,
                         const rules::CardScriptLibrary *_library,
                         Server_Card *_source,
                         int _sourceControllerId,
                         Server_Player *_victim,
                         int _amount,
                         bool _combat,
                         bool _unpreventable = false)
        : game(_game), library(_library), source(_source), sourceControllerId(_sourceControllerId), victim(_victim),
          amount(_amount), combat(_combat), unpreventable(_unpreventable)
    {
    }
    RedirectDamageEffect(Server_Game *_game,
                         const rules::CardScriptLibrary *_library,
                         Server_Card *_source,
                         int _sourceControllerId,
                         Server_Card *_victimCard,
                         int _amount,
                         bool _combat,
                         bool _unpreventable = false)
        : game(_game), library(_library), source(_source), sourceControllerId(_sourceControllerId),
          victimCard(_victimCard), amount(_amount), combat(_combat), unpreventable(_unpreventable)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *victimPlayer = victim;
        if (!victimPlayer && victimCard) {
            Server_CardZone *zone = victimCard->getZone();
            victimPlayer = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!victimPlayer || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                return;
            }
        }
        if (!victimPlayer || !game || !library) {
            return;
        }
        damageplanner::DamageEventHit hit;
        hit.source = source;
        hit.sourceControllerId = sourceControllerId;
        hit.sourceController = qobject_cast<Server_Player *>(game->getPlayers().value(sourceControllerId, nullptr));
        hit.victim = victimPlayer;
        hit.victimCard = victimCard;
        hit.amount = amount;
        hit.combat = combat;
        hit.unpreventable = unpreventable;
        hit.redirected = true;
        if (combat && source) {
            hit.sourceAttacking = game->getCombat().findAttack(sourceControllerId, source->getId()) != nullptr;
        }
        damageplanner::DamageEventOptions options;
        options.ges = &ges;
        options.undoSteps = &undoSteps;
        options.combat = combat;
        options.noticePlayerId = victimPlayer->getPlayerId();
        options.retireSpentShields = true;
        if (const QString refusal = damageplanner::applyDamageEvent(game, *library, {hit}, options);
            !refusal.isEmpty()) {
            const QString cardName = source ? nameOf(source) : (victimCard ? nameOf(victimCard) : QString());
            gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), cardName, {}, {}, refusal,
                                   QStringLiteral("resolve"));
            ges.enqueueGameEvent(gaplog::resolveRefusedNotice(-1, cardName, {}, refusal, true), options.noticePlayerId);
        }
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Server_Card *source; ///< the damage's source (not the redirecting permanent)
    int sourceControllerId;
    Server_Player *victim = nullptr;
    Server_Card *victimCard = nullptr;
    int amount = 0;
    bool combat = false;
    bool unpreventable = false;
};

QString refuse(const ReplacementBodyRequest &request, const QString &api, const QString &reason)
{
    gaplog::noteResolveGap(request.outer.game, QStringLiteral("refused:resolve"), nameOf(request.source), {}, api,
                           reason, QStringLiteral("resolve"));
    return reason;
}

/// #2992: why Infect or Wither damage (@p kind) to @p player, or to @p card when it is given, can't be put as counters:
/// a counter line the server can't apply. @p sourceControllerId controls the damage's source. Empty when they can be
/// put, or when the damage puts no counters.
QString counterRefusal(const EffectPlanContext &ctx,
                       const effectsupport::KeywordDamage &kind,
                       const Server_Player *player,
                       const Server_Card *card,
                       int sourceControllerId)
{
    if (!ctx.library || !(card ? kind.minusCounters : kind.poison && player)) {
        return {};
    }
    if (card) {
        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
        if (facts.typesKnown && !facts.types.contains(QStringLiteral("Creature"))) {
            return {};
        }
    }
    const Server_Player *putter = nullptr;
    for (const Server_Player *p : ctx.players) {
        putter = p->getPlayerId() == sourceControllerId ? p : putter;
    }
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    const Server_Card *replacer = effectsupport::counterBlocker(
        *ctx.library, ctx.players,
        card ? effectsupport::CounterPlacement::onCard(
                   card, zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr,
                   QStringLiteral("M1M1"), putter)
             : effectsupport::CounterPlacement::onPlayer(player, QStringLiteral("poison"), putter));
    return replacer ? QStringLiteral("%1 changes how counters are put; deal the damage by hand").arg(nameOf(replacer))
                    : QString();
}

/// S3: the keywords the real damage source has now, read through factsOf (grants and WitherDamage included). Returns
/// why the server can't tell them, or an empty string.
QString sourceKeywordDamage(Server_Game *game,
                            const rules::CardScriptLibrary *library,
                            const Server_Card *source,
                            effectsupport::KeywordDamage &out)
{
    out = effectsupport::KeywordDamage();
    if (!game || !library || !source) {
        return {};
    }
    const rules::CardFacts facts = serverrules::factsOf(*library, source, true, false);
    QStringList keywords;
    if (facts.keywordsKnown) {
        keywords = facts.keywords;
    } else {
        // A token without a script (or a card the facts cannot read) has no printed keywords; combat keywords still
        // read its state and report unknown only when a keyword line can't be evaluated, as prepareDamageHits does.
        bool unknown = false;
        keywords = combatKeywordsOf(*library, source, &unknown);
        if (unknown) {
            return QStringLiteral("can't tell what %1 does when it deals damage; deal it by hand").arg(nameOf(source));
        }
    }
    if (serverrules::witherDamageActive(game, *library)) {
        keywords.append(QStringLiteral("Wither")); // T8-848: a WitherDamage static
    }
    out = effectsupport::keywordDamageOf(keywords);
    return {};
}

/// S2b: plans the one effect of a redirect body: who the damage is dealt to instead.
QString planRedirectDamage(const ReplacementBodyRequest &request, QList<std::shared_ptr<PlannedEffect>> &out)
{
    using Body = rules::ReplacementSpec::DamageBody;
    const int amount = request.replacedAmount;
    if (amount <= 0) {
        return refuse(request, {}, QStringLiteral("this redirect has no damage amount the server can read"));
    }
    const int send = request.spec.damageBody.split > 0 ? qMin(request.spec.damageBody.split, amount) : amount;
    // T8-543: Infect and Wither change the redirected damage into counters; only commander damage (a counter the
    // redirect doesn't track) stays manual.
    effectsupport::KeywordDamage keywordDamage;
    if (Server_Card *damageSource = request.replacedSourceCard) {
        if (const QString reason =
                sourceKeywordDamage(request.outer.game, request.outer.library, damageSource, keywordDamage);
            !reason.isEmpty()) {
            return refuse(request, {}, reason);
        }
        if (damageSource->isCommander()) {
            return refuse(request, {},
                          QStringLiteral("this redirected damage from %1 is commander damage, which the server "
                                         "doesn't apply; deal it by hand")
                              .arg(nameOf(damageSource)));
        }
    }
    // A RedirectDamageEffect deals the damage when the plan runs; check the hit now so a refusal (e.g. two
    // "put counters instead" lines on the destination) refuses the resolve out loud instead of doing nothing.
    const auto checkRedirect = [&](Server_Player *player, Server_Card *card) -> QString {
        if (request.captureRedirect || !request.outer.game || !request.outer.library) {
            return {};
        }
        Server_Player *victimPlayer = player;
        if (!victimPlayer && card) {
            Server_CardZone *zone = card->getZone();
            victimPlayer = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!victimPlayer || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                return {};
            }
        }
        if (!victimPlayer) {
            return {};
        }
        damageplanner::DamageEventHit hit;
        hit.source = request.replacedSourceCard;
        hit.sourceControllerId = request.replacedSourceControllerId;
        hit.sourceController = qobject_cast<Server_Player *>(
            request.outer.game->getPlayers().value(request.replacedSourceControllerId, nullptr));
        hit.victim = victimPlayer;
        hit.victimCard = card;
        hit.amount = send;
        hit.combat = request.combat;
        hit.unpreventable = request.unpreventable;
        hit.redirected = true;
        if (request.combat && request.replacedSourceCard) {
            hit.sourceAttacking =
                request.outer.game->getCombat().findAttack(request.replacedSourceControllerId,
                                                           request.replacedSourceCard->getId()) != nullptr;
        }
        damageplanner::DamageEventOptions options;
        options.combat = request.combat;
        return damageplanner::checkDamageEvent(request.outer.game, *request.outer.library, {hit}, options);
    };
    const auto captureOrPlan = [&](Server_Player *player, Server_Card *card) {
        if (request.captureRedirect) {
            if (request.redirectPlayerOut) {
                *request.redirectPlayerOut = player;
            }
            if (request.redirectCardOut) {
                *request.redirectCardOut = card;
            }
            if (request.redirectAmountOut) {
                *request.redirectAmountOut = send;
            }
            return;
        }
        if (player) {
            out.append(std::make_shared<BodyEffect>(
                request.outer.game,
                std::make_shared<RedirectDamageEffect>(request.outer.game, request.outer.library,
                                                       request.replacedSourceCard, request.replacedSourceControllerId,
                                                       player, send, request.combat, request.unpreventable)));
        } else if (card) {
            out.append(std::make_shared<BodyEffect>(
                request.outer.game,
                std::make_shared<RedirectDamageEffect>(request.outer.game, request.outer.library,
                                                       request.replacedSourceCard, request.replacedSourceControllerId,
                                                       card, send, request.combat, request.unpreventable)));
        }
    };
    const auto contestedPrevention = [&](Server_Player *player, Server_Card *card) -> QString {
        if (!request.outer.game || !request.outer.library) {
            return {};
        }
        QString by;
        effectsupport::PreventingEffect once;
        if (effectsupport::effectPreventsDamage(request.outer.game, *request.outer.library, request.replacedSourceCard,
                                                request.replacedSourceControllerId, player, card, send, request.combat,
                                                &by, &once) &&
            once.contested) {
            return refuse(request, {},
                          QStringLiteral("%1 and another prevention would both stop this damage; "
                                         "resolve it by hand")
                              .arg(by));
        }
        return {};
    };
    const auto planFor = [&](Server_Player *player) -> QString {
        if (keywordDamage.poison && player->getPoisonCounterId() < 0) {
            return refuse(
                request, {},
                QStringLiteral("%1 has no poison counter; deal the damage by hand").arg(player->getPlayerName()));
        }
        if (const QString reason = contestedPrevention(player, nullptr); !reason.isEmpty()) {
            return reason;
        }
        if (const QString reason =
                counterRefusal(request.outer, keywordDamage, player, nullptr, request.replacedSourceControllerId);
            !reason.isEmpty()) {
            return refuse(request, {}, reason);
        }
        if (const QString reason = checkRedirect(player, nullptr); !reason.isEmpty()) {
            return refuse(request, {}, reason);
        }
        captureOrPlan(player, nullptr);
        return {};
    };
    const auto planForCard = [&](Server_Card *card) -> QString {
        if (const QString reason = contestedPrevention(nullptr, card); !reason.isEmpty()) {
            return reason;
        }
        if (const QString reason =
                counterRefusal(request.outer, keywordDamage, nullptr, card, request.replacedSourceControllerId);
            !reason.isEmpty()) {
            return refuse(request, {}, reason);
        }
        if (const QString reason = checkRedirect(nullptr, card); !reason.isEmpty()) {
            return refuse(request, {}, reason);
        }
        captureOrPlan(nullptr, card);
        return {};
    };
    // t8-627: "the next N damage" sent on by an Effect uses the Effect up: the redirect retires it once N was sent.
    const auto retireWhenUsedUp = [&]() {
        if (request.retireEffectId >= 0 && request.spec.damageBody.split > 0 &&
            amount >= request.spec.damageBody.split) {
            out.append(std::make_shared<BodyEffect>(
                request.outer.game,
                std::make_shared<RetireEffectBodyEffect>(request.outer.game, request.retireEffectId)));
        }
    };
    switch (request.spec.damageBody.redirectTo) {
        case Body::Holder: {
            const QString reason = planForCard(request.source);
            if (reason.isEmpty()) {
                retireWhenUsedUp();
            }
            return reason;
        }
        case Body::Controller: {
            const QString reason = planFor(request.controller);
            if (reason.isEmpty()) {
                retireWhenUsedUp();
            }
            return reason;
        }
        case Body::SourceController: {
            Server_Player *who = nullptr;
            for (Server_Player *p : request.outer.players) {
                if (p->getPlayerId() == request.replacedSourceControllerId) {
                    who = p;
                }
            }
            if (!who) {
                return refuse(request, {},
                              QStringLiteral("the controller of the damage's source can't be found; deal it by hand"));
            }
            return planFor(who);
        }
        case Body::VictimController: {
            // t8-904: the damaged card's controller (the player whose battlefield holds it).
            if (!request.replacedPlayer) {
                return refuse(request, {},
                              QStringLiteral("the controller of the damaged card can't be found; deal it by hand"));
            }
            return planFor(request.replacedPlayer);
        }
        case Body::AttachedTo: {
            // t6-repl-dmg-redirect: Pariah / Pariah's Shield send the damage to what the aura or equipment enchants
            // or equips.
            Server_Card *host = request.source ? request.source->getParentCard() : nullptr;
            if (!host || !host->getZone() || host->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                return refuse(
                    request, {},
                    QStringLiteral("the permanent this redirect is attached to can't be found; deal it by hand"));
            }
            return planForCard(host);
        }
        case Body::Remembered: {
            // S5b: an Effect's memory lives in its EffectStatic, not on the source card; the caller passes it in.
            const QList<Server_Card *> cards =
                request.hasRemembered ? request.rememberedCards : request.source->getRememberedCards();
            const QList<int> ids =
                request.hasRemembered ? request.rememberedPlayers : request.source->getRememberedPlayers();
            QList<Server_Player *> rememberedPlayers;
            for (int id : ids) {
                for (Server_Player *p : request.outer.players) {
                    if (p->getPlayerId() == id) {
                        rememberedPlayers.append(p);
                    }
                }
            }
            if (cards.size() + rememberedPlayers.size() != 1) {
                return refuse(request, {},
                              QStringLiteral("%1 remembers %2 things, so the damage stays where it is; deal it by hand")
                                  .arg(nameOf(request.source))
                                  .arg(cards.size() + rememberedPlayers.size()));
            }
            const QString reason = cards.size() == 1 ? planForCard(cards.first()) : planFor(rememberedPlayers.first());
            if (reason.isEmpty()) {
                retireWhenUsedUp(); // t8-919: "the next 1 damage" sent on to what the Effect remembers
            }
            return reason;
        }
    }
    return refuse(request, {}, QStringLiteral("this redirect names no place the server can read"));
}

/// The DamageBodyLine of @p face that sends damage to the same place @p body does, or the run chain of the same
/// shape.
std::optional<rules::ReplacementSpec> redirectSpecOf(const rules::CardFace &face,
                                                     const rules::ReplacementSpec::DamageBody &body)
{
    for (const rules::ScriptAbility &line : face.replacements) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        if (spec.kind != rules::ReplacementSpec::DamageBodyLine) {
            continue;
        }
        if (body.api == rules::ReplacementSpec::DamageBody::Chain) {
            if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain) {
                return spec;
            }
            continue;
        }
        if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect &&
            spec.damageBody.redirectTo == body.redirectTo && spec.damageBody.split == body.split) {
            return spec;
        }
    }
    return std::nullopt;
}

/// The draw check for a Draw of a body chain: the line this body came from (and the lines already used) can't apply
/// again (CR 614.5), the body's depth, and the cards the chain already planned off the drawer's library and hand.
void fillBodyDrawCheck(const ReplacementBodyRequest &request,
                       const QHash<const Server_Player *, QList<Server_Card *>> *plannedDrawn,
                       const ChainLibraryUse &use,
                       const Server_Player *p,
                       effectsupport::DrawCheckContext &dctx)
{
    const auto plannedFor = [&](const Server_Player *player) {
        const int planned = plannedDrawn ? int(plannedDrawn->value(player).size()) : 0;
        const int takenBefore = request.libraryTakenBefore ? request.libraryTakenBefore->value(player) : planned;
        const int drawn = planned + use.drawn.value(player);
        return effectsupport::PlannedDraws{drawn, -(takenBefore + use.drawn.value(player) + use.milled.value(player)),
                                           drawn};
    };
    if (request.usedReplacements) {
        dctx.usedReplacements = *request.usedReplacements;
    }
    if (request.source) {
        // The line this body came from is used for the new draw too, whether it is one of the face's
        // replacements or a held line (-1: an Effect's or a static's grant).
        dctx.usedReplacements.insert({request.source, request.source->getZoneChanges(), request.lineIndex});
    }
    dctx.bodyDepth = 1;
    const effectsupport::PlannedDraws own = plannedFor(p);
    dctx.handSizeDelta = own.hand;
    dctx.librarySizeDelta = own.library;
    dctx.drawnThisTurnDelta = own.drawnThisTurn;
    for (const Server_Player *other : request.outer.players) {
        if (other != p) {
            dctx.others.insert(other, plannedFor(other));
        }
    }
    // The body runs in place of another event, so whether this is a player's first draw of the draw step, or what
    // their hand holds when it happens, is not read from the board.
    dctx.assumeUnknownDrawStep = true;
    dctx.assumeUnknownHand = true;
}

/// #2054: plans a Draw link of a body chain through the draw gate, like any other draw instruction: the line this body
/// came from is already used (CR 614.5), and a replacement of the new draw applies. A draw the gate leaves manual, or
/// that another body or a life loss would change, refuses the chain.
QString planChainDraw(const ReplacementBodyRequest &request,
                      const EffectPlanContext &ctx,
                      const QList<Server_Player *> &named,
                      int amount,
                      ChainLibraryUse &use,
                      QList<std::shared_ptr<PlannedEffect>> &out,
                      bool remember = false)
{
    if (!ctx.library) {
        return QStringLiteral("this draw can't be checked for replacements; draw by hand");
    }
    const auto playerNamed = [&](const Server_Player *wanted) -> Server_Player * {
        for (Server_Player *candidate : ctx.players) {
            if (candidate == wanted) {
                return candidate;
            }
        }
        return nullptr;
    };
    for (Server_Player *p : named) {
        effectsupport::DrawCheckContext dctx;
        fillBodyDrawCheck(request, ctx.plannedDrawn, use, p, dctx);
        const effectsupport::DrawReplacementPlan plan = effectsupport::planDrawReplacement(
            ctx.game, *ctx.library, p, amount, dctx, effectsupport::DrawBodies::Allow);
        if (plan.refusedBy) {
            return plan.refusalReason;
        }
        if (plan.loseLife > 0) {
            return QStringLiteral("this draw also loses life; draw by hand");
        }
        const auto addDraw = [&](Server_Player *who, int draws) {
            if (remember && ctx.remembered) {
                ctx.remembered->produced = true; // "nobody drew" still remembers an empty set
            }
            if (draws <= 0) {
                return;
            }
            if (remember && ctx.remembered) {
                // RememberDrawn$: the top cards this draw takes, after the ones the plan already takes off.
                const Server_CardZone *deck = who->getZones().value(ZoneNames::DECK);
                const int start =
                    (request.libraryTakenBefore ? request.libraryTakenBefore->value(who)
                                                : (ctx.plannedDrawn ? int(ctx.plannedDrawn->value(who).size()) : 0)) +
                    use.drawn.value(who) + use.milled.value(who);
                const int size = deck ? int(deck->getCards().size()) : 0;
                for (int i = start; i < std::min(size, start + draws); ++i) {
                    ctx.remembered->cards.append(deck->getCards().at(i));
                }
            }
            out.append(std::make_shared<BodyEffect>(
                request.outer.game, std::make_shared<DrawBodyEffect>(QList<Server_Player *>{who}, draws)));
            use.drawn[who] += draws;
            use.used.insert(who);
        };
        if (plan.outcomes.isEmpty()) {
            addDraw(p, plan.draws);
            continue;
        }
        for (const effectsupport::DrawOutcome &outcome : plan.outcomes) {
            if (outcome.body) {
                return QStringLiteral("%1 may change this draw; draw by hand").arg(nameOf(outcome.body));
            }
            Server_Player *who = outcome.drawer ? playerNamed(outcome.drawer) : p;
            if (!who) {
                return QStringLiteral("this draw is replaced by a player the server can't find; draw by hand");
            }
            addDraw(who, outcome.draws);
        }
    }
    return {};
}

/// t5b: plans one link of a DamageDone run chain. Token and Dig links go through the effect registry; the
/// players-only links are planned here since the resolver runs them itself (no handler family).
QString planDamageChainLink(const ReplacementBodyRequest &request,
                            const rules::ScriptAbility &link,
                            const EffectPlanContext &ctx,
                            ChainLibraryUse &use,
                            QList<std::shared_ptr<PlannedEffect>> &out)
{
    const rules::ReplacementBodyLinkSpec linkSpec{link};
    if (link.api == QLatin1String("PutCounter")) {
        const QString who = linkSpec.defined().trimmed();
        QList<EffectTarget> cards;
        if (const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(who.isEmpty() ? QStringLiteral("Self") : who), ctx, ZoneNames::TABLE, cards);
            !reason.isEmpty()) {
            return reason;
        }
        if (cards.size() != 1) {
            return QStringLiteral("this puts counters on %1 cards; put them on by hand").arg(cards.size());
        }
        const auto read = effectsupport::readCount(link, QStringLiteral("CounterNum"), ctx, QStringLiteral("1"));
        if (!read) {
            return QStringLiteral("this counter amount is not one the server can read; put them on by hand");
        }
        if (*read == 0) {
            return {};
        }
        const int amount = *read;
        const QString type = linkSpec.counterType().trimmed();
        if (type.isEmpty()) {
            return QStringLiteral("this counter has no type; put it on by hand");
        }
        Server_Card *const placed = cards.first().card;
        // The follow-up of a Moved body (no allow list, no line of its own) puts counters on the card it moved.
        const bool movedBody = !request.enforceAllowList && request.lineIndex < 0 &&
                               request.seededRemembered.contains(placed) && who == QLatin1String("Remembered");
        if (ctx.library) {
            // #2297: the counters are an AddCounter event, so its gate is checked before anything is planned. A
            // counter line the server can't apply refuses the resolve; the caller records the gap.
            if (const effectsupport::EventGateResult gate = effectsupport::counterGate(
                    nullptr, *ctx.library, ctx.players,
                    effectsupport::CounterPlacement::onCard(placed, cards.first().controller, type, request.controller),
                    nameOf(request.source), link.api);
                !gate.allowed()) {
                return gate.reason;
            }
        }
        out.append(std::make_shared<BodyEffect>(request.outer.game,
                                                std::make_shared<PutCounterBodyEffect>(request.outer.game, ctx.library,
                                                                                       request.controller, placed, type,
                                                                                       amount, movedBody)));
        return {};
    }
    if (link.api == QLatin1String("DealDamage")) {
        // t5b: the reflected damage goes to a player the body names; a creature's damage keeps its own path.
        const QString who = linkSpec.defined().trimmed();
        // t8-831: a link gated on the damage's source being a creature / a noncreature (Comeuppance). The source's
        // types are read from the card dealing the damage; a damage source with no card (an emblem) is no creature.
        const QString present = linkSpec.conditionPresent().trimmed();
        const bool sourceIsCreature = [&]() {
            if (!request.replacedSourceCard || !request.outer.library) {
                return false;
            }
            const rules::CardFacts facts =
                serverrules::factsOf(*request.outer.library, request.replacedSourceCard, true);
            return facts.typesKnown && facts.types.contains(QStringLiteral("Creature"));
        }();
        if (!present.isEmpty()) {
            if (request.replacedSourceCard) {
                const rules::CardFacts sourceFacts =
                    request.outer.library
                        ? serverrules::factsOf(*request.outer.library, request.replacedSourceCard, true)
                        : rules::CardFacts();
                if (!request.outer.library || !sourceFacts.typesKnown) {
                    return QStringLiteral("this damage reads its source's types, which the server can't read; deal it "
                                          "by hand");
                }
            }
            if ((present == QLatin1String("Card.Creature")) != sourceIsCreature) {
                return {}; // the gate is closed: this link deals nothing
            }
        }
        if (who == QLatin1String("Remembered") && request.heldEffectId >= 0) {
            // t8-832: an Effect's "deals N damage instead" (Words of War): to the one thing the Effect remembers, from
            // the card the Effect imprinted. The Effect's source is that card only when it imprinted itself.
            if (!request.hasRemembered || !request.source || !request.controller || !request.outer.game ||
                linkSpec.damageSource().trimmed() != QLatin1String("Imprinted")) {
                return QStringLiteral("this damage has a source the server can't name; deal it by hand");
            }
            bool imprintsSource = false;
            for (const EffectStatic &held : request.outer.game->getEffectStatics()) {
                if (held.id != request.heldEffectId) {
                    continue;
                }
                for (const RememberedObject &imprinted : held.imprinted) {
                    imprintsSource = imprintsSource || (imprinted.card == request.source);
                }
            }
            if (!imprintsSource) {
                return QStringLiteral("this damage comes from a card other than the one the effect holds; deal it by "
                                      "hand");
            }
            QList<Server_Player *> rememberedPlayers;
            for (const int id : request.rememberedPlayers) {
                for (Server_Player *candidate : request.outer.players) {
                    if (candidate->getPlayerId() == id) {
                        rememberedPlayers.append(candidate);
                    }
                }
            }
            if (request.rememberedCards.size() + rememberedPlayers.size() != 1) {
                return QStringLiteral("%1 remembers %2 things, so the damage has no one target; deal it by hand")
                    .arg(nameOf(request.source))
                    .arg(request.rememberedCards.size() + rememberedPlayers.size());
            }
            const auto read = effectsupport::readCount(link, QStringLiteral("NumDmg"), ctx);
            if (!read) {
                return QStringLiteral("this damage has an amount the server can't work out; deal it by hand");
            }
            if (*read == 0) {
                return {}; // 0 damage is no damage (CR 120.8)
            }
            const int rememberedAmount = *read;
            effectsupport::KeywordDamage sourceKeywords;
            if (const QString reason =
                    sourceKeywordDamage(request.outer.game, request.outer.library, request.source, sourceKeywords);
                !reason.isEmpty()) {
                return reason;
            }
            const int sourceController = request.controller->getPlayerId();
            if (request.rememberedCards.size() == 1) {
                Server_Card *const victimCard = request.rememberedCards.first();
                Server_CardZone *const zone = victimCard ? victimCard->getZone() : nullptr;
                if (!victimCard || !zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    return {}; // the permanent left the battlefield: nothing to damage
                }
                // CR 120.1a, 120.3c: only a creature takes marked damage; a planeswalker or battle loses counters.
                // An Effect-held damage body leaves that counter loss to the table.
                if (!request.outer.library) {
                    return QStringLiteral("this damage needs the card's types, which the server can't read; deal it "
                                          "by hand");
                }
                const rules::CardFacts victimFacts = serverrules::factsOf(
                    *request.outer.library, victimCard, victimCard->getZone()->getPlayer() == request.controller);
                if (!victimFacts.typesKnown) {
                    return QStringLiteral("%1's types are unknown to the server; deal the damage by hand")
                        .arg(nameOf(victimCard));
                }
                if (victimFacts.types.contains(QStringLiteral("Planeswalker")) ||
                    victimFacts.types.contains(QStringLiteral("Battle"))) {
                    return QStringLiteral("%1 takes this damage as removed counters; deal it by hand")
                        .arg(nameOf(victimCard));
                }
                if (!victimFacts.types.contains(QStringLiteral("Creature"))) {
                    return {}; // no longer a creature: the damage is dealt to nothing
                }
                if (const QString reason =
                        counterRefusal(request.outer, sourceKeywords, nullptr, victimCard, sourceController);
                    !reason.isEmpty()) {
                    return reason;
                }
                // A shield counter prevents the damage when it is dealt (usePreventShields), so none is planned.
                if (request.outer.markDamaged && request.outer.library &&
                    !effectsupport::shieldCounterPrevents(request.outer.game, *request.outer.library, request.source,
                                                          sourceController, victimCard)) {
                    request.outer.markDamaged(victimCard, rememberedAmount);
                }
                out.append(std::make_shared<BodyEffect>(
                    request.outer.game, std::make_shared<RedirectDamageEffect>(
                                            request.outer.game, request.outer.library, request.source, sourceController,
                                            victimCard, rememberedAmount, false, request.unpreventable)));
                return {};
            }
            Server_Player *const victim = rememberedPlayers.first();
            if (sourceKeywords.poison && victim->getPoisonCounterId() < 0) {
                return QStringLiteral("%1 has no poison counter; deal the damage by hand").arg(victim->getPlayerName());
            }
            if (const QString reason = counterRefusal(request.outer, sourceKeywords, victim, nullptr, sourceController);
                !reason.isEmpty()) {
                return reason;
            }
            out.append(std::make_shared<BodyEffect>(
                request.outer.game, std::make_shared<RedirectDamageEffect>(
                                        request.outer.game, request.outer.library, request.source, sourceController,
                                        victim, rememberedAmount, false, request.unpreventable)));
            return {};
        }
        if (who == QLatin1String("ReplacedSource")) {
            Server_Card *const victimCard = request.replacedSourceCard;
            Server_CardZone *const zone = victimCard ? victimCard->getZone() : nullptr;
            Server_Player *const owner = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!victimCard || !owner || zone->getName() != QLatin1String(ZoneNames::TABLE) || !request.source ||
                !request.controller) {
                return {}; // the creature left the battlefield: nothing to damage
            }
            const auto read = effectsupport::readCount(link, QStringLiteral("NumDmg"), ctx);
            if (!read) {
                return QStringLiteral("this damage has an amount the server can't work out; deal it by hand");
            }
            if (*read == 0) {
                return {}; // 0 damage is no damage (CR 120.8)
            }
            const int cardAmount = *read;
            effectsupport::KeywordDamage sourceKeywords;
            if (const QString reason =
                    sourceKeywordDamage(request.outer.game, request.outer.library, request.source, sourceKeywords);
                !reason.isEmpty()) {
                return reason;
            }
            if (const QString reason = counterRefusal(request.outer, sourceKeywords, nullptr, victimCard,
                                                      request.controller->getPlayerId());
                !reason.isEmpty()) {
                return reason;
            }
            // The creature joins the resolve's lethal-damage pass, planned before this effect runs.
            // A shield counter prevents the damage when it is dealt (usePreventShields), so none is planned.
            if (request.outer.markDamaged && request.outer.library &&
                !effectsupport::shieldCounterPrevents(request.outer.game, *request.outer.library, request.source,
                                                      request.controller->getPlayerId(), victimCard)) {
                request.outer.markDamaged(victimCard, cardAmount);
            }
            out.append(std::make_shared<BodyEffect>(
                request.outer.game,
                std::make_shared<RedirectDamageEffect>(request.outer.game, request.outer.library, request.source,
                                                       request.controller->getPlayerId(), victimCard, cardAmount, false,
                                                       request.unpreventable)));
            return {};
        }
        const QList<Server_Player *> named = ctx.definedPlayers ? ctx.definedPlayers(who) : QList<Server_Player *>();
        if (named.size() != 1) {
            return QStringLiteral("this reflected damage names no single player; deal it by hand");
        }
        const auto read = effectsupport::readCount(link, QStringLiteral("NumDmg"), ctx);
        if (!read) {
            return QStringLiteral("this reflected damage has an amount the server can't work out; deal it by hand");
        }
        if (*read == 0) {
            return {}; // 0 damage is no damage (CR 120.8)
        }
        const int amount = *read;
        // t8-613: DamageSource$ EffectSource: the replacing Effect's card deals it, with its own keywords.
        const bool fromEffect = linkSpec.damageSource().trimmed() == QLatin1String("EffectSource");
        if (fromEffect && (!request.source || !request.controller)) {
            return QStringLiteral("this reflected damage has no source card the server can name; deal it by hand");
        }
        Server_Card *const damageSource = fromEffect ? request.source : request.replacedSourceCard;
        const int damageSourceController =
            fromEffect ? request.controller->getPlayerId() : request.replacedSourceControllerId;
        effectsupport::KeywordDamage keywordDamage;
        if (const QString reason =
                sourceKeywordDamage(request.outer.game, request.outer.library, damageSource, keywordDamage);
            !reason.isEmpty()) {
            return reason;
        }
        if (keywordDamage.poison && named.first()->getPoisonCounterId() < 0) {
            return QStringLiteral("%1 has no poison counter; deal the damage by hand")
                .arg(named.first()->getPlayerName());
        }
        if (const QString reason =
                counterRefusal(request.outer, keywordDamage, named.first(), nullptr, damageSourceController);
            !reason.isEmpty()) {
            return reason;
        }
        out.append(std::make_shared<BodyEffect>(
            request.outer.game,
            std::make_shared<RedirectDamageEffect>(request.outer.game, request.outer.library, damageSource,
                                                   damageSourceController, named.first(), amount,
                                                   fromEffect ? false : request.combat, request.unpreventable)));
        return {};
    }
    if (link.api == QLatin1String("HealDamage")) {
        const QString who = linkSpec.defined().trimmed();
        QList<EffectTarget> cards;
        if (const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(who.isEmpty() ? QStringLiteral("Self") : who), ctx, ZoneNames::TABLE, cards);
            !reason.isEmpty()) {
            return reason;
        }
        if (cards.size() != 1 || !cards.first().card) {
            return QStringLiteral("this healing names %1 cards; heal them by hand").arg(cards.size());
        }
        out.append(std::make_shared<BodyEffect>(request.outer.game,
                                                std::make_shared<HealDamageBodyEffect>(cards.first().card)));
        return {};
    }
    if (link.api == QLatin1String("RemoveCounter")) {
        const QString type = linkSpec.counterType().trimmed();
        const auto read = effectsupport::readCount(link, QStringLiteral("CounterNum"), ctx, QStringLiteral("1"));
        if (type.isEmpty() || !read) {
            return QStringLiteral("this counter removal has an amount the server can't work out; do it by hand");
        }
        const int amount = *read;
        const QString who = linkSpec.defined().trimmed();
        QList<EffectTarget> cards;
        if (const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(who.isEmpty() ? QStringLiteral("Self") : who), ctx, ZoneNames::TABLE, cards);
            !reason.isEmpty()) {
            return reason;
        }
        if (cards.size() != 1) {
            return QStringLiteral("this removes counters from %1 cards; do it by hand").arg(cards.size());
        }
        if (linkSpec.rememberRemoved().trimmed() == QLatin1String("True")) {
            const int counterId = cards.first().card->counterIdForType(Server_Card::normalizeCounterType(type));
            use.removedFrom = cards.first().card;
            use.removedBefore = counterId < 0 ? 0 : cards.first().card->getCounter(counterId);
            use.removedWanted = amount;
        }
        if (amount == 0) {
            return {}; // nothing is taken off; a later "for each removed" link reads 0 wanted
        }
        out.append(std::make_shared<BodyEffect>(
            request.outer.game, std::make_shared<RemoveCounterBodyEffect>(cards.first().card, type, amount)));
        return {};
    }
    if (link.api != QLatin1String("GainLife") && link.api != QLatin1String("Mill") &&
        link.api != QLatin1String("Draw")) {
        return {};
    }
    if (link.api == QLatin1String("Draw")) {
        // A body Draw is planned here only when it is a plain, mandatory, whole draw. The handler reads the keys
        // below (it takes the RememberDrawn and abstainer forms); a body Draw that carries one without them is a
        // form nothing here reads, so it stays unsupported instead of being planned as a full draw.
        for (const char *key : {"OptionalDecider", "Upto", "Reveal"}) {
            if (linkSpec.hasNamed(QString::fromLatin1(key))) {
                return QStringLiteral("a Draw with %1$ inside a replacement body is not supported here; draw by hand")
                    .arg(QString::fromLatin1(key));
            }
        }
    }
    const QString who = linkSpec.defined(QStringLiteral("You")).trimmed();
    const QList<Server_Player *> named = ctx.definedPlayers ? ctx.definedPlayers(who) : QList<Server_Player *>();
    if (named.isEmpty()) {
        return QStringLiteral("%1 names no player the server can find; resolve it by hand").arg(link.api);
    }
    int amount = 0;
    const QString key =
        link.api == QLatin1String("GainLife") ? QStringLiteral("LifeAmount") : QStringLiteral("NumCards");
    if (!effectsupport::amountOf(link, key, ctx, &amount, QStringLiteral("1")) || amount < 0) {
        return QStringLiteral("%1 has an amount the server can't work out; resolve it by hand").arg(link.api);
    }
    if (amount == 0) {
        return {};
    }
    if (link.api == QLatin1String("GainLife")) {
        out.append(
            std::make_shared<BodyEffect>(request.outer.game, std::make_shared<GainLifeBodyEffect>(named, amount)));
    } else if (link.api == QLatin1String("Mill")) {
        out.append(std::make_shared<BodyEffect>(
            request.outer.game, std::make_shared<MillBodyEffect>(named, amount, ctx.library, request.outer.players)));
        for (const Server_Player *p : named) {
            // A mill takes at most what the library still holds after the cards already planned off it.
            const Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
            const int planned = ctx.plannedDrawn ? int(ctx.plannedDrawn->value(p).size()) : 0;
            const int takenBefore = request.libraryTakenBefore ? request.libraryTakenBefore->value(p) : planned;
            const int left = std::max(0, (deck ? int(deck->getCards().size()) : 0) - takenBefore - use.drawn.value(p) -
                                             use.milled.value(p));
            use.milled[p] += std::min(amount, left);
        }
    } else {
        // #2054: the draw goes through the draw gate (CR 614.5), not straight to the library.
        return planChainDraw(request, ctx, named, amount, use, out, linkSpec.hasRememberDrawn());
    }
    return {};
}

/// #4441: whose libraries @p link of a body uses. A form this doesn't read uses every player's. A Draw is left out: who
/// draws is known only once its own replacements are read, so it is noted where it is planned.
QSet<const Server_Player *> librariesUsedBy(const rules::ScriptAbility &link, const EffectPlanContext &ctx)
{
    const rules::ReplacementBodyLinkSpec linkSpec{link};
    static const QSet<QString> noLibrary = {"Cleanup",    "GainLife",   "PutCounter", "RemoveCounter",
                                            "HealDamage", "DealDamage", "Token",      "Discard",
                                            "WinsGame",   "LosesGame",  "Draw"};
    static const QSet<QString> ownLibrary = {"Mill", "Dig", "DigUntil"};
    static const QSet<QString> awayFromLibrary = {"Hand", "Exile", "Battlefield"};
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
    if (noLibrary.contains(link.api) || (handler && handler->leavesLibrariesAlone(link))) {
        return {};
    }
    QSet<const Server_Player *> used;
    if (ownLibrary.contains(link.api) && !linkSpec.hasDefinedPlayer() && ctx.definedPlayers) {
        for (const Server_Player *p : ctx.definedPlayers(linkSpec.defined(QStringLiteral("You")).trimmed())) {
            used.insert(p);
        }
    } else if (link.api == QLatin1String("ChangeZone") && awayFromLibrary.contains(linkSpec.destination().trimmed())) {
        // A move to the graveyard is left out: a replacement may put the card into its owner's library.
        const QString origin = linkSpec.origin().trimmed();
        if (!origin.isEmpty() && origin != QLatin1String("All") && !origin.contains(QLatin1String("Library"))) {
            return {};
        }
        if (origin == QLatin1String("Library") && ctx.caster &&
            linkSpec.defined().trimmed() == QLatin1String("TopOfLibrary")) {
            used.insert(ctx.caster); // the top card of the body controller's library (Asmodeus)
        }
    }
    if (used.isEmpty()) {
        for (const Server_Player *p : ctx.players) {
            used.insert(p);
        }
    }
    return used;
}

} // namespace

QString planReplacementBody(const ReplacementBodyRequest &request, QList<std::shared_ptr<PlannedEffect>> &out)
{
    const EffectPlanContext &outer = request.outer;
    Server_Game::ReplacementScope replacementScope(outer.game); // CR 614.1: not a triggered ability's own effect
    if (!request.spec.runChain || !request.source || !request.controller) {
        return refuse(request, {}, QStringLiteral("this replacement has no body the server can plan"));
    }
    if (request.enforceAllowList && !request.spec.bodySupported(request.face)) {
        return refuse(request, request.spec.runChain->body.api,
                      QStringLiteral("this replacement's body is not automated; resolve it by hand"));
    }
    // S2b: a redirect body is not an ordinary handler chain: the damage goes to the named entity instead.
    if (request.spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect) {
        QList<std::shared_ptr<PlannedEffect>> planned;
        if (const QString reason = planRedirectDamage(request, planned); !reason.isEmpty()) {
            return reason;
        }
        out = planned;
        return {};
    }

    // A fresh context: copying the outer one and patching it would let any field added later leak through.
    // #2054: shared, so definedPlayers (which guards copy and run later) never reads a destroyed local.
    const auto remembered = std::make_shared<RememberedCards>();
    // S2a1: the card a Moved replacement already sent elsewhere is the chain's Remembered card for its follow-ups.
    remembered->cards = request.seededRemembered;
    remembered->produced = !request.seededRemembered.isEmpty();
    // t8-484: a number an earlier part of the replacement produced (counters off a damage-removal line) is what the
    // body's `Count$RememberedNumber` / `Count$RememberedSize` read.
    if (request.seededRememberedAmount >= 0) {
        remembered->amount = request.seededRememberedAmount;
        remembered->produced = true;
    }
    // t8-438d: the number the Effect holding the line stamped (`SetChosenNumber$`), read as `Count$ChosenNumber`.
    if (request.seededChosenNumber) {
        remembered->chosenNumber = request.seededChosenNumber;
    }
    // t5b: a DamageDone body reads the damage it replaces as `ReplaceCount$DamageAmount`: bind it (as `X` too) so
    // the ordinary amount readers can work it out.
    const QMap<QString, QString> boundSvars =
        request.replacedAmount > 0 ? bindDamageAmounts(request.face.svars, request.replacedAmount) : request.face.svars;
    EffectPlanContext ctx;
    ctx.game = outer.game;
    ctx.library = outer.library;
    ctx.players = outer.players;
    ctx.ask = outer.ask;
    ctx.askRevealingDraw = outer.askRevealingDraw;
    ctx.tokensPlanned = outer.tokensPlanned;
    ctx.plannedTokenFacts = outer.plannedTokenFacts;
    ctx.isLeaving = outer.isLeaving;
    ctx.leavingDestination = outer.leavingDestination;
    ctx.markLeaving = outer.markLeaving;
    ctx.isDamaged = outer.isDamaged;
    ctx.markDamaged = outer.markDamaged;
    ctx.plannedDrawn = outer.plannedDrawn;
    ctx.plannedDiscarded = outer.plannedDiscarded;
    ctx.plannedSpellController = outer.plannedSpellController;
    ctx.readLibraryCards = outer.readLibraryCards;
    ctx.caster = request.controller;
    ctx.spell = request.source;
    ctx.sourcePermanent = request.source;
    if (request.spec.events & rules::ReplacementSpec::TransformEvent) {
        ctx.turningTo = &request.face;
    }
    ctx.svars = &boundSvars;
    ctx.remembered = remembered.get();
    Server_Player *const controller = request.controller;
    Server_Player *const replaced = request.replacedPlayer;
    const int sourceControllerId = request.replacedSourceControllerId;
    const QList<Server_Player *> players = outer.players;
    // #2054: everything the lambda reads is captured by value (guards copy definedPlayers and run it after this
    // function returns, so it must not refer to the local ctx).
    Server_Game *const game = outer.game;
    Server_Card *const source = request.source;
    // `Player.Chosen` / `ChosenPlayer`: the player the replacing permanent chose as it entered (Booby Trap), else the
    // one the resolve being planned already has.
    Server_Player *chosenPlayer = outer.chosenPlayer;
    if (request.source && request.source->getChosenPlayerId() >= 0) {
        for (Server_Player *p : outer.players) {
            if (p->getPlayerId() == request.source->getChosenPlayerId()) {
                chosenPlayer = p;
            }
        }
    }
    ctx.chosenPlayer = chosenPlayer;
    const auto definedOne = [controller, replaced, sourceControllerId, players, game, source, remembered,
                             chosenPlayer](const QString &defined) {
        QList<Server_Player *> result;
        if (defined == QLatin1String("You") || defined == QLatin1String("CardController")) {
            result.append(controller);
            return result;
        }
        if (defined == QLatin1String("ReplacedPlayer") || defined == QLatin1String("ReplacedTarget")) {
            if (replaced) {
                result.append(replaced);
            }
            return result;
        }
        if (defined == QLatin1String("ReplacedSourceController")) {
            for (Server_Player *p : players) {
                if (p->getPlayerId() == sourceControllerId) {
                    result.append(p);
                }
            }
            return result;
        }
        // Any other player word is read the way the ordinary resolver reads it (`You`, `Opponent`, `Player`, ...),
        // from this context: the body's controller is the caster, the replacing permanent is the source and the
        // remembered cards/players are what earlier links of the body produced.
        EffectPlanContext lookup;
        lookup.game = game;
        lookup.players = players;
        lookup.caster = controller;
        lookup.spell = source;
        lookup.sourcePermanent = source;
        lookup.remembered = remembered.get();
        lookup.chosenPlayer = chosenPlayer;
        if (!definedresolver::resolvePlayers(rules::PlayerSpec::parse(defined), lookup, result).isEmpty()) {
            result.clear();
        }
        return result;
    };
    // `Defined$ CardController & ReplacedTarget`: each player word is read alone and the players are joined once each.
    ctx.definedPlayers = [definedOne](const QString &defined) {
        if (!defined.contains(QLatin1Char('&'))) {
            return definedOne(defined);
        }
        QList<Server_Player *> result;
        for (const QString &part : rules::splitTrimmed(defined, QLatin1Char('&'), Qt::KeepEmptyParts)) {
            for (Server_Player *player : definedOne(part)) {
                if (!result.contains(player)) {
                    result.append(player);
                }
            }
        }
        return result;
    };
    // The question that was not answered yet stops the chain: later links would ask out of order.
    bool pending = false;
    if (outer.ask) {
        const auto askOuter = outer.ask;
        ctx.ask = [&pending, askOuter](const PromptSpec &spec, QStringList &keys) {
            const bool answered = !pending && askOuter(spec, keys);
            pending = pending || !answered;
            return answered;
        };
    }

    QList<std::shared_ptr<PlannedEffect>> planned;
    // #2054: shared with the other bodies of this resolve when the caller keeps one.
    ChainLibraryUse ownChainUse;
    ChainLibraryUse &chainUse = request.chainUse ? *request.chainUse : ownChainUse;
    // A Draw of this body the Draw handler plans reads its draw check the way the chain's own draws do.
    // What earlier Mill and Draw links of this body (and earlier bodies of the resolve) took off each library: a
    // RememberDrawn Draw of the handler starts below them. Refilled before each link.
    QHash<const Server_Player *, int> bodyLibraryTaken;
    ctx.libraryTaken = &bodyLibraryTaken;
    ctx.chainUse = &chainUse;
    ctx.bodyDrawCheck = [&request, &chainUse, plannedDrawn = ctx.plannedDrawn](const Server_Player *p,
                                                                               effectsupport::DrawCheckContext &dctx) {
        fillBodyDrawCheck(request, plannedDrawn, chainUse, p, dctx);
    };
    QSet<QString> seen;
    // t8-963: what a gated graveyard exile was asked for and managed, read by the loss link after it.
    int gatedExileWanted = 0;
    int gatedExiled = 0;
    rules::ScriptAbility link = request.spec.runChain->body;
    for (int count = 1; !pending; ++count) {
        if (!link.isValid() || link.kind != QLatin1String("DB")) {
            return refuse(request, link.api, QStringLiteral("this replacement's body is not a plain effect chain"));
        }
        if (count > kMaxReplacementBodyLinks) {
            return refuse(request, link.api,
                          QStringLiteral("this replacement's body has more than %1 links; resolve it by hand")
                              .arg(kMaxReplacementBodyLinks));
        }
        if (rules::ReplacementBodyLinkSpec(link).hasValidTgts()) {
            return refuse(
                request, link.api,
                QStringLiteral("%1 in a replacement body can't choose a target; resolve it by hand").arg(link.api));
        }
        if (link.api == QLatin1String("GenericChoice")) {
            // C1-8: the controller picks one branch (a PickMode prompt of the branch descriptions); only that branch
            // is planned. Nothing has changed on the board yet, so an unanswered or cancelled prompt needs no cleanup.
            const QStringList names =
                rules::splitTrimmed(rules::ReplacementBodyLinkSpec(link).choices(), QLatin1Char(','));
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = request.controller->getPlayerId();
            prompt.text = rules::ReplacementBodyLinkSpec(link).choicePrompt(
                QStringLiteral("Choose one for %1").arg(nameOf(request.source)));
            for (const QString &key : names) {
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(request.face.svars.value(key));
                if (!branch.isValid() || branch.kind != QLatin1String("DB")) {
                    return refuse(request, link.api,
                                  QStringLiteral("this replacement's choices can't be read; resolve it by hand"));
                }
                prompt.options.append({key, rules::ReplacementBodyLinkSpec(branch).spellDescription(key)});
            }
            if (prompt.options.size() < 2 || !ctx.ask) {
                return refuse(request, link.api,
                              QStringLiteral("this replacement's choices can't be read; resolve it by hand"));
            }
            prompt.min = 1;
            prompt.max = 1;
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                break; // the resolver reports the question; this plan is redone with the answer
            }
            const auto offered = [&](const QString &key) {
                return std::any_of(prompt.options.begin(), prompt.options.end(),
                                   [&](const PromptOption &o) { return o.key == key; });
            };
            if (keys.size() != 1 || !offered(keys.first())) {
                return refuse(request, link.api, QStringLiteral("that choice isn't one of this replacement's"));
            }
            const QString chosen = keys.first();
            if (seen.contains(chosen)) {
                return refuse(request, link.api, QStringLiteral("this replacement's body loops; resolve it by hand"));
            }
            seen.insert(chosen);
            link = rules::ScriptAbility::parse(request.face.svars.value(chosen));
            continue;
        }
        // Read before the link is planned: planning it may change what its `Defined$` names.
        const QSet<const Server_Player *> libraries = librariesUsedBy(link, ctx);
        chainUse.used.unite(libraries);
        if (link.api == QLatin1String("Cleanup")) {
            // Forge's bookkeeping tail: the memory it clears is plan-local, so the server only forgets it here.
            if (rules::ReplacementBodyLinkSpec(link).clearRemembered().trimmed() == QLatin1String("True")) {
                remembered->cleared = true;
                remembered->amount.reset();
            }
        } else if (link.api == QLatin1String("ChoosePlayer")) {
            // t8-1051: "choose a player" inside a body: the body's controller picks one of the live players
            // `Choices$` names (no prompt when only one is left); a later GainControl reads it as
            // `NewController$ ChosenPlayer`. review-B3: the list is read by the shared player reader, as the
            // resolver's ChoosePlayer reads it; a form it refuses stays manual, never a shorter list.
            // review-B3 follow-up: every other key the resolver's ChoosePlayer reads is honoured here or refuses the
            // body, never dropped. ChoiceTitle$ is the prompt's text; Secretly$ changes nothing (the prompt is private
            // to the chooser); RememberChosen$ True keeps the pick for a later `IsRemembered` read. A random pick, a
            // branch spliced in after the pick or when nobody can be picked, a gate on the pick and a chooser other
            // than the body's controller are not planned in a body.
            if (const QString chooser = rules::ReplacementBodyLinkSpec(link).defined(QStringLiteral("You")).trimmed();
                chooser != QLatin1String("You")) {
                return refuse(request, link.api,
                              QStringLiteral("a player choice made by %1 inside a replacement can't be asked here; "
                                             "resolve it by hand")
                                  .arg(chooser));
            }
            for (const QString &key : {QStringLiteral("Random"), QStringLiteral("ChooseSubAbility"),
                                       QStringLiteral("CantChooseSubAbility")}) {
                if (rules::ReplacementBodyLinkSpec(link).hasNamed(key)) {
                    return refuse(request, link.api,
                                  QStringLiteral("a player choice with %1$ inside a replacement isn't planned; resolve "
                                                 "it by hand")
                                      .arg(key));
                }
            }
            for (const auto &[key, value] : link.params) {
                Q_UNUSED(value);
                if (key.startsWith(QLatin1String("Condition"))) {
                    return refuse(request, link.api,
                                  QStringLiteral("a player choice gated by %1$ inside a replacement isn't planned; "
                                                 "resolve it by hand")
                                      .arg(key));
                }
            }
            QList<Server_Player *> choosable;
            if (const QString reason = definedresolver::resolvePlayers(
                    rules::PlayerSpec::parse(rules::ReplacementBodyLinkSpec(link).choices().trimmed()), ctx, choosable);
                !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            if (choosable.isEmpty()) {
                return refuse(request, link.api, QStringLiteral("there is no player to choose"));
            }
            Server_Player *picked = choosable.size() == 1 ? choosable.first() : nullptr;
            if (!picked) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickPlayer;
                prompt.responderId = controller->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = rules::ReplacementBodyLinkSpec(link).choiceTitle(QStringLiteral("Choose a player"));
                for (Server_Player *p : choosable) {
                    prompt.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                           QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
                }
                QStringList keys;
                if (!ctx.ask) {
                    return refuse(request, link.api,
                                  QStringLiteral("this choice can't be asked here; resolve it by hand"));
                }
                if (!ctx.ask(prompt, keys)) {
                    pending = true;
                    break; // the resolver reports the question; this plan is redone with the answer
                }
                for (Server_Player *p : choosable) {
                    if (keys.size() == 1 && keys.first() == QStringLiteral("p%1").arg(p->getPlayerId())) {
                        picked = p;
                    }
                }
                if (!picked) {
                    return refuse(request, link.api, QStringLiteral("no player was chosen; resolve it by hand"));
                }
            }
            ctx.chosenPlayer = picked;
            if (ctx.remembered &&
                rules::ReplacementBodyLinkSpec(link).rememberChosen().trimmed() == QLatin1String("True")) {
                // The resolver's RememberChosen$: the pick joins this resolve's remembered players, read by the
                // shared player reader (`Choices$ Player.IsRemembered`, `Defined$ Remembered`).
                ctx.remembered->players.append(picked);
                ctx.remembered->playersProduced = true;
            }
            if (request.spec.events & rules::ReplacementSpec::TransformEvent) {
                // t8-1052: "as it transforms, choose an opponent" is remembered on the permanent ("the chosen
                // player", read later by its triggers); undo clears it.
                planned.append(makeChosenPlayerEffect(request.source, picked->getPlayerId()));
            }
        } else if (link.api == QLatin1String("Token")) {
            // S2a1: a plain Token link; the token planner reads its script and who owns the tokens.
            const rules::TokenEffect effect = rules::TokenEffect::parse(link, &boundSvars);
            if (!effect.unsupported.isEmpty() || !effect.attachedTo.isEmpty()) {
                return refuse(request, link.api,
                              QStringLiteral("this token is not resolved by the server yet; resolve it by hand"));
            }
            effectsupport::TokenPlan tokenPlan;
            tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
            if (const QString reason = effectsupport::planTokens(*ctx.library, link, tokenPlan, &ctx);
                !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            QList<Server_Player *> owners;
            if (const QString reason = definedresolver::resolvePlayers(tokenPlan.owner, ctx, owners);
                !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            if (owners.size() != 1) {
                return refuse(request, link.api,
                              QStringLiteral("this token is made for several players; resolve it by hand"));
            }
            Server_Player *owner = owners.first();
            if (const QString reason =
                    effectsupport::applyTokenReplacements(*ctx.library, ctx.players, owner, tokenPlan);
                !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            if (ctx.tokensPlanned) {
                *ctx.tokensPlanned = tokenPlan.total;
            }
            QList<TokenBodyEffect::Batch> batches;
            for (const auto &[script, count] : tokenPlan.tokens) {
                const rules::CardFace &tokenFace = ctx.library->findToken(script)->faces[0];
                batches.append({script, rules::tokenAppearance(tokenFace), count});
                for (int n = 0; n < count; ++n) {
                    if (ctx.plannedTokenFacts) {
                        rules::CardFacts facts = effectsupport::plannedTokenFacts(
                            *ctx.library, script, owner == ctx.caster, false, tokenPlan.pt);
                        facts.controllerId = owner->getPlayerId();
                        ctx.plannedTokenFacts->append(facts);
                    }
                }
            }
            if (!batches.isEmpty()) {
                planned.append(
                    std::make_shared<BodyEffect>(outer.game, std::make_shared<TokenBodyEffect>(owner, batches)));
            }
        } else if (link.api == QLatin1String("ChangeZone") && link.params.size() == 3 &&
                   rules::ReplacementBodyLinkSpec(link).defined().trimmed() == QLatin1String("Self") &&
                   rules::ReplacementBodyLinkSpec(link).origin().trimmed() == QLatin1String("Command") &&
                   rules::ReplacementBodyLinkSpec(link).destination().trimmed() == QLatin1String("Exile")) {
            // t8-597: "the Effect is used up": only an Effect's line has one to retire.
            if (request.retireEffectId < 0) {
                return refuse(request, link.api,
                              QStringLiteral("this body ends an Effect the line does not belong to; resolve it by "
                                             "hand"));
            }
            planned.append(std::make_shared<BodyEffect>(
                outer.game, std::make_shared<RetireEffectBodyEffect>(outer.game, request.retireEffectId)));
        } else if (link.api == QLatin1String("RemoveCounter") &&
                   rules::ReplacementBodyLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True")) {
            // t8-597: the removal a Sacrifice gate reads: planned here so the counters before it are noted.
            if (const QString reason = planDamageChainLink(request, link, ctx, chainUse, planned); !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
        } else if (link.api == QLatin1String("Destroy")) {
            // t8-597: `Destroy` of the replaced creature (Kill-Suit Cultist). The card goes to the graveyard through
            // the move handler; an indestructible victim is refused (the move would ignore it), so is a regenerating
            // one.
            const QString defined = rules::ReplacementBodyLinkSpec(link).defined().trimmed();
            if (!request.outer.library || !request.outer.game ||
                (defined != QLatin1String("Remembered") && defined != QLatin1String("Self"))) {
                return refuse(request, link.api,
                              QStringLiteral("this destroy can't run inside a replacement body; resolve it by hand"));
            }
            const QList<Server_Card *> victims =
                defined == QLatin1String("Self")
                    ? QList<Server_Card *>{request.source}
                    : (request.hasRemembered ? request.rememberedCards : request.source->getRememberedCards());
            for (const Server_Card *victim : victims) {
                if (!victim) {
                    continue;
                }
                // The Destroy arm's own answer: a victim the move would not really destroy (indestructible,
                // regenerating, saved by Umbra armor or a shield counter, or not known) is kept manual.
                const auto *holder =
                    victim->getZone() ? qobject_cast<const Server_Player *>(victim->getZone()->getPlayer()) : nullptr;
                const resolveinternal::DestructionSave outcome = resolveinternal::destroyOutcome(
                    request.outer.game, *request.outer.library, holder, victim, !serverrules::cantRegenerate(link));
                if (outcome.kind == resolveinternal::DestructionSave::Unknown) {
                    return refuse(request, link.api, outcome.reason);
                }
                if (outcome.kind == resolveinternal::DestructionSave::Survives) {
                    return refuse(request, link.api,
                                  QStringLiteral("the destroyed permanent is indestructible; resolve it by hand"));
                }
                if (outcome.kind != resolveinternal::DestructionSave::None) {
                    return refuse(request, link.api,
                                  outcome.kind == resolveinternal::DestructionSave::Regenerate
                                      ? QStringLiteral("the destroyed permanent would regenerate; resolve it by hand")
                                      : QStringLiteral("the destroyed permanent would be saved from destruction; "
                                                       "resolve it by hand"));
                }
            }
            const rules::ScriptAbility move = rules::LinkBuilder::db("ChangeZone")
                                                  .param("Defined", defined)
                                                  .param("Origin", "Battlefield")
                                                  .param("Destination", "Graveyard")
                                                  .build();
            const EffectHandler *handler = EffectHandlerRegistry::instance().find(move.api);
            if (!handler || !handler->handles(move)) {
                return refuse(request, link.api,
                              QStringLiteral("this destroy can't run inside a replacement body; resolve it by hand"));
            }
            EffectPlan plan;
            if (const QString reason = handler->plan(move, ctx, plan); !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            if (plan.placesSpell) {
                return refuse(
                    request, link.api,
                    QStringLiteral("%1 would move the replacing permanent; resolve it by hand").arg(link.api));
            }
            for (const auto &effect : plan.effects) {
                planned.append(std::make_shared<BodyEffect>(outer.game, effect));
            }
        } else if (link.api == QLatin1String("Sacrifice") &&
                   rules::ReplacementBodyLinkSpec(link).sacValid().trimmed() != QLatin1String("Self")) {
            // t8-831: "sacrifice that many permanents": the controller picks that many of their own permanents (all of
            // them when they have no more than the count), with the damage the line replaces bound as the amount.
            // The picked cards leave through the move handler, so leaves-the-battlefield rules and undo come with it.
            int amount = 0;
            if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) ||
                amount < 0) {
                return refuse(request, link.api,
                              QStringLiteral("this sacrifice has an amount the server can't work out; resolve it by "
                                             "hand"));
            }
            if (amount > 0) {
                costparts::SacrificeFilter filter;
                filter.forCost = false; // an effect's sacrifice; the game knows a triggered ability is resolving
                QList<Server_Card *> candidates = costparts::sacrificeCandidates(controller, filter);
                QList<Server_Card *> picked = candidates;
                if (candidates.size() > amount) {
                    PromptSpec prompt;
                    prompt.kind = PromptSpec::PickCards;
                    prompt.responderId = controller->getPlayerId();
                    prompt.min = amount;
                    prompt.max = amount;
                    prompt.text = QStringLiteral("Sacrifice %1 permanent(s)").arg(amount);
                    for (Server_Card *card : candidates) {
                        PromptOption option;
                        option.key = QStringLiteral("c%1").arg(card->getId());
                        option.label = card->getName();
                        option.playerId = controller->getPlayerId();
                        option.zoneName = ZoneNames::TABLE;
                        option.cardId = card->getId();
                        prompt.options.append(option);
                    }
                    QStringList keys;
                    if (!ctx.ask) {
                        // No way to put the question (non-combat card damage): don't prevent the damage and
                        // sacrifice nothing.
                        return refuse(request, link.api,
                                      QStringLiteral("this sacrifice needs a choice the server can't ask here; "
                                                     "resolve it by hand"));
                    }
                    if (!ctx.ask(prompt, keys)) {
                        break; // the resolver reports the question; this plan is redone with the answer
                    }
                    picked.clear();
                    for (const QString &key : keys) {
                        for (Server_Card *card : candidates) {
                            if (card->getId() == key.mid(1).toInt() && !picked.contains(card)) {
                                picked.append(card);
                            }
                        }
                    }
                    if (picked.size() != amount) {
                        return refuse(request, link.api,
                                      QStringLiteral("the sacrifice was not answered with %1 permanents; resolve it "
                                                     "by hand")
                                          .arg(amount));
                    }
                }
                if (!picked.isEmpty()) {
                    const rules::ScriptAbility move = rules::LinkBuilder::db("ChangeZone")
                                                          .param("Defined", "Remembered")
                                                          .param("Origin", "Battlefield")
                                                          .param("Destination", "Graveyard")
                                                          .build();
                    const EffectHandler *handler = EffectHandlerRegistry::instance().find(move.api);
                    if (!handler || !handler->handles(move)) {
                        return refuse(request, link.api,
                                      QStringLiteral("this sacrifice can't run inside a replacement body; resolve it "
                                                     "by hand"));
                    }
                    remembered->cards = picked;
                    remembered->produced = true;
                    EffectPlan plan;
                    if (const QString reason = handler->plan(move, ctx, plan); !reason.isEmpty()) {
                        return refuse(request, link.api, reason);
                    }
                    for (const auto &effect : plan.effects) {
                        planned.append(std::make_shared<BodyEffect>(outer.game, effect));
                    }
                }
            }
        } else if (link.api == QLatin1String("Sacrifice")) {
            // t8-597: `SacValid$ Self` (Underdark Beholder: "if you can't, sacrifice it"). Gated on fewer counters
            // having come off than were asked for, read from the removal link before it. The holder goes to the
            // graveyard through the move handler, so the leaves-the-battlefield rules and the undo come with it.
            if (rules::ReplacementBodyLinkSpec(link).sacValid().trimmed() != QLatin1String("Self")) {
                return refuse(request, link.api,
                              QStringLiteral("this sacrifice needs a choice inside a damage replacement; resolve it "
                                             "by hand"));
            }
            bool sacrifice = true;
            if (rules::ReplacementBodyLinkSpec(link).hasConditionCheckSVar()) {
                if (!chainUse.removedFrom) {
                    return refuse(request, link.api,
                                  QStringLiteral("this sacrifice reads counters no earlier link removed; resolve it "
                                                 "by hand"));
                }
                sacrifice = chainUse.removedBefore < chainUse.removedWanted;
            }
            if (sacrifice) {
                const rules::ScriptAbility move = rules::LinkBuilder::db("ChangeZone")
                                                      .param("Defined", "Self")
                                                      .param("Origin", "Battlefield")
                                                      .param("Destination", "Graveyard")
                                                      .build();
                const EffectHandler *handler = EffectHandlerRegistry::instance().find(move.api);
                if (!handler || !handler->handles(move)) {
                    return refuse(request, link.api,
                                  QStringLiteral("this sacrifice can't run inside a replacement body; resolve it by "
                                                 "hand"));
                }
                EffectPlan plan;
                if (const QString reason = handler->plan(move, ctx, plan); !reason.isEmpty()) {
                    return refuse(request, link.api, reason);
                }
                if (plan.placesSpell) {
                    return refuse(
                        request, link.api,
                        QStringLiteral("%1 would move the replacing permanent; resolve it by hand").arg(link.api));
                }
                for (const auto &effect : plan.effects) {
                    planned.append(std::make_shared<BodyEffect>(outer.game, effect));
                }
            }
        } else if ((link.api == QLatin1String("ChangeZone") || link.api == QLatin1String("LosesGame")) &&
                   rules::ReplacementBodyLinkSpec(link).hasConditionCheckSVar()) {
            // t8-963 (Nefarious Lich): "exile that many cards from your graveyard instead; if you can't, you lose the
            // game". The gated move runs when the graveyard holds the damage's worth of cards (the player picks them
            // through the move handler); otherwise nothing is exiled and the loss link runs, since fewer cards than
            // that were exiled. The parser only lets these two gates through.
            const bool move = link.api == QLatin1String("ChangeZone");
            int amount = 0;
            if (!effectsupport::amountOf(link, QStringLiteral("ChangeNum"), ctx, &amount, QStringLiteral("1")) &&
                move) {
                return refuse(request, link.api,
                              QStringLiteral("this exile has an amount the server can't read; resolve it by hand"));
            }
            if (!move) {
                amount = gatedExileWanted;
            }
            bool run = false;
            if (move) {
                const QList<Server_Player *> named = ctx.definedPlayers
                                                         ? ctx.definedPlayers(QStringLiteral("ReplacedTarget"))
                                                         : QList<Server_Player *>();
                const Server_CardZone *yard =
                    named.size() == 1 ? named.first()->getZones().value(ZoneNames::GRAVE) : nullptr;
                if (!yard || named.first() != controller || amount < 1) {
                    return refuse(request, link.api,
                                  QStringLiteral("this exile names a graveyard the body's controller does not own; "
                                                 "resolve it by hand"));
                }
                gatedExileWanted = amount;
                run = yard->getCards().size() >= amount;
                gatedExiled = run ? amount : 0;
            } else {
                run = gatedExiled < gatedExileWanted;
            }
            if (run) {
                rules::ScriptAbility bare = link;
                bare.params.clear();
                for (const auto &[key, value] : link.params) {
                    if (key != QLatin1String("ConditionCheckSVar") && key != QLatin1String("ConditionSVarCompare") &&
                        key != QLatin1String("RememberChanged")) {
                        bare.params.append({key, value});
                    }
                }
                const EffectHandler *handler = EffectHandlerRegistry::instance().find(bare.api);
                if (!handler || !handler->handles(bare)) {
                    return refuse(
                        request, link.api,
                        QStringLiteral("%1 can't run inside a replacement body; resolve it by hand").arg(link.api));
                }
                // "If you can't, you lose the game" is not optional: the loss concedes the player unasked.
                EffectPlanContext gatedCtx = ctx;
                gatedCtx.mandatoryGameLoss = !move;
                EffectPlan plan;
                if (const QString reason = handler->plan(bare, gatedCtx, plan); !reason.isEmpty()) {
                    return refuse(request, link.api, reason);
                }
                if (plan.placesSpell) {
                    return refuse(
                        request, link.api,
                        QStringLiteral("%1 would move the replacing permanent; resolve it by hand").arg(link.api));
                }
                for (const auto &effect : plan.effects) {
                    planned.append(std::make_shared<BodyEffect>(outer.game, effect));
                }
            }
        } else if (link.api == QLatin1String("Discard")) {
            // t8-911: "each opponent discards a card instead": every named player, in seat order, discards the
            // card(s) they pick from their own hand (all of it when it holds no more than the amount).
            const auto read = effectsupport::readCount(link, QStringLiteral("NumCards"), ctx, QStringLiteral("1"));
            if (!rules::discardModeIs(link, "TgtChoose") || !read) {
                return refuse(request, link.api,
                              QStringLiteral("this discard can't run inside a replacement body; resolve it by hand"));
            }
            const int amount = *read;
            const QList<Server_Player *> named =
                ctx.definedPlayers ? ctx.definedPlayers(rules::ReplacementBodyLinkSpec(link).defined().trimmed())
                                   : QList<Server_Player *>();
            if (named.isEmpty()) {
                return refuse(request, link.api,
                              QStringLiteral("Discard names no player the server can find; resolve it by hand"));
            }
            for (Server_Player *who : named) {
                // A `Mode$ CantDiscard` static names this player against the body's controller: nothing is discarded.
                if (!serverrules::canDiscard(who, controller)) {
                    continue;
                }
                const Server_CardZone *hand = who->getZones().value(ZoneNames::HAND);
                const QList<Server_Card *> candidates = hand ? hand->getCards() : QList<Server_Card *>();
                // Cards a planned draw puts in the hand are not discardable yet: the body runs instead of the draw.
                if (candidates.isEmpty() || amount == 0) {
                    continue;
                }
                QList<Server_Card *> picked = candidates;
                if (candidates.size() > amount) {
                    PromptSpec prompt;
                    prompt.kind = PromptSpec::PickCards;
                    prompt.responderId = who->getPlayerId();
                    prompt.min = amount;
                    prompt.max = amount;
                    prompt.text = QStringLiteral("Discard %1 card(s)").arg(amount);
                    for (Server_Card *card : candidates) {
                        PromptOption option;
                        option.key = QStringLiteral("c%1").arg(card->getId());
                        option.label = card->getName();
                        option.playerId = who->getPlayerId();
                        option.zoneName = ZoneNames::HAND;
                        option.cardId = card->getId();
                        prompt.options.append(option);
                    }
                    QStringList keys;
                    if (!ctx.ask) {
                        return refuse(request, link.api,
                                      QStringLiteral("this discard needs a choice the server can't ask here; resolve "
                                                     "it by hand"));
                    }
                    if (!ctx.ask(prompt, keys)) {
                        pending = true;
                        break; // the resolver reports the question; this plan is redone with the answer
                    }
                    picked.clear();
                    for (const QString &key : keys) {
                        for (Server_Card *card : candidates) {
                            if (card->getId() == key.mid(1).toInt() && !picked.contains(card)) {
                                picked.append(card);
                            }
                        }
                    }
                    if (picked.size() != amount) {
                        return refuse(request, link.api,
                                      QStringLiteral("the discard was not answered with %1 cards; resolve it by hand")
                                          .arg(amount));
                    }
                }
                for (Server_Card *card : picked) {
                    // A replacement that moves a discarded card elsewhere (madness, exile) is not run from a body.
                    effectsupport::AutomatedMoveOptions moveOptions;
                    moveOptions.cause = effectsupport::DiscardCause::Effect;
                    moveOptions.causeControllerId = controller->getPlayerId();
                    const effectsupport::AutomatedMoveResult move =
                        effectsupport::automatedMove(*ctx.library, ctx.players, card, who, who, QStringLiteral("Hand"),
                                                     QStringLiteral("Graveyard"), moveOptions);
                    const effectsupport::MoveVerdict &verdict = move.verdict;
                    if (!move.refusal.isEmpty() || verdict.blocker || !verdict.choices.isEmpty() ||
                        verdict.redirector) {
                        return refuse(request, link.api,
                                      QStringLiteral("%1 changes where discarded cards go; resolve it by hand")
                                          .arg(nameOf(verdict.blocker ? verdict.blocker : verdict.redirector)));
                    }
                }
                planned.append(std::make_shared<BodyEffect>(
                    outer.game,
                    std::make_shared<DiscardBodyEffect>(outer.game, who, picked, controller->getPlayerId())));
            }
        } else if (const EffectHandler *plain = EffectHandlerRegistry::instance().find(link.api);
                   (link.api == QLatin1String("Draw") && !drawNeedsHandlerInBody(link)) ||
                   ((link.api == QLatin1String("Mill") || link.api == QLatin1String("GainLife") ||
                     link.api == QLatin1String("PutCounter") || link.api == QLatin1String("RemoveCounter") ||
                     link.api == QLatin1String("DealDamage") || link.api == QLatin1String("HealDamage")) &&
                    (!plain || !plain->handles(link)))) {
            // t5b: the links the resolver runs itself have no handler family to plan them. A body's Draw is planned
            // here (planChainDraw reads the draw replacements with the body's used lines); a Draw that remembers or
            // skips players goes to the Draw handler, which reads the same used lines through ctx.bodyDrawCheck.
            if (const QString reason = planDamageChainLink(request, link, ctx, chainUse, planned); !reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
        } else {
            const EffectHandler *handler = EffectHandlerRegistry::instance().find(link.api);
            if (!handler || !handler->handles(link)) {
                return refuse(
                    request, link.api,
                    QStringLiteral("%1 can't run inside a replacement body; resolve it by hand").arg(link.api));
            }
            bodyLibraryTaken.clear();
            for (Server_Player *p : outer.players) {
                const int planned = ctx.plannedDrawn ? int(ctx.plannedDrawn->value(p).size()) : 0;
                bodyLibraryTaken[p] = (request.libraryTakenBefore ? request.libraryTakenBefore->value(p) : planned) +
                                      chainUse.drawn.value(p) + chainUse.milled.value(p);
            }
            if (link.api == QLatin1String("Dig") || link.api == QLatin1String("DigUntil")) {
                if (request.libraryChangedBefore || request.libraryTouchedLater ||
                    chainUse.usedByOtherDraws.intersects(libraries)) {
                    return refuse(
                        request, link.api,
                        QStringLiteral("%1 would look at a library another part of this resolve also changes; "
                                       "resolve it by hand")
                            .arg(link.api));
                }
                chainUse.dug.unite(libraries);
            }
            ctx.linkFollows = !rules::ReplacementBodyLinkSpec(link).subAbility().trimmed().isEmpty();
            EffectPlan plan;
            const QString reason = handler->plan(link, ctx, plan);
            if (!reason.isEmpty()) {
                return refuse(request, link.api, reason);
            }
            if (plan.placesSpell) {
                return refuse(
                    request, link.api,
                    QStringLiteral("%1 would move the replacing permanent; resolve it by hand").arg(link.api));
            }
            for (const auto &effect : plan.effects) {
                planned.append(std::make_shared<BodyEffect>(outer.game, effect));
            }
        }
        const QString next = rules::ReplacementBodyLinkSpec(link).subAbility().trimmed();
        if (next.isEmpty()) {
            break;
        }
        // t8-438d: an Effect's self-exile tail after the body's links: the caller retires the Effect once the body ran.
        if (request.spec.runChain->retiresEffect && request.effectRetiredByCaller) {
            const rules::ScriptAbility tail = rules::ScriptAbility::parse(request.face.svars.value(next));
            if (tail.isValid() && tail.api == QLatin1String("ChangeZone") && tail.params.size() == 3 &&
                rules::ReplacementBodyLinkSpec(tail).defined().trimmed() == QLatin1String("Self") &&
                rules::ReplacementBodyLinkSpec(tail).origin().trimmed() == QLatin1String("Command") &&
                rules::ReplacementBodyLinkSpec(tail).destination().trimmed() == QLatin1String("Exile")) {
                break;
            }
        }
        if (seen.contains(next)) {
            return refuse(request, link.api, QStringLiteral("this replacement's body loops; resolve it by hand"));
        }
        seen.insert(next);
        link = rules::ScriptAbility::parse(request.face.svars.value(next));
    }
    out = planned;
    return {};
}

QString planDrawOutcomes(const EffectPlanContext &ctx,
                         Server_Player *drawer,
                         const effectsupport::DrawReplacementPlan &plan,
                         const std::function<std::shared_ptr<PlannedEffect>(Server_Player *who, int amount)> &makeDraw,
                         QList<std::shared_ptr<PlannedEffect>> &out,
                         const std::function<void(Server_Player *who, int amount)> &noteDraw)
{
    const auto refuseDraw = [&](const QString &name, const QString &reason) {
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), name, {}, QStringLiteral("Draw"), reason,
                               QStringLiteral("resolve"));
        return reason;
    };
    const auto playerNamed = [&](const Server_Player *wanted) -> Server_Player * {
        for (Server_Player *candidate : ctx.players) {
            if (candidate == wanted) {
                return candidate;
            }
        }
        return nullptr;
    };
    QList<std::shared_ptr<PlannedEffect>> planned;
    // #2054: what each body's Draw and Mill links take, seen by the bodies after it (and by the later links of the
    // resolve when the resolver keeps one).
    ChainLibraryUse ownChainUse;
    ChainLibraryUse &chainUse = ctx.chainUse ? *ctx.chainUse : ownChainUse;
    // A plain draw, counted once (#4432): a later body's Draw link sees its cards gone either way.
    const auto addDraw = [&](Server_Player *who, int amount) {
        planned.append(makeDraw(who, amount));
        if (noteDraw) {
            noteDraw(who, amount);
        } else {
            chainUse.drawn[who] += amount;
        }
    };
    // C1-10: a Dig body reads the real top of the library, so it is only allowed when nothing else (another link of the
    // resolve, or an outcome before or after it in this plan) draws from or changes a library.
    bool libraryUsed = ctx.libraryChangedBefore;
    for (qsizetype index = 0; index < plan.outcomes.size(); ++index) {
        const effectsupport::DrawOutcome &outcome = plan.outcomes.at(index);
        if (outcome.skipInstead) {
            // t8-339: `Prevent$ True | Optional$ True` (Obstinate Familiar): ask before skipping; "no" draws.
            const PromptSpec may =
                confirmPrompt(outcome.bodyController ? outcome.bodyController->getPlayerId() : drawer->getPlayerId(),
                              QStringLiteral("Skip this draw instead (%1)?").arg(nameOf(outcome.body)));
            QStringList mayKeys;
            if (!ctx.ask || !ctx.ask(may, mayKeys)) {
                out.append(planned);
                return {};
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                addDraw(drawer, std::max(1, outcome.replacedDraws));
                libraryUsed = true;
            }
            continue;
        }
        if (!outcome.body) {
            libraryUsed = libraryUsed || outcome.draws > 0;
            Server_Player *who = outcome.drawer ? playerNamed(outcome.drawer) : drawer;
            if (!who) {
                return refuseDraw({}, QStringLiteral("this draw is replaced by a player the server can't find; "
                                                     "draw by hand"));
            }
            if (outcome.draws > 0) {
                addDraw(who, outcome.draws);
            }
            continue;
        }
        Server_Card *bodyCard = const_cast<Server_Card *>(outcome.body);
        Server_Player *bodyController = playerNamed(outcome.bodyController);
        const rules::CardFace *bodyFace = ctx.library ? serverrules::faceOf(*ctx.library, bodyCard) : nullptr;
        // t8-341: a line a static granted is not in the face's replacements; it carries its own line and face.
        const bool lineHeld = outcome.lineIndex < 0 && outcome.line.isValid();
        const rules::CardFace *readFace = lineHeld && outcome.lineFace ? outcome.lineFace : bodyFace;
        if (!bodyController || !bodyFace ||
            (!lineHeld && (outcome.lineIndex < 0 || outcome.lineIndex >= bodyFace->replacements.size()))) {
            return refuseDraw(nameOf(bodyCard),
                              QStringLiteral("%1 may change this draw; draw by hand").arg(nameOf(bodyCard)));
        }
        const bool effectHeld = outcome.effectId >= 0;
        if (effectHeld && !lineHeld) {
            return refuseDraw(nameOf(bodyCard),
                              QStringLiteral("%1 is held by an effect; draw by hand").arg(nameOf(bodyCard)));
        }
        if (outcome.optional) {
            const PromptSpec may = confirmPrompt(
                bodyController->getPlayerId(),
                QStringLiteral("Apply %1 to this draw instead of drawing normally?").arg(nameOf(bodyCard)));
            QStringList mayKeys;
            if (!ctx.ask || !ctx.ask(may, mayKeys)) {
                out.append(planned);
                return {}; // the resolver reports the question
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                addDraw(drawer, std::max(1, outcome.replacedDraws));
                libraryUsed = true;
                continue;
            }
        }
        const rules::ReplacementSpec bodySpec =
            lineHeld ? rules::ReplacementSpec::parse(*readFace, outcome.line)
                     : rules::cachedReplacementSpec(*bodyFace, bodyFace->replacements.at(outcome.lineIndex));
        ReplacementBodyRequest request{ctx, bodyCard, bodyController, drawer, *readFace, bodySpec};
        request.enforceAllowList = false; // planDrawReplacement already checked the body against the allow-list
        request.lineIndex = lineHeld ? -1 : outcome.lineIndex;
        request.chainUse = &chainUse;
        request.libraryTakenBefore = ctx.libraryPlan ? &ctx.libraryPlan->milledSoFar : nullptr;
        if (effectHeld) {
            // t8-832: the Effect's memory lives in its EffectStatic; seed it as the body's Remembered set and the
            // number it was given. The Effect is used up after the body, so the body's own tail link is left out.
            for (const Server_Card *held : outcome.remembered) {
                request.seededRemembered.append(const_cast<Server_Card *>(held));
                request.rememberedCards.append(const_cast<Server_Card *>(held));
            }
            request.rememberedPlayers = outcome.rememberedPlayers;
            request.hasRemembered = true;
            request.heldEffectId = outcome.effectId;
            for (const EffectStatic &held : ctx.game->getEffectStatics()) {
                if (held.id == outcome.effectId) {
                    request.seededChosenNumber = held.chosenNumber;
                    break;
                }
            }
            request.effectRetiredByCaller = true;
        }
        request.libraryChangedBefore = libraryUsed;
        request.libraryTouchedLater = ctx.libraryTouchedLater || index + 1 < plan.outcomes.size();
        libraryUsed = true; // whatever the body does to a library, a later outcome can't plan from the real top
        QList<std::shared_ptr<PlannedEffect>> bodyEffects;
        if (const QString reason = planReplacementBody(request, bodyEffects); !reason.isEmpty()) {
            return reason; // planReplacementBody recorded the gap
        }
        planned.append(bodyEffects);
        if (effectHeld) {
            // D3: the once-only Effect is used up after its body ran; undo puts it back.
            planned.append(std::make_shared<RetireEffectBodyEffect>(ctx.game, outcome.effectId));
        }
    }
    out.append(planned);
    return {};
}

QString planMoveBodyFollowUp(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const QList<Server_Player *> &players,
                             const std::function<bool(const PromptSpec &, QStringList &)> &ask,
                             const effectsupport::MoveFollowUp &followUp,
                             Server_Player *controller,
                             Server_Player *replacedPlayer,
                             QList<std::shared_ptr<PlannedEffect>> &out)
{
    if (!followUp.source || (!followUp.svar.isEmpty() && !followUp.face)) {
        return QStringLiteral("this replacement's follow-up is not known; resolve it by hand");
    }
    // T8-003: counters the move puts on the card where it lands run first, as part of the move itself.
    if (!followUp.counterType.isEmpty() && followUp.counterAmount > 0 && followUp.moved) {
        out.append(std::make_shared<BodyEffect>(
            game, std::make_shared<MovedCountersBodyEffect>(const_cast<Server_Card *>(followUp.moved),
                                                            followUp.counterType, followUp.counterAmount)));
    }
    if (followUp.svar.isEmpty()) {
        return {};
    }
    // A replacement body names the moved card `Remembered`, and its controller `ReplacedPlayer`; the handlers read
    // the face's SVars with those names.
    rules::CardFace face = *followUp.face;
    face.svars = rules::replacementBodySvars(face.svars);
    const rules::ScriptAbility first = rules::ScriptAbility::parse(face.svars.value(followUp.svar));
    rules::ReplacementSpec spec;
    spec.runChain = rules::ReplacementSpec::RunChain{QString(), first, false};
    EffectPlanContext outer;
    outer.game = game;
    outer.library = &library;
    outer.players = players;
    outer.ask = ask;
    ReplacementBodyRequest request{outer,
                                   const_cast<Server_Card *>(followUp.source),
                                   controller,
                                   replacedPlayer,
                                   face,
                                   spec,
                                   /*lineIndex=*/-1,
                                   /*usedReplacements=*/nullptr,
                                   /*chainUse=*/nullptr,
                                   /*libraryTakenBefore=*/nullptr,
                                   /*enforceAllowList=*/false};
    if (followUp.moved) {
        request.seededRemembered = {const_cast<Server_Card *>(followUp.moved)};
    }
    QList<std::shared_ptr<PlannedEffect>> links;
    const QString reason = planReplacementBody(request, links);
    if (!reason.isEmpty()) {
        return reason;
    }
    out.append(links);
    return {};
}

bool hasDamageRedirectBody(Server_Game *game, const rules::CardScriptLibrary &library)
{
    if (!game) {
        return false;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        if ((cache->replacementEventsMask & rules::ReplacementSpec::DamageEvent) == 0) {
            return false;
        }
    }
    // Anything else that touches this damage would compete with the body (the player orders them, CR 616.1), so the
    // gate must keep blocking then. Only lines the body path itself reads may share the event with it.
    const auto sharesTheEvent = [](const rules::ReplacementSpec &spec) {
        return spec.isInert() || spec.kind == rules::ReplacementSpec::DamagePrevention ||
               spec.kind == rules::ReplacementSpec::DamageAmountLine;
    };
    // An Effect-held redirect is planned too when it sends the damage to what the Effect remembers (S5b); any other
    // Effect-held redirect stays manual: the damage gate blocks it, so the caller must not bypass the gate.
    bool effectRedirect = false;
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ScriptAbility &line = entry.lines[i];
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, line);
            if (!(spec.events & rules::ReplacementSpec::DamageEvent)) {
                continue;
            }
            const bool effectRead = spec.isInert() || (spec.kind == rules::ReplacementSpec::DamagePrevention &&
                                                       spec.prevention.supported());
            if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect) {
                // S5b: a redirect to the remembered set is planned; T8-402: so is one to the damage source's
                // controller when that source is the set the Effect remembers (Mirror Strike, Reverberation).
                const bool sourceRemembered = entry.needsRemembered[i].first;
                if (spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Remembered ||
                    spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Holder ||
                    spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Controller ||
                    (spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::SourceController &&
                     sourceRemembered)) {
                    effectRedirect = true;
                    continue;
                }
                return false;
            }
            // t8-483: an Effect-held run chain the damage chain planner can run is planned like a permanent's
            // (Soul Echo's "remove an echo counter instead").
            if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain && spec.bodySupported(*entry.face)) {
                effectRedirect = true;
                continue;
            }
            if (!effectRead) {
                return false;
            }
        }
    }
    bool found = false;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (!player || player->getConceded()) {
            continue;
        }
        for (const Server_Card *permanent : serverrules::permanentsOf(player)) {
            const rules::CardFace *printed = serverrules::printedFaceOf(library, permanent);
            if (!printed || printed->replacements.isEmpty() || permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (!(spec.events & rules::ReplacementSpec::DamageEvent)) {
                    continue;
                }
                if (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect ||
                    spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain) {
                    found = true;
                } else if (!sharesTheEvent(spec)) {
                    return false;
                }
            }
        }
    }
    return found || effectRedirect;
}

/// t8-482: whether a body link's `Defined$ ReplacedTarget` names a player (then it means the damaged card's
/// controller) rather than the damaged card itself.
bool namesPlayerForReplacedTarget(const QString &api)
{
    static const QSet<QString> apis = {"Draw", "Mill", "GainLife", "Discard", "DealDamage"};
    return apis.contains(api);
}

DamageRedirectBodyPlan planDamageRedirectBody(Server_Game *game,
                                              const rules::CardScriptLibrary &library,
                                              const QList<Server_Player *> &players,
                                              const EffectPlanContext &outer,
                                              Server_Card *source,
                                              int sourceControllerId,
                                              Server_Player *victim,
                                              const Server_Card *victimCard,
                                              int amount,
                                              bool combat,
                                              const Server_Card *damageSource,
                                              const QList<int> &spent,
                                              bool unpreventable,
                                              bool captureRedirect)
{
    DamageRedirectBodyPlan out;
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return out;
    }
    // T8-402: an Effect-held line's holder is the Effect's card, not the card dealing the damage; the held-set
    // selectors (ValidSource$ ...IsRemembered) are matched against the damage's own source.
    const Server_Card *const matchingSource = damageSource ? damageSource : source;
    // The existing scan matches the filters, the remembered/imprinted sets and the other effects that would change
    // this damage; it refuses a second line, which is what non-combat damage does today.
    const effectsupport::DamageBodyHit hit = effectsupport::damageBody(
        game, library, matchingSource, sourceControllerId, victim, victimCard, amount, combat, spent);
    if (!hit.refusal.isEmpty()) {
        out.refusal = hit.refusal;
        return out;
    }
    if (!hit.holder) {
        return out;
    }
    const auto refuse = [&](const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(hit.holder), {},
                               QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        out.refusal = reason;
        return out;
    };
    if (hit.body.api != rules::ReplacementSpec::DamageBody::Redirect &&
        hit.body.api != rules::ReplacementSpec::DamageBody::Chain) {
        return refuse(QStringLiteral("%1 replaces this damage; deal it by hand").arg(nameOf(hit.holder)));
    }
    const rules::CardFace *face = serverrules::faceOf(library, hit.holder);
    // S5b: an Effect's line came from its own face; a permanent's line is looked up on the holder again (a granted line
    // lives on the grantor's face, not the receiver's).
    std::optional<rules::ReplacementSpec> spec = hit.effectId >= 0 ? std::optional<rules::ReplacementSpec>(hit.spec)
                                                 : face            ? redirectSpecOf(*face, hit.body)
                                                                   : std::nullopt;
    // t8-960: a line an Animate granted until end of turn lives on the animating card's face (its SVars are there).
    if (!spec && hit.effectId < 0) {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.sourceName.isEmpty()) {
                continue;
            }
            const QList<LiveGrantedLine> grantedLines =
                liveGrantedLines(game, buff, hit.holder, GrantedLineKind::DamageLines);
            if (grantedLines.isEmpty() || !grantedLines.first().certain) {
                continue;
            }
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                continue;
            }
            const int index = lookup.script->faceIndex(buff.sourceName);
            face = &lookup.script->faces[index >= 0 ? index : lookup.face];
            spec = hit.spec;
            break;
        }
    }
    if (!spec || !face) {
        return refuse(QStringLiteral("%1 changes this damage in a way the server can't read; deal it by hand")
                          .arg(nameOf(hit.holder)));
    }
    // t8-482: a damage victim that is a card is bound as `Remembered` (like a Moved body binds the moved card), so a
    // body link naming `Defined$ ReplacedTarget` reaches it. A link naming a player keeps `ReplacedTarget`, which
    // the body reads as the damaged card's controller; a chain that does both is ambiguous and stays manual.
    rules::CardFace boundFace;
    const rules::CardFace *bodyFace = face;
    if (victimCard && spec->runChain) {
        bool cardTarget = false;
        bool playerTarget = false;
        rules::ScriptAbility link = spec->runChain->body;
        QSet<QString> seen;
        while (link.isValid()) {
            if (rules::ReplacementBodyLinkSpec(link).defined().trimmed() == QLatin1String("ReplacedTarget")) {
                if (namesPlayerForReplacedTarget(link.api)) {
                    playerTarget = true;
                } else {
                    cardTarget = true;
                }
            }
            const QString next = rules::ReplacementBodyLinkSpec(link).subAbility().trimmed();
            if (next.isEmpty() || seen.contains(next)) {
                break;
            }
            seen.insert(next);
            link = rules::ScriptAbility::parse(face->svars.value(next));
        }
        if (playerTarget && cardTarget) {
            return refuse(QStringLiteral("%1 replaces this damage with a body naming both the damaged card and its "
                                         "controller; deal it by hand")
                              .arg(nameOf(hit.holder)));
        }
        if (cardTarget) {
            boundFace = *face;
            for (QString &value : boundFace.svars) {
                value.replace(QLatin1String("Defined$ ReplacedTarget"), QLatin1String("Defined$ Remembered"));
            }
            spec->runChain->body = rules::ScriptAbility::parse(boundFace.svars.value(spec->runChain->svar));
            bodyFace = &boundFace;
        }
    }
    ReplacementBodyRequest request{outer, hit.holder, hit.holderController, victim, *bodyFace, *spec};
    request.replacedAmount = amount;
    request.retireEffectId = hit.effectId;
    request.replacedPlayer = victim;
    request.replacedSourceControllerId = sourceControllerId;
    request.replacedSourceCard = const_cast<Server_Card *>(matchingSource);
    request.combat = combat;
    request.unpreventable = unpreventable;
    request.captureRedirect = captureRedirect;
    if (captureRedirect) {
        request.redirectPlayerOut = &out.redirectPlayer;
        request.redirectCardOut = &out.redirectCard;
        request.redirectAmountOut = &out.redirected;
    }
    // The bodies of one resolve or combat step share what they take, so the second one starts below the first.
    if (outer.chainUse) {
        outer.chainUse->removedFrom = nullptr; // that note is one body's own
        request.chainUse = outer.chainUse;
    }
    request.libraryTakenBefore = outer.libraryPlan ? &outer.libraryPlan->milledSoFar : nullptr;
    if (victimCard) {
        request.seededRemembered = {const_cast<Server_Card *>(victimCard)};
    }
    if (hit.effectId >= 0) {
        request.rememberedCards = hit.rememberedCards;
        request.rememberedPlayers = hit.rememberedPlayers;
        request.hasRemembered = true;
    }
    if (const QString reason = planReplacementBody(request, out.effects); !reason.isEmpty()) {
        out.refusal = reason;
        return out;
    }
    out.applied = true;
    out.updated = hit.body.updated;
    out.retireEffectId = hit.retiresEffect ? hit.effectId : -1;
    if (spec->damageBody.api != rules::ReplacementSpec::DamageBody::Redirect || !captureRedirect) {
        out.redirected = spec->damageBody.api == rules::ReplacementSpec::DamageBody::Chain ? amount
                         : spec->damageBody.split > 0 ? qMin(spec->damageBody.split, amount)
                                                      : amount;
    }
    return out;
}

QStringList runDamageReplacementBody(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     const effectsupport::DamageBodyHit &hit,
                                     const QList<Server_Player *> &targets,
                                     int amount,
                                     GameEventStorage &ges,
                                     QList<ResolveUndoStep> &steps)
{
    QStringList told;
    for (Server_Player *p : targets) {
        if (hit.body.api == rules::ReplacementSpec::DamageBody::PutCounter) {
            // The same PutCounter body as a run chain's: the counters go on the holder, "that many plus one" /
            // doubling lines apply (CR 614.5) and the AddCounter event gate is checked (#2297). The holder's
            // controller is the one placing them (CR 122.6, 614.5).
            Server_Card *holder = hit.holder;
            const QString kind = Server_Card::normalizeCounterType(hit.body.counterType);
            const int counterId = holder->counterIdForType(kind);
            const int before = counterId < 0 ? 0 : holder->getCounter(counterId);
            PutCounterBodyEffect(game, &library, hit.holderController ? hit.holderController : p, holder, kind, amount)
                .execute(ges, steps);
            const int after = holder->getCounter(holder->counterIdForType(kind));
            if (after > before) {
                told.append(
                    QStringLiteral("%1 gets %2 %3 counter(s)").arg(nameOf(holder)).arg(after - before).arg(kind));
            }
            continue;
        }
        if (hit.body.api == rules::ReplacementSpec::DamageBody::GainLife) {
            GainLifeBodyEffect(QList<Server_Player *>{p}, amount).execute(ges, steps);
            told.append(QStringLiteral("%1 gains %2 life").arg(p->getPlayerName()).arg(amount));
            continue;
        }
        // The same Mill body as a run chain's: each card goes through the graveyard replacements (CR 614), a
        // redirect recorded as MillExile so undo finds it.
        const int stepsBefore = int(steps.size());
        MillBodyEffect(QList<Server_Player *>{p}, amount, &library, serverrules::livePlayers(game)).execute(ges, steps);
        int milled = 0;
        for (int i = stepsBefore; i < int(steps.size()); ++i) {
            milled += int(steps.at(i).milledCardIds.size());
        }
        told.append(QStringLiteral("%1 mills %2 card(s)").arg(p->getPlayerName()).arg(milled));
    }
    return told;
}

} // namespace effecthandlers
