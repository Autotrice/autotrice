#ifndef SERVER_EFFECT_SUPPORT_COUNTER_MILL_H
#define SERVER_EFFECT_SUPPORT_COUNTER_MILL_H

#include "effect_support_replacement_gates.h"
#include "server_card_effects.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/replacement_spec.h>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Counter and mill replacements: counterGate, replacedCounterCount, replacedMillCount, keyword damage as counters.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// The name of the kind of counter @p id on @p card.
QString counterKindOf(const Server_Card *card, int id);

/// #4372: counters about to be put on one card or player, as the lines that change how many land (`Event$ AddCounter`)
/// see it.
struct CounterPlacement
{
    /// On @p card, on the battlefield under @p controller or in another zone. @p ability is the spell or ability on the
    /// stack that puts them; null when none does (combat damage, a permanent entering with them).
    static CounterPlacement onCard(const Server_Card *card,
                                   const Server_Player *controller,
                                   const QString &counterType,
                                   const Server_Player *source,
                                   const Server_Card *ability = nullptr);
    /// More of the counter @p counterId that @p card already has, which may be one without a name.
    static CounterPlacement moreOf(const Server_Card *card,
                                   const Server_Player *controller,
                                   int counterId,
                                   const Server_Player *source,
                                   const Server_Card *ability = nullptr);
    /// On a permanent that isn't there yet or isn't picked yet (@p controller null when that isn't known either).
    static CounterPlacement onNewPermanent(const Server_Player *controller,
                                           const QString &counterType,
                                           const Server_Player *source,
                                           const Server_Card *ability = nullptr);
    static CounterPlacement onPlayer(const Server_Player *player,
                                     const QString &counterType,
                                     const Server_Player *source,
                                     const Server_Card *ability = nullptr);

    const Server_Card *card = nullptr;
    const Server_Player *controller = nullptr;
    const Server_Player *player = nullptr;
    QString counterType;         ///< any spelling; empty or a comma list when the kind isn't one known kind
    bool unnamedCounter = false; ///< a counter without a name, as a plain coloured one: not a kind a line can name
    const Server_Player *source = nullptr;
    const Server_Card *ability = nullptr;
    /// The keyword of a triggered ability that puts them without going on the stack (renown, backup).
    std::optional<QString> trigger;
    /// Permanents entering together: their lines do not apply yet (CR 614.12), except the card's own.
    QSet<const Server_Card *> entering;
    /// The caller puts a number fixed now, so a line the server could apply later blocks as well.
    bool amountFixed = false;
    /// A rule of the game puts them, not an effect (a Saga's lore counter each turn): "if an effect would put" lines
    /// (`EffectOnly$ True`, Doubling Season) leave them alone.
    bool byGameRule = false;
};

/// #4372: the card whose line keeps @p placement by hand: a counter line the server can't apply that is, or may be,
/// about it, or one it can apply whose filters can't be answered for it. Null when the counters may be put; how many
/// land is then replacedCounterCount() / replacedPlayerCounterCount(). The only check for a counter placement: a line
/// about other cards, players or counters never blocks.
const Server_Card *counterBlocker(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const CounterPlacement &placement);

/// eventGate() for counters: counterBlocker() with the reason for the player, recorded as a gap when @p game is given.
EventGateResult counterGate(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            const CounterPlacement &placement,
                            const QString &gapSource = {},
                            const QString &gapApi = {},
                            const QString &gapSite = QStringLiteral("resolve"));

/// COUNTER-REPLACE: how many counters of @p counterType really land when @p count are put on @p target (a permanent
/// @p targetController controls) by an effect the server automates, after every face-up battlefield line the layer
/// reads (rules::ReplacementSpec::CounterAmount: "that many plus one", "twice that many", "one fewer"). The controller
/// of the affected permanent orders the replacements, so the server tries every order. For counters that help
/// (+1/+1, loyalty, energy, experience) it takes the most, for counters that hurt (-1/-1, stun, poison) the fewest;
/// for any other kind it keeps the fixed order (plus one, doubling, minus one). @p count <= 0 comes back unchanged.
/// Manual counter changes never pass through here. REPLACE-QW-2: @p sourceController is the player putting the counters
/// (the resolving ability's controller; for a permanent entering with counters, or one of its own keywords, its
/// controller). `ValidSource$ You` lines apply only when that is the line's controller. @p entering: for counters a
/// permanent enters with, the permanents entering together (enteringWith): their lines do not apply yet (CR 614.12),
/// except @p target's own.
int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const Server_Card *target,
                         const Server_Player *targetController,
                         const QString &counterType,
                         int count,
                         const Server_Player *sourceController,
                         const QSet<const Server_Card *> &entering = {});
/// The same for a placement on a card that says more than who puts the counters.
int replacedCounterCount(const rules::CardScriptLibrary &library,
                         const QList<Server_Player *> &players,
                         const CounterPlacement &placement,
                         int count);

/// REPLACE-QW-2: the same for @p count counters called @p counterName (rules::playerCounterName) that
/// @p sourceController puts on player @p target: lines about their controller as a player (`ValidPlayer$ You`,
/// `ValidObject$ ...,You`) held by @p target.
int replacedPlayerCounterCount(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const Server_Player *target,
                               const QString &counterName,
                               int count,
                               const Server_Player *sourceController);

/// T8-543: what noncombat damage from a source with these keywords does to its victim. Infect deals damage to a
/// creature as -1/-1 counters and to a player as poison counters (CR 120.3a, 120.3d); Wither deals damage to a
/// creature as -1/-1 counters and leaves a player's damage alone (CR 120.3h). Anything else is ordinary damage.
struct KeywordDamage
{
    bool minusCounters = false; ///< a creature victim gets -1/-1 counters instead of marked damage
    bool poison = false;        ///< a player victim gets poison counters instead of losing life
    bool lifelink = false;      ///< the source's controller gains the damage dealt (CR 702.15)
    bool deathtouch = false;    ///< any damage it deals to a creature is lethal (CR 702.2)
    bool protection = false;    ///< any Protection from ...: damage to it from some sources is prevented (CR 702.16)
};
KeywordDamage keywordDamageOf(const QStringList &sourceKeywords);

/// T8-543: puts @p amount -1/-1 counters on @p card on @p controller's battlefield (the caller applies the counter
/// replacement lines first) and records the change as one undo step. Returns how many landed.
int putMinusOneCounters(GameEventStorage &ges,
                        Server_Player *controller,
                        Server_Card *card,
                        int amount,
                        QList<ResolveUndoStep> &undoSteps);

/// T8-543: gives @p player @p amount poison counters (the caller applies the player counter replacement lines
/// first) and records the change as one undo step. Returns how many landed.
int putPoisonCounters(GameEventStorage &ges, Server_Player *player, int amount, QList<ResolveUndoStep> &undoSteps);

/// MILL-REPLACE: how many cards @p miller really mills when milling @p count, after every face-up battlefield
/// line the layer reads (rules::ReplacementSpec::MillAmount: "mills twice that many", "plus four instead"). The
/// milling player orders the lines, so the server uses the order that mills the fewest. When a line the server
/// can't apply could apply, @p count is returned unchanged and @p unknownReplacer names the card.
int replacedMillCount(const rules::CardScriptLibrary &library,
                      const QList<Server_Player *> &players,
                      const Server_Player *miller,
                      int count,
                      const Server_Card **unknownReplacer = nullptr);

/// How many more cards @p player draws when a creature of theirs connives, copies they make of a spell, or cards
/// they look at when they scry, after the face-up battlefield lines of @p kind (rules::ReplacementSpec::eventBonus)
/// they control. @p eventBit is that event's ReplacementSpec::EventKind. When a line the server can't apply could
/// apply, @p unknownReplacer names the card and the result is 0: the caller refuses.
int replacedEventBonus(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       rules::ReplacementSpec::Kind kind,
                       const Server_Card **unknownReplacer);

/// How many times @p player's proliferate, or an explore by a creature @p player controls, happens: the product of the
/// `repeatTimes` of the face-up battlefield `RepeatEventLine`s @p player holds for @p eventBit (1 with none). A line of
/// that event the server can't apply, or any Effect's, names @p unknownReplacer and the result is 1: the caller
/// refuses.
int replacedEventTimes(const rules::CardScriptLibrary &library,
                       const QList<Server_Player *> &players,
                       const Server_Player *player,
                       int eventBit,
                       const Server_Card **unknownReplacer);

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_COUNTER_MILL_H
