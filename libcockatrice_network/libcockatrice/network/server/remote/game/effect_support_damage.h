#ifndef SERVER_EFFECT_SUPPORT_DAMAGE_H
#define SERVER_EFFECT_SUPPORT_DAMAGE_H

#include "server_card_effects.h"

#include <QList>
#include <QString>
#include <libcockatrice/rules/replacement_spec.h>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Damage prevention and replacement: prevention shields, Effect prevention, damage amount lines, redirects and
 * damage bodies.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// REPL-S4: damage of @p amount is about to be dealt to @p card on @p controller's battlefield. Uses up the card's
/// prevention shields (PreventDamage) against it, records one undo step per shield touched in @p record, tells the
/// players (DAMAGE_PREVENTED, sent to @p noticePlayerId's view) and returns how much is prevented. Manual damage
/// never calls this. A null @p card is the shield on the player himself (card id -1).
/// S5a: a shield with a `PreventionSubAbility$` runs it after preventing damage; @p library (when given) lets the
/// counters it puts go through the counter replacement lines too.
int usePreventShields(Server_Game *game,
                      Server_Player *controller,
                      const Server_Card *card,
                      int amount,
                      ResolveRecord &record,
                      GameEventStorage &ges,
                      int noticePlayerId,
                      const Server_Card *damageSource = nullptr,
                      const rules::CardScriptLibrary *library = nullptr,
                      bool combat = false,
                      bool forceUnpreventable = false);

/// A once-only shield with no victim filter that stopped damage stays on (spent) for the rest of that damage event.
/// Called when the event is over: removes every spent shield and records one undo step each in @p record.
void retireSpentPreventShields(Server_Game *game, ResolveRecord &record);

/// CANT-PREVENT: whether a `Mode$ CantPreventDamage` static (a face-up permanent's or a resolved Effect's) applies to
/// the damage @p source (controlled by @p sourceControllerId; null for unknown) deals now (CR 615.12). A spell whose
/// own Effect says so before it deals the damage counts too: its damage is planned before that Effect exists. The
/// prevention functions below ask this themselves; only Fog and the combat plan need to call it. @p victimCard is the
/// permanent the damage is dealt to (null for a player or unknown): an `Affected$` line only covers a card it names.
bool damageCantBePrevented(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           bool combat,
                           const Server_Card *victimCard = nullptr);

/// CR 122.1c: whether a shield counter on @p victimCard prevents the noncombat damage @p source (null for unknown)
/// deals to it now. The caller takes one counter off for the whole damage event.
bool shieldCounterPrevents(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           const Server_Card *victimCard);

/// CANT-PREVENT: the card whose "prevent that damage and make tokens" line applies to this combat damage although it
/// can't be prevented, or null. What the tokens line still does isn't read, so the damage is left to the players.
/// ("Prevent that damage and put counters" lines are read: replacedDamageAmount puts them without preventing.)
const Server_Card *unreadPreventionExtra(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Card *source,
                                         int sourceControllerId,
                                         const Server_Player *victim,
                                         const Server_Card *victimCard,
                                         int amount);

/// FX-PREVENT: true when a resolved Effect's `Prevent$ True` DamageDone line stops the damage of @p amount that
/// @p source (controlled by @p sourceControllerId; null for unknown) would deal to @p victim, or to @p victimCard on
/// its battlefield; @p effectName gets the name of the card whose effect did it. Nothing is changed on the board, so
/// there is no undo step. Manual damage never calls this. Also reads the face-up permanents' own supported `Prevent$
/// True` lines (rules::ReplacementSpec::DamagePrevention), with the permanent carrying the line as `Self` and
/// `EnchantedBy`'s host.
/// @p nonCombatOnly lines (`IsCombat$ False`) skip combat damage.
/// RX1: the query step. A once-only Effect line (`retiresEffect`) that prevents the damage is reported through @p by
/// when it is given: the Effect it belongs to (effectId) is then used up by the caller, with retireEffectStatic, only
/// when the damage really is prevented (CR 609.7b, 615.8). A caller that passes no @p by only asks whether the damage
/// is prevented and must not apply the answer. Another prevention that would also apply (a shield on the victim, a
/// second once-only line, one more source from @p spent) sets @p by->contested: the order is the player's to choose
/// and the caller refuses.
struct PreventingEffect
{
    int effectId = -1;         ///< out: the Effect whose once-only line prevented the damage, -1 when nothing retires
    bool contested = false;    ///< out: another prevention competes with the once-only line
    int gainLifePlayerId = -1; ///< out (RX2): the player who gains life equal to the damage prevented, -1 for nobody
    QList<int> spent;          ///< in: Effects already used up earlier in this resolve or combat step
};

bool effectPreventsDamage(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *source,
                          int sourceControllerId,
                          const Server_Player *victim,
                          const Server_Card *victimCard,
                          int amount,
                          bool combat,
                          QString *effectName,
                          PreventingEffect *by = nullptr);

/// RX1: the use step. Takes the Effect @p effectId off the game in this command and fills @p step, the undo step that
/// puts it back at the same index with the same id. False: no such Effect (nothing changed).
bool retireEffectStatic(Server_Game *game, int effectId, ResolveUndoStep &step);

/// DAMAGE-AMOUNT: the damage that really lands when @p amount from @p source (controlled by @p sourceControllerId) is
/// dealt to @p victim, or to @p victimCard on its battlefield, after every face-up permanent's and resolved Effect's
/// DamageAmountLine (doubling, tripling, "prevent N", "prevent half", "prevent all but N", "minus N", "plus N", raise
/// to power, "put that many counters on it instead"). CR 616.1: the affected player orders every replacement line on
/// the event, including the "put counters" lines and the prevention shield, so the server tries every order and takes
/// the outcome that player wants: more +1/+1 counters (and other helpful counters), fewer -1/-1 counters (and other
/// harmful ones), less damage, and for equal wishes the one that uses the least shield. When the wishes conflict (no
/// order is at least as good on every one), or the result needs two kinds of counters, @p refusal gets the reason
/// (already in the gap log), no counters are reported and the caller must refuse the damage: every caller that passes
/// @p counters passes @p refusal too. @p prevented gets how much was stopped and @p preventedBy the name of a
/// preventing card. Nothing is changed on the board, so there is no undo step; manual damage never calls this.
/// Callers that don't apply it must pass `appliesDamageAmount = false` to blockingReplacer so the line still refuses
/// automation. Call after effectPreventsDamage said no.
/// A victim's own "put that many counters on it instead" line (ToCounters) is read only when @p counters is given: all
/// the damage then counts as prevented, and @p counters / @p counterType say what to put on @p victimCard.
/// UNPREVENTABLE-EFFECTS: when the damage can't be prevented (CR 615.12) that line prevents nothing: with
/// `AlwaysReplace$ True` ("that many") the damage is dealt in full and @p counters gets the same number, once per
/// event; without it ("for each 1 damage prevented this way") the damage is dealt and no counters come. A duplicate
/// line on the same card is one replacement effect and applies once; several lines that put the same counters once
/// they have replaced the damage put them once.
/// F2-2: @p shield is what the victim's prevention shields can still stop. It is one more prevention line in the same
/// ordering (CR 616.1: the damaged side picks the order; for example a shield can stop damage before a -1/-1 counter
/// line, or stay unused after a +1/+1 counter line has replaced the damage). @p shieldUsed gets how much of it the
/// damage uses; the caller takes that much from the shields (usePreventShields) or plans a Prevent step, and the
/// return value already has it off. With card effects off nothing else applies and only the shield comes off.
/// t8-588: @p retire is the Effects already used up by this resolve. An Effect's once-only amount line ("the next time
/// that source would deal damage, it deals double instead") that applies is added to it, and one already listed is
/// skipped; the caller retires the added Effects (retireEffectStatic) as part of the same undo unit. Without it the
/// line applies and nothing retires (a preview).
int replacedDamageAmount(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         int *prevented = nullptr,
                         QString *preventedBy = nullptr,
                         int *counters = nullptr,
                         QString *counterType = nullptr,
                         int shield = 0,
                         int *shieldUsed = nullptr,
                         bool forceUnpreventable = false,
                         QString *refusal = nullptr,
                         QList<int> *retire = nullptr);

/// C3a: the permanent whose supported `DamageDone | DamageTarget$ Self` line (rules::ReplacementSpec::
/// DamageRedirectLine) takes this damage instead of @p victim / @p victimCard ("all damage that would be dealt to you
/// is dealt to CARDNAME instead"). `holder` is null when nothing redirects it. `refusal` (already in the gap log) is
/// set when the server can't tell what happens: several permanents redirect it, the holder is not a creature, or
/// another effect (prevention, protection, a shield, an amount line) also changes the original damage, which the
/// damaged player would order. The caller then deals the damage to `holder` as a fresh event, so the redirect is not
/// applied twice. Nothing changes.
/// RX3: a resolved Effect's once-only line can send the damage to a player instead (@ref player, with @ref holder
/// null): the Effect @ref effectId is then used up by the caller (retireEffectStatic) when it deals the damage there.
/// @p spent are the Effects the caller used up already in this resolve.
struct DamageRedirect
{
    Server_Card *holder = nullptr;
    Server_Player *holderController = nullptr;
    Server_Player *player = nullptr; ///< RX3: the player the damage goes to, instead of a card
    int effectId = -1;               ///< RX3: the Effect a once-only line used up, -1 for a permanent's own line
    QString name;                    ///< RX3: the name of that Effect's card
    QString refusal;
    [[nodiscard]] bool applies() const
    {
        return holder || player;
    }
};
DamageRedirect damageRedirect(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Card *source,
                              int sourceControllerId,
                              const Server_Player *victim,
                              const Server_Card *victimCard,
                              int amount,
                              bool combat,
                              const QList<int> &spent = {});

/// C3b: the permanent whose supported `DamageDone | ReplaceWith$ Mill/GainLife` line (rules::ReplacementSpec::
/// DamageBodyLine) replaces this damage to a player: the damage is not dealt and the body runs with its amount.
/// S5b: a resolved Effect's DamageBodyLine is read too when its source / target selector reads what the Effect
/// remembers; @ref rememberedCards / @ref rememberedPlayers then hold that set for the body.
/// `holder` is null when no line applies. `refusal` (already in the gap log) is set when the server can't tell what
/// happens: several lines, a permanent victim, a preventing line while the damage can't be prevented, or another effect
/// (prevention, protection, a shield, an amount line) also changes the damage. Nothing changes.
/// The lines of the Effects in @p spent, which the caller used up already in this resolve, are not read.
struct DamageBodyHit
{
    Server_Card *holder = nullptr;
    Server_Player *holderController = nullptr;
    rules::ReplacementSpec::DamageBody body;
    /// S5b: the line that matched, so a redirect body can be planned from it (a permanent's own line or an Effect's).
    rules::ReplacementSpec spec;
    /// S5b: what the replacing Effect remembers (empty for a permanent's own line, whose memory is on the card).
    QList<Server_Card *> rememberedCards;
    QList<int> rememberedPlayers;
    int effectId = -1;          ///< S5b: the EffectStatic that holds the line, -1 for a permanent's own line
    bool retiresEffect = false; ///< a "the next time" line: its Effect is used up by the damage it replaces
    bool dealsToo = false;      ///< the damage can't be prevented: it is dealt, and the body still runs (CR 615.12)
    QString refusal;
};
DamageBodyHit damageBody(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         const QList<int> &spent = {});

/// PREVENT-TOKEN: an Effect's line that prevents this combat damage and makes that many tokens.
struct DamageTokenPrevention
{
    Server_Player *controller = nullptr; ///< who gets the tokens; null when no such line applies
    QString tokenScript;
    QString effectName;
    /// t8-487: the EffectStatic the line belongs to when the line retires it after the tokens are made, else -1.
    int effectId = -1;
};
DamageTokenPrevention effectTokenPrevention(Server_Game *game,
                                            const rules::CardScriptLibrary &library,
                                            const Server_Card *source,
                                            int sourceControllerId,
                                            const Server_Player *victim,
                                            const Server_Card *victimCard,
                                            int amount);

/// The DAMAGE_PREVENTED notice for damage an effect stopped (effectPreventsDamage), sent to @p noticePlayerId's view.
void noticeEffectPrevented(GameEventStorage &ges,
                           int noticePlayerId,
                           const Server_Card *victimCard,
                           int amount,
                           const QString &effectName);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_DAMAGE_H
