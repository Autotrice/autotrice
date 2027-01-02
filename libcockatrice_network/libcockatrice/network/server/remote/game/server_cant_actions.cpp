#include "server_cant_actions.h"

#include "../server.h"
#include "../server_room.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <functional>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/cant_action_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_specs/cant_actions_link_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

namespace
{

/// Visits every live static line (a face-up permanent's, then an active Effect's) until @p visit answers true.
/// @p visit gets the line, the face holding it, its controller, its source card and the Effect hosting it (null for a
/// permanent's line; an Effect's lines are in the command zone). Only when card effects are automated.
bool anyStatic(Server_Game *game,
               const rules::CardScriptLibrary &library,
               const std::function<bool(const rules::ScriptAbility &,
                                        const rules::CardFace &,
                                        Server_Player *,
                                        const Server_Card *,
                                        const EffectStaticSource *)> &visit)
{
    if (!game || !game->getAutomateCardEffects()) {
        return false;
    }
    BoardEvalScope evalScope(game, library);
    // The scope's static index lists every face-up permanent printing a static line, so a board of
    // vanilla permanents costs nothing here.
    if (const BoardEvalCache *index = scopeStaticIndex(game, library)) {
        for (const BoardEvalCache::StaticCardRef &ref : index->cardsWithStatics) {
            // The index only narrows which cards are looked at; each is rechecked as the full scan did.
            if (ref.card->getFaceDown() || ref.card->isOfferedTrigger() || !exists(ref.card)) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, ref.card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (visit(ability, *face, ref.player, ref.card, nullptr)) {
                    return true;
                }
            }
        }
    }
    for (const EffectStaticSource &source : effectStaticSources(game, library)) {
        if (source.controller && source.face &&
            visit(source.ability, *source.face, source.controller, source.card, &source)) {
            return true;
        }
    }
    return false;
}

/// Whether a static's condition holds now; a condition the server can't measure does not apply it.
bool conditionHolds(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const QList<Server_Player *> &players,
                    const rules::StaticCondition &condition,
                    const rules::CardFace &face,
                    Server_Player *controller,
                    const Server_Card *source)
{
    return staticConditionMatch(game, library, players, condition, face, controller, source) == rules::Match::Yes;
}

/// Whether @p target is @p controller's (for the `YouCtrl` / `OppCtrl` selectors).
bool controlledBy(const Server_Card *target, const Server_Player *controller)
{
    return target && target->getZone() && controller && target->getZone()->getPlayer() == controller;
}

bool selectorMatches(const rules::ValidSelector &selector,
                     const rules::CardScriptLibrary &library,
                     const Server_Card *target,
                     Server_Player *controller,
                     const Server_Card *source,
                     const EffectStaticSource *effect = nullptr)
{
    const bool sourceAttachedTo = source && target && source->getParentCard() == target;
    rules::CardFacts facts =
        factsOf(library, target, controlledBy(target, controller), target == source, sourceAttachedTo, source);
    if (effect) {
        markRemembered(facts, *effect, target); // `Card.IsRemembered`: the Effect's held set
    }
    return selector.matches(facts) == rules::Match::Yes;
}

} // namespace

int drawLimit(const Server_Player *player)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return -1;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return -1;
    }
    int limit = -1;
    const QList<Server_Player *> players = livePlayers(game);
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *card, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantDrawStatic> spec = rules::cachedCantDrawStatic(face, ability);
                  if (!spec->isSupported() || !spec->affects(controller == player)) {
                      return false;
                  }
                  if (spec->commandZone && !effect) {
                      return false; // only an Effect's own static lives in the command zone
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, card)) {
                      return false;
                  }
                  limit = limit < 0 ? spec->drawLimit : qMin(limit, spec->drawLimit);
                  return limit == 0;
              });
    return limit;
}

bool drawsFromBottom(const Server_Player *player)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return false;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return false;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool fromBottom = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *card, const EffectStaticSource *) {
                  const std::shared_ptr<const rules::DrawFromBottomStatic> spec =
                      rules::cachedDrawFromBottomStatic(face, ability);
                  if (!spec->isSupported() || !spec->affects(controller == player)) {
                      return false;
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, card)) {
                      return false;
                  }
                  fromBottom = true;
                  return true;
              });
    return fromBottom;
}

namespace
{
/// True when a `ValidCause$ Triggered.YouCtrl` static controlled by @p controller covers the cause: a triggered ability
/// (named by @p causeTriggered, or the one resolving now) that @p controller controls. The causing player is
/// @p causePlayer, or the controller of the effect resolving now.
bool triggeredByController(const Server_Game *game,
                           bool causeTriggered,
                           const Server_Player *causePlayer,
                           const Server_Player *controller)
{
    if (!causeTriggered && !game->isResolvingTriggered()) {
        return false;
    }
    const int causeId = causePlayer ? causePlayer->getPlayerId() : game->getResolvingControllerId();
    return controller && causeId == controller->getPlayerId();
}
} // namespace

bool canLeave(const Server_Card *card,
              CantLeaveAction action,
              bool forCost,
              Server_Player *causePlayer,
              bool causeTriggered)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const bool exile = action == CantLeaveAction::Exile;
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantSacrificeStatic> spec =
                      rules::cachedCantSacrificeStatic(face, ability);
                  // `Mode$ CantSacrifice` stops a sacrifice, `Mode$ CantExile` an exile.
                  if (!spec->isSupported() || spec->exile != exile) {
                      return false;
                  }
                  // `ValidCause$ Triggered.YouCtrl`: only a triggered ability its controller controls, never a cost.
                  if (spec->causeTriggered &&
                      (forCost || !triggeredByController(game, causeTriggered, causePlayer, controller))) {
                      return false;
                  }
                  const bool causeMatches = spec->cause == rules::CantSacrificeStatic::Cause::Any ||
                                            (forCost && spec->cause == rules::CantSacrificeStatic::Cause::ForCost) ||
                                            (!forCost && spec->cause == rules::CantSacrificeStatic::Cause::NotCost);
                  if (!causeMatches ||
                      (spec->hasCard && !selectorMatches(spec->card, *library, card, controller, source, effect)) ||
                      !conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  // `ValidCause$ SpellAbility.OppCtrl`: only a spell or ability an opponent of the static's
                  // controller causes. A cause nobody recorded is refused, never treated as allowed.
                  if (spec->causeOpponent) {
                      if (!causePlayer) {
                          stopped = true;
                          return true;
                      }
                      if (causePlayer == controller) {
                          return false;
                      }
                  }
                  stopped = true;
                  return true;
              });
    if (stopped) {
        return false;
    }
    // A supported CantExile is always the `ValidCause$ Triggered.YouCtrl` form, which a granted line never applies
    // (below), so an exile is not checked against them.
    if (exile) {
        return true;
    }
    // An Animate's `staticAbilities$ Mode$ CantSacrifice` line lives on the receiver's buff for the animation's
    // duration ("Self" is the receiver), so it ends with the buff or when the resolve is undone.
    const StaticGrants granted(game, *library, false, true);
    if (!granted.empty()) {
        for (const GrantedStatic &line : granted.of(card)) {
            if (line.uncertain || line.ability.api != QLatin1String("CantSacrifice")) {
                continue;
            }
            const std::shared_ptr<const rules::CantSacrificeStatic> spec =
                line.face ? rules::cachedCantSacrificeStatic(*line.face, line.ability)
                          : std::make_shared<const rules::CantSacrificeStatic>(
                                rules::CantSacrificeStatic::parse(line.ability));
            Server_Player *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
            const bool causeMatches = spec->cause == rules::CantSacrificeStatic::Cause::Any ||
                                      (forCost && spec->cause == rules::CantSacrificeStatic::Cause::ForCost) ||
                                      (!forCost && spec->cause == rules::CantSacrificeStatic::Cause::NotCost);
            if (!spec->isSupported() || spec->exile || spec->causeTriggered || !causeMatches ||
                (spec->hasCard && !selectorMatches(spec->card, *library, card, controller, card)) ||
                !conditionHolds(game, *library, players, spec->condition, *line.face, controller, card)) {
                continue;
            }
            if (spec->causeOpponent && causePlayer && causePlayer == controller) {
                continue;
            }
            return false;
        }
    }
    return true;
}

bool canSacrifice(const Server_Card *card, bool forCost, Server_Player *causePlayer, bool causeTriggered)
{
    return canLeave(card, CantLeaveAction::Sacrifice, forCost, causePlayer, causeTriggered);
}

bool canExile(const Server_Card *card, Server_Player *causePlayer, bool causeTriggered)
{
    return canLeave(card, CantLeaveAction::Exile, /*forCost=*/false, causePlayer, causeTriggered);
}

bool canCrew(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  // Crew and Saddle share the payment: a `CantCrew` in a combined combat mode stops both.
                  const std::shared_ptr<const rules::CantModeCardStatic> spec =
                      rules::cachedCantCrewStatic(face, ability);
                  if (!spec->present) {
                      return false;
                  }
                  if (!spec->card.unsupported.isEmpty() ||
                      !selectorMatches(spec->card, *library, card, controller, source, effect)) {
                      return false;
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

namespace
{
bool canPhase(const Server_Card *card, bool phaseOut)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantPhaseStatic> spec =
                      rules::cachedCantPhaseStatic(face, ability);
                  if (!spec->isSupported() || spec->phaseOut != phaseOut ||
                      !selectorMatches(spec->card, *library, card, controller, source, effect)) {
                      return false;
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}
} // namespace

bool canPhaseOut(const Server_Card *card)
{
    return canPhase(card, true);
}

bool canPhaseIn(const Server_Card *card)
{
    return canPhase(card, false);
}

bool canTransform(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantModeCardStatic> spec =
                      rules::cachedCantTransformStatic(face, ability);
                  if (!spec->present) {
                      return false;
                  }
                  if (!spec->card.unsupported.isEmpty() ||
                      !selectorMatches(spec->card, *library, card, controller, source, effect)) {
                      return false;
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

bool canPutCounter(const Server_Card *card, const QString &counterType)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantPutCounterStatic> spec =
                      rules::cachedCantPutCounterStatic(face, ability);
                  if (!spec->isSupported() || !spec->hasCard || !spec->stopsCounter(counterType)) {
                      return false;
                  }
                  if (!selectorMatches(spec->card, *library, card, controller, source, effect) ||
                      !conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

bool canPutPlayerCounter(const Server_Player *player, const QString &counterName)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::CantPutCounterStatic> spec =
                      rules::cachedCantPutCounterStatic(face, ability);
                  if (!spec->isSupported() || !spec->hasPlayer || !spec->stopsCounter(counterName)) {
                      return false;
                  }
                  const bool controllerIsTarget = controller == player;
                  using W = rules::ValidSelector::PlayerWord;
                  const bool whoMatches =
                      spec->rememberedPlayer ? effect && effect->rememberedPlayers.contains(player->getPlayerId())
                                             : (spec->who == W::Player || (spec->who == W::You && controllerIsTarget) ||
                                                (spec->who == W::Opponent && !controllerIsTarget));
                  if (!whoMatches ||
                      !conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

bool canBecomeMonarch(const Server_Player *player)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *) {
                  const std::shared_ptr<const rules::CantBecomeMonarchStatic> spec =
                      rules::cachedCantBecomeMonarchStatic(face, ability);
                  if (!spec->isSupported() || !spec->affects(controller == player) ||
                      !conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

namespace
{

/// True when the activated or triggered line the offer token @p card stands for says `CantCopy$ True`, read from its
/// live source's printed face (the ability on the stack stays as printed even if the source lost its abilities).
bool offeredLineCantCopy(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!card->isOfferedTrigger()) {
        return false;
    }
    const Server_Card *source = card->getOfferedTriggerSource();
    const rules::CardFace *sourceFace = source ? printedFaceOf(library, source) : nullptr;
    if (!sourceFace) {
        return false;
    }
    rules::ScriptAbility line;
    bool found = false;
    if (card->isOfferedAbility()) {
        found = rules::AttachSpec::activatedAbility(*sourceFace, card->getOfferedAbility(), line);
    } else if (card->getOfferedTrigger() >= 0 && card->getOfferedTrigger() < sourceFace->triggers.size()) {
        line = sourceFace->triggers[card->getOfferedTrigger()];
        found = true;
    }
    return found && rules::CantActionsLinkSpec(line).cantCopy().trimmed() == QLatin1String("True");
}

} // namespace

void latchOfferedCantCopy(const rules::CardScriptLibrary &library, Server_Card *token)
{
    if (token && offeredLineCantCopy(library, token)) {
        token->setOfferedCantCopy(true);
    }
}

bool canBeCopied(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    // CantCopy$ True on the activated or triggered line this stack object stands for: "this ability can't be copied".
    // The stack token has no face of its own, so this is read before the face check; the source's printed face is used
    // because the ability on the stack stays as it was even if the source has since lost its abilities (CR 113.7a).
    if (card->isOfferedTrigger() && (card->getOfferedCantCopy() || (library && offeredLineCantCopy(*library, card)))) {
        return false;
    }
    const rules::CardFace *face = library ? faceOf(*library, card) : nullptr;
    if (!face) {
        return true;
    }
    Server_Player *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    if (!controller) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    for (const rules::ScriptAbility &ability : face->statics) {
        const std::shared_ptr<const rules::CantBeCopiedStatic> spec = rules::cachedCantBeCopiedStatic(*face, ability);
        if (spec->isSupported() && conditionHolds(game, *library, players, spec->condition, *face, controller, card)) {
            return false;
        }
    }
    return true;
}

bool canDiscard(const Server_Player *player, const Server_Player *causePlayer)
{
    Server_Game *game = player ? player->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool stopped = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *) {
                  const std::shared_ptr<const rules::CantDiscardStatic> spec =
                      rules::cachedCantDiscardStatic(face, ability);
                  if (!spec->isSupported() || !spec->affects(controller == player) ||
                      !conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  // `ValidCause$ SpellAbility.OppCtrl`: a cause the static's controller controls is allowed; an
                  // unrecorded cause is refused, never treated as allowed.
                  if (spec->causeOpponent && causePlayer && causePlayer == controller) {
                      return false;
                  }
                  stopped = true;
                  return true;
              });
    return !stopped;
}

bool legendRuleApplies(const Server_Card *card)
{
    if (!card || !card->getZone() || !card->getZone()->getPlayer()) {
        return true;
    }
    Server_Game *game = card->getZone()->getPlayer()->getGame();
    if (!game || !game->getAutomateCardEffects()) {
        return true;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return true;
    }
    const QList<Server_Player *> players = livePlayers(game);
    bool exempt = false;
    anyStatic(game, *library,
              [&](const rules::ScriptAbility &ability, const rules::CardFace &face, Server_Player *controller,
                  const Server_Card *source, const EffectStaticSource *effect) {
                  const std::shared_ptr<const rules::IgnoreLegendRuleStatic> spec =
                      rules::cachedIgnoreLegendRuleStatic(face, ability);
                  if (!spec->isSupported()) {
                      return false;
                  }
                  if (spec->hasCard && !selectorMatches(spec->card, *library, card, controller, source, effect)) {
                      return false;
                  }
                  if (!conditionHolds(game, *library, players, spec->condition, face, controller, source)) {
                      return false;
                  }
                  exempt = true;
                  return true;
              });
    return !exempt;
}

} // namespace serverrules
