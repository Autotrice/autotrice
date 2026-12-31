// Enters-with-counters (ETB-COUNTERS): see server_etb_counters.h.

#include "server_etb_counters.h"

#include "effect_handler.h"
#include "effect_support_board_eval.h"
#include "effect_support_counter_mill.h"
#include "effect_support_utils.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prepared.h"
#include "server_rules_support.h"
#include "server_trigger_offers.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_number.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/alter_attribute.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/link_specs/etb_counters_link_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
/// @p card was settled with the batch it entered in (settleEarlierEntries, or one held for an answer), and @p other is
/// not in that batch.
bool enteredBefore(const Server_Card *card, const Server_Card *other)
{
    bool settled = false;
    for (const auto &held : card->getEnteredWith()) {
        const auto *each = qobject_cast<const Server_Card *>(held.first.data());
        if (each == other) {
            return false;
        }
        settled = settled || (each == card && each->getZoneChanges() == held.second);
    }
    return settled;
}

/// The player has something to choose as a permanent with this face enters.
bool choosesAsItEnters(const rules::CardFace &face)
{
    if (rules::EtbCopySpec::parse(face).present || rules::EtbChooseSpec::parse(face).isReadable()) {
        return true;
    }
    for (const QString &keyword : face.keywords) {
        if (keyword.startsWith(QLatin1String("Devour")) || keyword.startsWith(QLatin1String("Amplify"))) {
            return true;
        }
    }
    for (const rules::ScriptAbility &line : face.replacements) {
        const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, line);
        if (spec.kind == rules::ReplacementSpec::SelfEntersTapped &&
            (spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife ||
             spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::UnlessReveal ||
             spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl)) {
            return true;
        }
    }
    return false;
}

/// "As it enters, roll two dice; its base power and toughness become the results" (Vedalken Squirrel-Whacker): the
/// roller (the controller) rolls two six-sided dice, each announced like any roll, and the permanent's base power and
/// toughness are set for good through the same buff an Animate makes. A permanent that changes how dice are rolled
/// (an exchange, an advantage line) would change these rolls, which isn't automated: the rolls are then left by hand.
void applyEtbRollPt(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    Server_Player *controller,
                    Server_Card *card,
                    const rules::CardFace &face,
                    GameEventStorage &ges,
                    const QSet<const Server_Card *> &enteringSet)
{
    if (!rules::EtbRollPt::parse(face).isValid() || !game->getAutomateCardEffects()) {
        return;
    }
    for (Server_Player *holder : serverrules::livePlayers(game)) {
        const Server_CardZone *table = holder->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *other : table ? table->getCards() : QList<Server_Card *>()) {
            if (other == card || enteringSet.contains(other) || other->getFaceDown() || !serverrules::exists(other)) {
                continue;
            }
            const rules::CardFace *current = serverrules::faceOf(library, other);
            for (const rules::ScriptAbility &line : current ? current->replacements : QList<rules::ScriptAbility>()) {
                if (line.api != QLatin1String("RollDice")) {
                    continue;
                }
                // `ValidPlayer$ You` only changes its own controller's rolls (CR 614.1).
                if (holder != controller &&
                    rules::EtbCountersLinkSpec(line).validPlayer().trimmed() == QLatin1String("You")) {
                    continue;
                }
                gaplog::noteResolveGap(game, QStringLiteral("refused:etb-roll"), card->getName(), {}, {},
                                       QStringLiteral("%1 changes how dice are rolled").arg(other->getName()),
                                       QStringLiteral("enter"));
                const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
                    card->getId(), effecthandlers::nameOf(card), ZoneNames::TABLE,
                    QStringLiteral("%1 changes how dice are rolled: roll two dice by hand for the base "
                                   "power and toughness of %2")
                        .arg(effecthandlers::nameOf(other), effecthandlers::nameOf(card)),
                    true);
                ges.enqueueGameEvent(notice, controller->getPlayerId());
                return;
            }
        }
    }
    QList<int> results;
    for (int die = 0; die < 2; ++die) {
        const int value = static_cast<int>(rng->rand(1, 6));
        results.append(value);
        Event_RollDie event;
        event.set_sides(6);
        event.set_value(static_cast<uint32_t>(value));
        event.add_values(static_cast<uint32_t>(value));
        ges.enqueueGameEvent(event, controller->getPlayerId());
        TriggerEvent noted;
        noted.kind = rules::TriggerSpec::Event::RolledDie;
        noted.controllerId = controller->getPlayerId();
        noted.eventAmount = value;
        noted.rollSides = 6;
        noted.turnPlayerId = game->getActivePlayer();
        game->noteTriggerEvent(noted);
        TriggerEvent once = noted;
        once.kind = rules::TriggerSpec::Event::RolledDieOnce;
        once.rollHighest = value;
        game->noteTriggerEvent(once);
    }
    EndOfTurnBuff buff;
    buff.targetPlayerId = controller->getPlayerId();
    buff.targetCardId = card->getId();
    buff.setsPT = true;
    buff.setsPower = true;
    buff.setsToughness = true;
    buff.setPower = results.at(0);
    buff.setToughness = results.at(1);
    buff.duration = serverrules::Duration::permanent();
    game->addEotBuffs({buff});
}
} // namespace

QSet<const Server_Card *> enteringWith(const Server_Game *game, const Server_Card *card)
{
    QSet<const Server_Card *> batch{card};
    for (const QPointer<QObject> &entered : game->enteredCards()) {
        const auto *each = qobject_cast<const Server_Card *>(entered.data());
        if (each && !enteredBefore(each, card)) {
            batch.insert(each);
        }
    }
    for (const auto &held : card->getEnteredWith()) {
        const auto *each = qobject_cast<const Server_Card *>(held.first.data());
        if (each && each->getZoneChanges() == held.second) {
            batch.insert(each);
        }
    }
    return batch;
}

void settleEarlierEntries(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int &settled,
                          GameEventStorage &ges)
{
    const QList<QPointer<QObject>> entered = game->enteredCards();
    if (entered.size() <= settled) {
        return;
    }
    QList<Server_Card *> cards;
    QList<QPair<QPointer<Server_ArrowTarget>, int>> batch;
    {
        serverrules::BoardEvalScope evalScope(game, library);
        for (int i = settled; i < entered.size(); ++i) {
            auto *card = qobject_cast<Server_Card *>(entered.at(i).data());
            if (!card) {
                continue;
            }
            const rules::CardFace *face = card->getFaceDown() ? nullptr : serverrules::faceOf(library, card);
            if (face && choosesAsItEnters(*face)) {
                return;
            }
            cards.append(card);
            batch.append({QPointer<Server_ArrowTarget>(card), card->getZoneChanges()});
        }
    }
    game->applyEnterReplacements(ges);
    for (Server_Card *card : cards) {
        card->setEnteredWith(batch);
    }
    settled = int(entered.size());
}

bool entersWithNoLoyalty(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Player *controller,
                         Server_Card *card)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face || !card->getEnteredCastFrom().isEmpty()) {
        return false;
    }
    const EffectPlanContext ctx = effectsupport::makePlanContext(game, library, controller, card, card, &face->svars,
                                                                 serverrules::livePlayers(game));
    const auto isZero = [&](const QString &amount) {
        if (face->svars.value(amount, amount).trimmed() == QLatin1String("Count$xPaid")) {
            return card->getXPaid() <= 0; // not cast: X is 0 (CR 107.3m)
        }
        int value = 0;
        return effectsupport::evalAmount(amount, ctx, &value) && value == 0;
    };
    const QString printed = face->loyalty.trimmed();
    bool plain = false;
    const int number = printed.toInt(&plain);
    if (!plain) {
        return !printed.isEmpty() && isZero(printed);
    }
    bool hasLine = false;
    for (const QString &keyword : face->keywords) {
        if (!keyword.startsWith(QLatin1String("etbCounter:LOYALTY"))) {
            continue;
        }
        const rules::EtbCounter line = rules::EtbCounter::parse(keyword, face->svars);
        if (!line.isValid() || line.countExpr.isEmpty() || !isZero(line.countExpr)) {
            return false;
        }
        hasLine = true;
    }
    return number == 0 && hasLine; // a bare 0 is set by text the server doesn't read
}

void applyEtbCounters(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      Server_Player *controller,
                      Server_Card *card,
                      const rules::CardFace &face,
                      GameEventStorage &ges,
                      const QSet<const Server_Card *> &enteringSet)
{
    if (card->getEtbCountersApplied()) {
        return;
    }
    Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
    if (!table || table->getCard(card->getId()) != card) {
        return;
    }
    // KW-MAYFLASHSAC (CR 603.7): it was cast with flash only the keyword gave, so its controller sacrifices it at the
    // beginning of the next cleanup step. A delayed trigger kept by the game; it follows the permanent and goes with
    // it.
    if (card->isMayFlashSacrificed() && !card->isOfferedTrigger()) {
        bool already = false;
        for (const EndStepDuty &have : game->getEndStepDuties()) {
            already = already || (have.playerId == controller->getPlayerId() && have.cardId == card->getId() &&
                                  have.source == card->getName());
        }
        if (!already) {
            EndStepDuty duty;
            duty.playerId = controller->getPlayerId();
            duty.cardId = card->getId();
            duty.setCard(card);
            duty.action = static_cast<int>(rules::TokenEffect::EndStep::SacrificeCleanup);
            duty.source = card->getName();
            game->addEndStepDuty(duty);
        }
    }
    // spell carries the X and kicker count the server recorded when it was cast
    EffectPlanContext ctx = effectsupport::makePlanContext(game, library, controller, card, card, &face.svars,
                                                           serverrules::livePlayers(game));
    ctx.excludeFromBoard = enteringSet; // it counts what was on the battlefield before they entered
    // Compleated: the starting loyalty was put on first; 2 fewer for each Phyrexian symbol paid with life (never below
    // 0). A copy or token was not cast, so it keeps all of it; a manual cast says nothing about how it was paid.
    if (face.keywords.contains(QStringLiteral("Compleated"))) {
        const int loyaltyId = card->counterIdForType(QStringLiteral("loyalty"));
        const int loyalty = card->getCounter(loyaltyId);
        const bool cast = !card->getEnteredCastFrom().isEmpty();
        if (cast && card->getManaSpent().isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:compleated"), card->getName(), {}, {},
                                   QStringLiteral("Compleated: payment not recorded (manual cast)"),
                                   QStringLiteral("enter"));
            const Event_GameLogNotice notice = gaplog::resolveRefusedNotice(
                card->getId(), effecthandlers::nameOf(card), ZoneNames::TABLE,
                QStringLiteral(
                    "Compleated by hand: lower its loyalty by 2 for each Phyrexian mana symbol paid with life"),
                true);
            ges.enqueueGameEvent(notice, controller->getPlayerId());
        } else if (cast && card->getSpentFrom().phyrexianLife > 0 && loyalty > 0) {
            const int lowered = qMax(0, loyalty - 2 * card->getSpentFrom().phyrexianLife);
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(card->getId());
            cmd.set_counter_type("loyalty");
            cmd.set_counter_value(lowered);
            ResponseContainer rc(0);
            controller->cmdSetCardCounter(cmd, rc, ges);
            serverrules::invalidateActiveEvalCache(game);
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_RESOLVED);
            notice.set_card_id(card->getId());
            notice.set_card_name(effecthandlers::nameOf(card).toStdString());
            notice.set_zone_name(ZoneNames::TABLE);
            notice.set_reason(QStringLiteral("Compleated: enters with %1 fewer loyalty counters")
                                  .arg(loyalty - lowered)
                                  .toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
        }
    }
    // KW-CHORUS: the {1} paid per count for a Chorus permanent's extra cost comes after the face's own announced costs;
    // each count is one more +1/+1 counter as the creature enters (through the counter replacements).
    {
        const QList<int> &counts = card->getEnteredAnnouncedCounts();
        const int own = static_cast<int>(rules::announcedCosts(face).size());
        int paid = counts.size() > own ? counts.at(own) : 0;
        if (paid > 0) {
            paid = effectsupport::replacedCounterCount(library, ctx.players, card, controller, QStringLiteral("P1P1"),
                                                       paid, controller, enteringSet);
        }
        if (paid > 0) {
            effecthandlers::addCounters(ges, controller, controller->getZones().value(ZoneNames::TABLE), card,
                                        QStringLiteral("P1P1"), paid);
        }
    }
    for (const QString &keyword : face.keywords) {
        const rules::EtbCounter etb = rules::EtbCounter::parse(keyword, face.svars);
        if (!etb.isValid()) {
            continue;
        }
        if (!etb.selfProps.isEmpty()) {
            const QString &from = card->getEnteredCastFrom();
            bool holds = true;
            for (const QString &prop : etb.selfProps) {
                const bool negate = prop.startsWith(QLatin1Char('!'));
                const QString name = negate ? prop.mid(1) : prop;
                bool value = false;
                if (name == QLatin1String("wasCastByYou")) {
                    value = !from.isEmpty();
                } else if (name == QLatin1String("wasCastFromYourHandByYou")) {
                    value = from == QLatin1String(ZoneNames::HAND);
                } else if (name == QLatin1String("impended")) {
                    value = card->isImpended();
                } else { // escaped: cast from the graveyard by a card that has Escape
                    bool hasEscape = false;
                    for (const QString &kw : face.keywords) {
                        hasEscape = hasEscape || kw.startsWith(QLatin1String("Escape"));
                    }
                    value = hasEscape && from == QLatin1String(ZoneNames::GRAVE);
                }
                holds = holds && value != negate;
            }
            if (!holds) {
                continue;
            }
        }
        if (!etb.adamant.isEmpty()) {
            // Adamant: at least three mana of one colour (or of the named colour) was spent to cast it. Unknown (a
            // manual cast) stays manual; a permanent that was not cast had nothing spent.
            QList<int> spent = card->getManaSpent();
            if (spent.isEmpty() && card->getEnteredCastFrom().isEmpty()) {
                spent = QList<int>(rules::ManaPool::TypeCount, 0);
            }
            if (spent.size() < rules::ManaPool::TypeCount) {
                continue;
            }
            bool holds = false;
            for (int i = 0; i < 5; ++i) {
                const bool colour =
                    etb.adamant == QLatin1String("*") || rules::ManaPool::letter(i) == etb.adamant.at(0);
                holds = holds || (colour && spent.at(i) >= 3);
            }
            if (!holds) {
                continue;
            }
        }
        if (!etb.checkSvar.isEmpty()) {
            int gate = 0;
            if (!effectsupport::evalAmount(etb.checkSvar, ctx, &gate) || !etb.compareHolds(gate)) {
                continue; // false, or unknown (a manual cast): the players add the counters
            }
        }
        int amount = etb.count;
        if (!etb.countExpr.isEmpty() && !effectsupport::evalAmount(etb.countExpr, ctx, &amount)) {
            continue;
        }
        if (amount <= 0) {
            continue;
        }
        // COUNTER-REPLACE: counters already on the battlefield (this card's own lines too) change how many land.
        amount = effectsupport::replacedCounterCount(library, ctx.players, card, controller, etb.type, amount,
                                                     controller, enteringSet);
        effecthandlers::addCounters(ges, controller, controller->getZones().value(ZoneNames::TABLE), card, etb.type,
                                    amount);
    }
    // "As this enters, choose a creature type ... it enters with a counter for each creature you control of that type"
    // (Banner of Kinship): the type was chosen as the card entered, so the amount reads it now.
    for (const rules::ScriptAbility &line : face.replacements) {
        const rules::ReplacementSpec &repl = rules::cachedReplacementSpec(face, line);
        if (repl.kind != rules::ReplacementSpec::EnterPromptLine || repl.enterPrompt.chooseCounterType.isEmpty()) {
            continue;
        }
        int amount = 0;
        RememberedCards chosen;
        EffectPlanContext counted = ctx;
        if (repl.enterPrompt.choosePlayer) {
            // `ChosenCtrl` reads the player the card kept as it entered (Canker Abomination).
            Server_Player *picked = nullptr;
            for (Server_Player *other : ctx.players) {
                if (other->getPlayerId() == card->getChosenPlayerId()) {
                    picked = other;
                }
            }
            if (!picked) {
                continue;
            }
            counted.chosenPlayer = picked;
        } else {
            if (card->getChosenType().isEmpty()) {
                continue;
            }
            // `ChosenType` reads the type the card kept as it entered.
            chosen.spellChosenType = card->getChosenType();
        }
        counted.remembered = &chosen;
        if (!effectsupport::evalAmount(repl.enterPrompt.chooseCounterAmount, counted, &amount) || amount <= 0) {
            continue;
        }
        const QString type = repl.enterPrompt.chooseCounterType;
        amount = effectsupport::replacedCounterCount(library, ctx.players, card, controller, type, amount, controller,
                                                     enteringSet);
        effecthandlers::addCounters(ges, controller, controller->getZones().value(ZoneNames::TABLE), card, type,
                                    amount);
    }
    // "Each other creature you control of the chosen type enters with an additional counter": the line is read off
    // every other existing face-up permanent (not ones entering in the same batch), judged with that permanent as
    // source.
    {
        serverrules::BoardEvalScope evalScope(game, library);
        auto checkHolder = [&](Server_Player *holderController, const Server_Card *holder) {
            if (holder == card || enteringSet.contains(holder) || !serverrules::exists(holder) ||
                holder->getFaceDown()) {
                return;
            }
            const rules::CardFace *holderFace = serverrules::faceOf(library, holder);
            for (const QString &keyword : holderFace ? holderFace->keywords : QStringList()) {
                const rules::EtbOtherCounter other = rules::EtbOtherCounter::parse(keyword, holderFace->svars);
                if (!other.isValid()) {
                    continue;
                }
                const rules::ValidSelector selector = rules::ValidSelector::parse(other.selector);
                const rules::CardFacts facts =
                    serverrules::factsOf(library, card, holderController == controller, false, false, holder);
                if (selector.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                const int amount = effectsupport::replacedCounterCount(
                    library, ctx.players, card, controller, other.type, other.count, holderController, enteringSet);
                if (amount <= 0) {
                    continue;
                }
                effecthandlers::addCounters(ges, controller, controller->getZones().value(ZoneNames::TABLE), card,
                                            other.type, amount, nullptr, holderController);
            }
        };
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
            serverrules::ensureStaticIndex(*cache);
            if (!cache->etbOtherCounterCards.isEmpty()) {
                // Copy before iterating: cmdSetCardCounter invalidates and clears the active cache.
                const QList<serverrules::BoardEvalCache::StaticCardRef> etbHolders = cache->etbOtherCounterCards;
                for (const serverrules::BoardEvalCache::StaticCardRef &ref : etbHolders) {
                    checkHolder(ref.player, ref.card);
                }
            }
        } else {
            for (Server_Player *holderController : ctx.players) {
                Server_CardZone *holderTable = holderController->getZones().value(ZoneNames::TABLE);
                for (const Server_Card *holder : holderTable ? holderTable->getCards() : QList<Server_Card *>()) {
                    if (holder == card || enteringSet.contains(holder) || !serverrules::exists(holder) ||
                        holder->getFaceDown()) {
                        continue;
                    }
                    const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
                    if (!printed) {
                        continue;
                    }
                    bool mayHaveEtbOther = false;
                    for (const QString &kw : printed->keywords) {
                        if (kw.trimmed().startsWith(QLatin1String("ETBReplacement"))) {
                            mayHaveEtbOther = true;
                            break;
                        }
                    }
                    if (!mayHaveEtbOther) {
                        continue;
                    }
                    checkHolder(holderController, holder);
                }
            }
        }
    }
    // PREPARED-2 (CR 614.12, 723.2): "enters prepared" is part of entering, so the designation is there before any
    // enters trigger is offered. A permanent without a prepare spell, or one that already has it, is left alone.
    if (!card->isPrepared() && hasPrepareSpell(&library, card)) {
        for (const QString &keyword : face.keywords) {
            if (rules::EtbPrepared::parse(keyword, face.svars).isValid()) {
                card->setPrepared(true);
                serverrules::invalidateActiveEvalCache(game);
                break;
            }
        }
    }
    applyEtbRollPt(game, library, controller, card, face, ges, enteringSet);
    card->setEtbCountersApplied(true);
}

void applyBackupCounters(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         Server_Player *controller,
                         Server_Card *source,
                         Server_Card *target,
                         int count,
                         GameEventStorage &ges,
                         ResolveRecord &record)
{
    Server_CardZone *table = target ? target->getZone() : nullptr;
    auto *targetController = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
    if (!controller || !target || !targetController || !serverrules::onBattlefield(target) || count <= 0) {
        return;
    }
    // The counters are put as the creature enters, so the permanents entering with it do not change how many land
    // (CR 614.12), except the target's own lines.
    const QString type = QStringLiteral("+1/+1");
    const int amount =
        effectsupport::replacedCounterCount(library, serverrules::livePlayers(game), target, targetController, type,
                                            count, controller, enteringWith(game, source));
    if (amount <= 0) {
        return;
    }
    effecthandlers::addCounters(ges, targetController, table, target, type, amount, &record.steps, controller);
}

namespace effecthandlers
{

QList<Server_Card *> createTokens(GameEventStorage &ges,
                                  Server_Player *owner,
                                  Server_CardZone *table,
                                  const rules::TokenAppearance &look,
                                  const QString &script,
                                  int count,
                                  QList<ResolveUndoStep> *undoSteps,
                                  const QString &pt)
{
    QList<Server_Card *> made;
    if (count <= 0 || !table) {
        return made;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::CreateTokens;
    step.playerId = owner->getPlayerId();
    for (int i = 0; i < count; ++i) {
        Server_Card *token =
            owner->createTokenCard(table, {look.name, QString(), script, look.types}, -1, look.row, look.annotation,
                                   true, ges, false, look.color, pt.isEmpty() ? look.pt : pt);
        if (!token) {
            break;
        }
        made.append(token);
        step.createdTokenIds.append(token->getId());
    }
    if (undoSteps) {
        undoSteps->append(step);
    }
    return made;
}

} // namespace effecthandlers
