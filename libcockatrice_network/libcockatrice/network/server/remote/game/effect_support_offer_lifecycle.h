#ifndef SERVER_EFFECT_SUPPORT_OFFER_LIFECYCLE_H
#define SERVER_EFFECT_SUPPORT_OFFER_LIFECYCLE_H

#include "server_trigger_offers.h"

#include <QList>
#include <QPair>
#include <QString>
#include <functional>
#include <libcockatrice/rules/valid_selector.h>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;
struct AbilityTokenMark;
struct TokenCardRef;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
struct ScriptAbility;
} // namespace rules

/**
 * The trigger offer lifecycle: damage events and their offers, withdrawing, grouping, naming and merging offers.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// The DamageDone event for @p source dealing damage to @p victim (a player) or to @p victimCard on @p victim's
/// battlefield. Facts are captured now, so a creature that dies of it is still judged as it was. @p sourceController
/// is the player whose side the source is on; @p sourceAttacking marks an attacking creature in combat damage;
/// @p amount is the damage dealt (TriggerCount$DamageAmount), -1 when not known.
TriggerEvent damageEvent(const rules::CardScriptLibrary &library,
                         Server_Card *source,
                         int sourceController,
                         Server_Player *victim,
                         Server_Card *victimCard,
                         bool combat,
                         bool sourceAttacking = false,
                         int amount = -1);

/// Offers the DamageDone triggers (Mode$ DamageDone / DamageDoneOnce) the @p events of one simultaneous damage deal
/// set off, ahead of anything that dies of it. Returns the (player id, card id) of every token put on a stack.
/// Games without card automation get nothing.
QList<QPair<int, int>> offerDamage(Server_Game *game, QList<TriggerEvent> events, GameEventStorage &ges);

/// TRIGGERED-TARGET-2: tells @p facts whether its controller is the player the damage of the DamageDone trigger offer
/// @p offer went to (`ControlledBy TriggeredTarget`), the player an attack trigger's attacker is attacking
/// (`ControlledBy TriggeredDefendingPlayer`), and the trigger's own event player (`ControlledBy TriggeredPlayer`).
/// Left unknown for any spell that is not an offered trigger, or when the particular field is unset on its event.
void applyTriggeredTargetFacts(rules::CardFacts &facts, const Server_Card *offer, int controllerId);

/// Removes the offered-trigger tokens in @p offers that are still on a stack (an undone deal or resolve, or an offer
/// that could not be kept). The `ActivationLimit$` / `Valiant$` use each one counted is given back, unless @p keepUse:
/// a declined offer was still triggered, so it keeps the turn's use.
void withdrawOffers(Server_Game *game,
                    const QList<QPair<int, int>> &offers,
                    GameEventStorage &ges,
                    bool keepUse = false);

/// G1a: shows how many triggers a grouped offer token (@p offer on @p owner's stack) stands for: its annotation ends
/// " xN" while it holds more than one, and has no count once it holds one.
void refreshOfferGroupText(Server_AbstractPlayer *owner, Server_Card *offer, GameEventStorage &ges);

/// #3103: whether the trigger @p line of @p face is one its controller decides on creature by creature: an optional
/// trigger on something entering the battlefield whose effect reads what entered ("you may discover X, where X is that
/// creature's toughness"). Such triggers get an offer each, named after what entered.
bool triggerNamesEntered(const rules::ScriptAbility &line, const rules::CardFace &face);

/// #3103: starts the text of every offer of a triggerNamesEntered() trigger with what entered and the number the
/// effect reads from it ("Trigger: [Big Lizard, toughness 7] ..."), as they are now. Nothing for a token that stands
/// for several. Run at the end of each command, so the number follows the board.
void refreshOfferNames(Server_Game *game, GameEventStorage &ges);

/// Merge (issue #1748): takes the other offers of the same trigger of the same script on @p owner's stack into
/// @p survivor's group, after its own members, in stack order. #2018: only the unbroken run of same-group offers
/// beside @p survivor in the game-wide stack order (StackService::getStackOrder) merges; any other object, from any
/// player, ends the run, so no stack object changes place. An offer with a per-watcher limit only merges with offers
/// from the same watcher; Ward, state, static-run, effect and ability offers never merge. An offer that would take the
/// group past @p memberLimit, or that @p keepApart holds back, stays as it is and ends the run. Returns how many
/// tokens were taken in.
int mergeOffers(Server_Player *owner,
                Server_Card *survivor,
                const rules::CardScriptLibrary &library,
                int memberLimit,
                GameEventStorage &ges,
                const std::function<bool(const Server_Card *)> &keepApart = {});

/// Card ref for an ability offer or stack copy of @p source: carries `tokenScript` when @p source is a script-made
/// token (not a copy of another card) so chooseFace() finds its script during cost payment, target checks and resolve.
TokenCardRef offerCardRef(const Server_Card *source);

/// R9: puts an ability offer on @p stack as a token of @p ref marked with @p mark (the face and offered SVar are set
/// by the caller, which differs per site). The token goes on top of the stack and is removed when it changes zone.
Server_Card *createAbilityOffer(Server_AbstractPlayer *player,
                                Server_CardZone *stack,
                                const TokenCardRef &ref,
                                const QString &annotation,
                                const AbilityTokenMark &mark,
                                GameEventStorage &ges);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_OFFER_LIFECYCLE_H
