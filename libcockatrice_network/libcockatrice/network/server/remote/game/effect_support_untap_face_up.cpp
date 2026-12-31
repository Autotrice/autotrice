// Untap and turn-face-up replacements, split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using serverrules::faceOf;

namespace effectsupport
{
QList<std::pair<int, int>>
untapRestrictedCards(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId)
{
    QList<std::pair<int, int>> out;
    if (!game->getAutomateCardEffects()) {
        return out;
    }
    auto *active = qobject_cast<Server_Player *>(game->getPlayers().value(activePlayerId, nullptr));
    if (!active || active->getConceded()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            if (holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::UntapPrevention) {
                    continue;
                }
                if (spec.untapBlock.condition.conditional &&
                    serverrules::gateConditionHolds(game, library, spec.untapBlock.condition, *face, holderPlayer,
                                                    holder) != rules::Match::Yes) {
                    continue;
                }
                for (const Server_Card *card : serverrules::permanentsOf(active)) {
                    if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFacts facts = serverrules::factsOf(
                        library, card, holderPlayer == active, card == holder, holder->getParentCard() == card, holder);
                    const std::pair<int, int> entry{activePlayerId, card->getId()};
                    if (spec.untapBlock.validCard.matches(facts) == rules::Match::Yes && !out.contains(entry)) {
                        out.append(entry);
                    }
                }
            }
        }
    }
    // An Animate-granted "doesn't untap during your untap step while it has a <type> counter" line.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.untapHeldCounter.isEmpty() || buff.targetPlayerId != activePlayerId) {
            continue;
        }
        for (const Server_Card *card : serverrules::permanentsOf(active)) {
            const int counterId = card->counterIdForType(buff.untapHeldCounter);
            const std::pair<int, int> entry{activePlayerId, card->getId()};
            if (card->getId() == buff.targetCardId && card->getTapped() && counterId >= 0 &&
                card->getCounter(counterId) > 0 && !out.contains(entry)) {
                out.append(entry);
            }
        }
    }
    // C4: an Effect's `Event$ Untap | ValidCard$ <selector>.IsRemembered` line holds the cards it remembers.
    for (const serverrules::EffectReplacementSource &effect : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < effect.lines.size(); ++i) {
            rules::ReplacementSpec::UntapBlock block;
            if (effect.lines[i].api != QLatin1String("Untap") ||
                !rules::ReplacementSpec::parseEffectUntapBlock(effect.lines[i], block)) {
                continue;
            }
            // `Player.Activator`: the step of the effect's controller; `Player.IsRemembered`: the step of the player
            // the effect remembers; `You`: the one of the card's controller, which is whoever's table is scanned.
            if (block.activator && (!effect.controller || effect.controller->getPlayerId() != activePlayerId)) {
                continue;
            }
            if (block.rememberedPlayer && !effect.rememberedPlayers.contains(activePlayerId)) {
                continue;
            }
            if (block.condition.conditional && effect.face && effect.controller &&
                serverrules::gateConditionHolds(game, library, block.condition, *effect.face, effect.controller,
                                                effect.card) != rules::Match::Yes) {
                continue;
            }
            for (const Server_Card *card : serverrules::permanentsOf(active)) {
                if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                    (block.rememberedCards && !effect.remembered.contains(card))) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(library, card, effect.controller == active, false, false);
                if (block.rememberedCards) {
                    facts.rememberedKnown = true;
                    facts.isRemembered = true;
                }
                const std::pair<int, int> entry{activePlayerId, card->getId()};
                if (block.validCard.matches(facts) == rules::Match::Yes && !out.contains(entry)) {
                    out.append(entry);
                }
            }
        }
    }
    return out;
}

QList<UntapCounterTake>
untapCounterTakes(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId)
{
    QList<UntapCounterTake> out;
    if (!game->getAutomateCardEffects()) {
        return out;
    }
    auto *active = qobject_cast<Server_Player *>(game->getPlayers().value(activePlayerId, nullptr));
    Server_CardZone *activeTable =
        (active && !active->getConceded()) ? active->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!activeTable) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    const auto take = [&](const rules::CardFace &face, const rules::ScriptAbility &line, Server_Player *holderPlayer,
                          const Server_Card *holder) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, line);
        if (spec.kind != rules::ReplacementSpec::UntapCounterRemoval) {
            return;
        }
        if (spec.untapCounter.condition.conditional &&
            serverrules::gateConditionHolds(game, library, spec.untapCounter.condition, face, holderPlayer, holder) !=
                rules::Match::Yes) {
            return;
        }
        for (const Server_Card *card : activeTable->getCards()) {
            if (!card->getTapped() || card->getFaceDown() || card->getPhasedOut() || card->isOfferedTrigger() ||
                std::any_of(out.cbegin(), out.cend(),
                            [card](const UntapCounterTake &t) { return t.cardId == card->getId(); })) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(library, card, holderPlayer == active, card == holder,
                                                                holder->getParentCard() == card, holder);
            if (spec.untapCounter.validCard.matches(facts) == rules::Match::Yes) {
                out.append({card->getId(), spec.untapCounter.counterType, spec.untapCounter.amount,
                            spec.untapCounter.untapIfRemoved});
            }
        }
    };
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            if (holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                take(*face, line, holderPlayer, holder);
            }
        }
    }
    // A line a Continuous static granted (`AddReplacementEffect$`): the receiver is the card the source names, the
    // grantor's face holds the SVars.
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        if (source.effectId >= 0 || !source.face || !source.card || !source.controller || source.card->getPhasedOut()) {
            continue;
        }
        for (const rules::ScriptAbility &line : source.lines) {
            take(*source.face, line, source.controller, source.card);
        }
    }
    return out;
}

QString turnFaceUpRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          Server_Player *controller)
{
    if (turnFaceUpBlocked(game, library, card, controller)) {
        return QStringLiteral("a replacement effect keeps this permanent from being turned face up");
    }
    if (!turnFaceUpCounters(game, library, const_cast<Server_Card *>(card), controller)) {
        return QStringLiteral("the counters it gets as it turns face up can't be read");
    }
    return {};
}

std::optional<QList<std::pair<QString, int>>> turnFaceUpCounters(Server_Game *game,
                                                                 const rules::CardScriptLibrary &library,
                                                                 Server_Card *card,
                                                                 Server_Player *controller)
{
    QList<std::pair<QString, int>> out;
    if (!game || !card || !controller) {
        return out;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return out;
    }
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    for (const rules::ScriptAbility &line : face->replacements) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
        if (spec.kind != rules::ReplacementSpec::TurnFaceUpCounterLine) {
            continue;
        }
        int base = spec.turnFaceUpCounters.counterNum;
        if (!spec.turnFaceUpCounters.counterExpr.isEmpty()) {
            // The permanent is face up by now, so its own board entry and SVars answer the amount (X and the like).
            EffectPlanContext ctx;
            ctx.game = game;
            ctx.caster = controller;
            ctx.library = &library;
            ctx.spell = card;
            ctx.sourcePermanent = card;
            ctx.svars = &face->svars;
            ctx.players = live;
            if (!evalAmount(spec.turnFaceUpCounters.counterExpr, ctx, &base)) {
                return std::nullopt; // unreadable: the turn-up is refused, never run with the counters dropped
            }
            if (base <= 0) {
                continue; // a readable zero puts no counters; the permanent still turns face up
            }
        }
        for (const QString &type : spec.turnFaceUpCounters.counterTypes) {
            const int amount = replacedCounterCount(library, live, card, controller, type, base, controller);
            if (amount > 0) {
                out.append({type, amount});
            }
        }
    }
    return out;
}

QList<std::pair<QString, int>> applyTurnFaceUpCounters(GameEventStorage &ges,
                                                       Server_Player *controller,
                                                       Server_CardZone *table,
                                                       Server_Card *card,
                                                       const QList<std::pair<QString, int>> &counters)
{
    QList<std::pair<QString, int>> put;
    for (const auto &[type, amount] : counters) {
        const int before = card->getCounter(card->counterIdForType(type));
        effecthandlers::addCounters(ges, controller, table, card, type, amount, nullptr, controller, false);
        if (card->getCounter(card->counterIdForType(type)) != before) {
            put.append({type, amount});
        }
    }
    return put;
}

void undoTurnFaceUpCounters(GameEventStorage &ges,
                            int playerId,
                            Server_CardZone *table,
                            Server_Card *card,
                            const QList<std::pair<QString, int>> &counters)
{
    for (const auto &[type, amount] : counters) {
        const int left = card->getCounter(card->counterIdForType(type)) - amount;
        mutators::setCardCounterByType(ges, playerId, table, card, type, qMax(0, left));
    }
}
} // namespace effectsupport
