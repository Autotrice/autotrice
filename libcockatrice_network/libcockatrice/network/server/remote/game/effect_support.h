#ifndef SERVER_EFFECT_SUPPORT_H
#define SERVER_EFFECT_SUPPORT_H

#include "effect_handler.h"
#include "server_card_effects.h"
#include "server_rules_support.h"
#include "server_trigger_offers.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <algorithm>
#include <functional>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <optional>

class Event_GameLogNotice;
class GameEventStorage;
class Server_AbstractPlayer;
struct AbilityTokenMark;
struct TokenCardRef;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;
struct EffectStatic;

namespace rules
{
class CardScriptLibrary;
struct ScriptAbility;
} // namespace rules

/**
 * What the resolver (server_card_effects.cpp) and effect handlers (effects/) share: snapshots and restores of a
 * card's state for undo, moving cards, ownership and replacement checks, the token planner and amount reading.
 * Moved here unchanged from the resolver so handler files don't need to edit it.
 */
namespace effectsupport
{

/// Count$ResolvedThisTurn as the resolve of @p ctx begins: the resolutions already counted on the source, plus this
/// one. Unset for an offer that isn't counted (granted, effect, Saga, Ward, ...).
std::optional<int> resolutionNumberOf(const EffectPlanContext &ctx);

/// CR 400.7 / 608.2b: whether a recorded object (a card and the zone-change count it had when recorded) is still the
/// same object, is gone or is a new object, or the server has no record to judge it by (Unknown).
enum class ObjectState
{
    Same,
    Gone,
    Unknown
};

/// The state of @p card compared with the zone-change count @p recordedZoneChanges it had when recorded. A negative
/// record is Unknown (nothing to compare with).
[[nodiscard]] ObjectState objectState(const Server_Card *card, int recordedZoneChanges);

/// The state of the source an offered trigger or activated ability came from, from its recorded source and
/// getOfferedSourceZoneChanges(). An offer with no recorded source zone count is Unknown.
[[nodiscard]] ObjectState offeredSourceState(const Server_Card *spell);

/// The state of the source of @p ctx's spell (same as offeredSourceState(ctx.spell)).
[[nodiscard]] inline ObjectState offeredSourceState(const EffectPlanContext &ctx)
{
    return offeredSourceState(ctx.spell);
}

/// CR 400.7, 607.2a: the zone-change count of the object that @p host was when it made the resolving @p spell: the
/// count recorded on its trigger or ability token, so a host that left and came back since is not that object. A spell
/// (its own source), or a token that recorded no count, gives the count @p host has now. @p host must not be null.
[[nodiscard]] int zoneChangesAsSource(const Server_Card *spell, const Server_Card *host);

/// Whether the permanent the resolving ability came from is still on the battlefield as the same object (CR 400.7).
/// `Duration$ UntilHostLeavesPlay` does nothing when it is not (CR 610.3c).
[[nodiscard]] bool sourceStaysOnBattlefield(const EffectPlanContext &ctx);

/// The source card of an offered trigger as the same object (or, for a battlefield source that left, the object it
/// became one zone change later). Null when the token has no recorded source, it ceased to exist, or it moved again
/// (CR 400.7: a new object, unknown). Never guessed from the event card.
[[nodiscard]] Server_Card *triggerSourceFor(const Server_Card *spell);

/// CR 113.7a / 608.2h: the card an offered trigger came from when it has left its battlefield or stack and is now in
/// another zone, so its last-known information is read from the card in that zone. Null when the source is not gone,
/// has ceased to exist (a token), or is a new object on a battlefield or the stack (CR 400.7).
[[nodiscard]] Server_Card *departedOfferedSource(const Server_Card *spell);

/// CR 113.7a: the card whose script the resolving ability's lines come from: the spell itself, the ability's source
/// permanent, that source where it went when it left, or the card the source's own leaves event became. Null when no
/// such object is left (a token that ceased to exist, a new object by CR 400.7): the ability on the stack still names
/// it.
[[nodiscard]] Server_Card *scriptSourceOf(const EffectPlanContext &ctx);

/// CR 603.7: fills in where the delayed trigger @p entry, made by the resolving ability, reads its line @p svar from.
/// With a script source (scriptSourceOf) the entry follows that object; without one it is detached and keeps the name
/// and face of the ability on the stack. False when the face that holds @p svar as @p svars does isn't found.
[[nodiscard]] bool bindDelayedTriggerSource(const EffectPlanContext &ctx,
                                            const QMap<QString, QString> &svars,
                                            const QString &svar,
                                            EffectStatic &entry);

/// CHOOSE-TYPE-SPELLS: lets `ChosenType` / `IsNotChosenType` read the type an earlier ChooseType link of this resolve
/// chose for an instant or sorcery. Without such a choice the facts are left alone, so the selector stays unanswerable.
inline void applySpellChosenType(rules::CardFacts &facts, const RememberedCards *remembered)
{
    if (remembered && remembered->spellChosenType) {
        facts.sourceChosenKnown = true;
        facts.sourceChosenType = *remembered->spellChosenType;
    }
    if (remembered && remembered->spellChosenColor) {
        facts.sourceChosenKnown = true;
        facts.sourceChosenColor = *remembered->spellChosenColor;
    }
    if (remembered && remembered->plannedChosenName) {
        facts.sourceChosenKnown = true;
        facts.sourceChosenName = *remembered->plannedChosenName;
    }
    // CHOOSE-EVEN-ODD: `cmcChosenEvenOdd` reads the parity choice a ChooseEvenOdd link made for this resolve.
    if (remembered && remembered->chosenEvenOdd) {
        facts.chosenEvenOdd = remembered->chosenEvenOdd;
    }
}

/// MEMORY-REFS: the `Remembered` reference set for Forge's `Remembered.sameName`, read as `sharesNameWith Remembered`:
/// the names of the cards this resolve remembered. Known only once the memory produced something; a face-down card
/// shares no name and is skipped.
void applyRememberedRef(rules::CardFacts &facts,
                        const rules::CardScriptLibrary &library,
                        const RememberedCards *remembered);

/// The name @p card has right now: the one an effect gives it, else the copied card's for a copy (CR 707.2), else that
/// of the face that is up for a transformed or modal double-faced permanent (CR 712.8), else its own. Empty for a
/// face-down card, which has no name (CR 708.2).
QString currentNameOf(const rules::CardScriptLibrary &library, const Server_Card *card);

/// Gives @p facts, a face-up permanent's, the name currentNameOf reads. factsOf leaves a copy's name unknown and keeps
/// the front face's name after a transform; a sweep comparing names needs the current one. Other zones are left alone.
void applyCurrentName(rules::CardFacts &facts, const rules::CardScriptLibrary &library, const Server_Card *card);

/// Why a sweep over @p valid stops when it can't judge @p card. One that compares names with the target says so in
/// plain words, without the script text.
QString sweepUnknownReason(const Server_Card *card, const QString &valid);

/// The current names (currentNameOf) of @p cards for a `sharesNameWith <ref>` test (Q2a: Forge's `sameName` is relative
/// to the base word the script writes, such as `TargetedCard.sameName`). A face-down card adds none. Known only when
/// every face-up card's name is.
rules::CardFacts::NameRef
nameRefOf(const rules::CardScriptLibrary &library, const QList<Server_Card *> &cards, bool known);

/// #2527: the players this resolve remembered (a RepeatEach pass frames its player as one), for `RememberedPlayerCtrl`
/// on a card @p controller controls. Left Unknown when nothing remembered a player.
void applyRememberedPlayers(rules::CardFacts &facts,
                            const RememberedCards *remembered,
                            const Server_Player *controller);

/// One replacement line a battlefield permanent holds, as liveReplacementLines hands it out.
struct ReplacementHolder
{
    const rules::CardFace *face = nullptr;
    const rules::ScriptAbility *line = nullptr; ///< points into face->replacements
    rules::ReplacementSpec spec;
    Server_Player *controller = nullptr; ///< the player whose battlefield holds the permanent
    const Server_Card *holder = nullptr;
};

/// Which permanents liveReplacementLines skips beyond the always-skipped face-down and phased-out ones.
struct ReplacementScanGuards
{
    bool skipOffered = false;  ///< skip trigger-offer pseudo-cards
    bool skipConceded = false; ///< skip a conceded player's battlefield
};

/// Every replacement line about @p events (any of its bits) held by a face-up, phased-in battlefield permanent of
/// @p players, in player then zone order. Effect-held and granted lines (serverrules::effectReplacementSources) are not
/// included: their per-line side data differs by event, so each caller reads them itself.
QList<ReplacementHolder> liveReplacementLines(const QList<Server_Player *> &players,
                                              const rules::CardScriptLibrary &library,
                                              int events,
                                              ReplacementScanGuards guards = {});

/// True when a battlefield bare `Event$ Untap | Layer$ CantHappen` line holds @p card tapped against an untap effect.
bool untapEffectBlocked(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const Server_Card *card,
                        const Server_Player *cardController);

/// True when a battlefield `Event$ TurnFaceUp | Layer$ CantHappen` line (Karlov Watchdog, Unable to Scream) keeps
/// @p card from being turned face up by @p cardController.
bool turnFaceUpBlocked(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       const Server_AbstractPlayer *cardController);

/// Why turning @p card face up by @p controller is refused right now: a `Layer$ CantHappen` line keeps it down, or
/// the counters its turn-face-up line would put on it can't be read. Empty when the turn-up can be automated.
QString turnFaceUpRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          Server_Player *controller);

/// The counters a `Event$ TurnFaceUp | ValidCard$ Card.Self` line puts on @p card as it is turned face up, read
/// against the board (a computed amount and the counter doublers). std::nullopt when such a line's amount can't be
/// read; an empty list when the face has none.
std::optional<QList<std::pair<QString, int>>> turnFaceUpCounters(Server_Game *game,
                                                                 const rules::CardScriptLibrary &library,
                                                                 Server_Card *card,
                                                                 Server_Player *controller);

/// Puts @p counters on @p card (once per type) and returns those that were put: a counter line the server can't apply
/// leaves its kind to the players, with a notice. undoTurnFaceUpCounters takes the returned ones off again.
QList<std::pair<QString, int>> applyTurnFaceUpCounters(GameEventStorage &ges,
                                                       Server_Player *controller,
                                                       Server_CardZone *table,
                                                       Server_Card *card,
                                                       const QList<std::pair<QString, int>> &counters);
void undoTurnFaceUpCounters(GameEventStorage &ges,
                            int playerId,
                            Server_CardZone *table,
                            Server_Card *card,
                            const QList<std::pair<QString, int>> &counters);

/// Whether everyone can see @p card where it is. A question that names a card that isn't public sets
/// PromptSpec::hidesAmounts, so only the player who answers it reads the name.
bool isPublicCard(const Server_Card *card);

/// Shows @p owner's @p hand (only @p cardIds when not empty) to the table, or privately to @p lookerId.
void showHand(Server_AbstractPlayer *owner,
              Server_CardZone *hand,
              const QList<int> &cardIds,
              bool toAll,
              int lookerId,
              GameEventStorage &ges);

/// Most tokens one resolve may create; a typo'd amount must not flood the table.
constexpr int MAX_TOKENS_PER_RESOLVE = 100;

/// What a Token link would create. @p total counts the tokens of the whole resolve so far (input and output), so
/// the cap holds across links.
struct TokenPlan
{
    QList<QPair<QString, int>> tokens; ///< token script names and how many of each
    bool tapped = false;               ///< they enter tapped
    rules::PlayerSpec owner{rules::PlayerSpec::Kind::You, QStringLiteral("You"), -1}; ///< `TokenOwner$` player spec
    rules::TokenEffect::Attacking attacking = rules::TokenEffect::Attacking::None;    ///< TokenAttacking$
    int attackPlayerId = -1;
    bool blockingTriggeredAttacker = false; ///< TokenBlocking$ TriggeredAttacker
    bool attackPlaneswalkers = false;
    rules::TokenEffect::EndStep atEot = rules::TokenEffect::EndStep::None; ///< AtEOT$
    rules::TokenEffect::EndStepCondition atEotCondition =
        rules::TokenEffect::EndStepCondition::None; ///< AtEOTCondition$
    bool rememberTokens = false;                    ///< RememberTokens$ True
    bool chosenType = false;                        ///< TokenTypes$ ChosenType: the source's chosen creature type
    bool chosenColor = false;                       ///< TokenColors$ ChosenColor: the source's chosen colour
    bool rememberSource = false;        ///< RememberSource$: each token remembers the resolving source permanent
    bool addTriggersFromExiled = false; ///< AddTriggersFrom$ ExiledCards
    bool rememberExiled = false;        ///< TokenRemembered$ ExiledCards
    QString pt; ///< EXPR-COUNT-2: `TokenPower$`/`TokenToughness$` as "P/T"; empty keeps the token script's own
    /// TOKEN-COUNTERS: `WithCountersType$` / `WithCountersAmount$`: counters each new token enters with.
    QString counterType;
    int counterAmount = 0;
    QStringList pumpKeywords;        ///< W11-TOKEN-PUMP: `PumpKeywords$` each new token gains
    bool pumpUntilEndOfTurn = false; ///< `PumpDuration$ EOT`; otherwise the tokens keep them
    int total = 0;
};

/// Reads a Token link. Returns the reason the server can't create these tokens, or an empty string. With @p ctx a
/// computed `TokenAmount$` (SVar or `Count$...`) is worked out through amountOf; without it only integers are read.
QString planTokens(const rules::CardScriptLibrary &library,
                   const rules::ScriptAbility &link,
                   TokenPlan &plan,
                   const EffectPlanContext *ctx = nullptr,
                   bool countersHandled = false);

/// What one token of @p script will be once it is on the battlefield, for counts later in the same resolve.
rules::CardFacts
plannedTokenFacts(const rules::CardScriptLibrary &library,
                  const QString &script,
                  bool youControl,
                  bool tapped,
                  const QString &pt = {},           ///< EXPR-COUNT-2: a TokenPower$/TokenToughness$ "P/T" override
                  const QString &chosenType = {},   ///< `TokenTypes$ ChosenType`: the creature type the token gets
                  const QString &chosenColor = {}); ///< `TokenColors$ ChosenColor`: the colour letter it gets

/// The cards the spell @p spell (on the stack) targets, from its arrows (`TargetedByTarget$`); each carries
/// offBattlefield when it is not on the battlefield. Unset when @p spell is not on the stack.
std::optional<QList<rules::CardFacts>>
spellTargetFacts(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Player *caster);

/// Reads the integer parameter @p key of @p link (@p fallback when absent). Returns false, with *out set to 0,
/// when it is not a plain integer. The one place a handler or the resolver reads an amount, so later slices can
/// resolve X and SVar amounts here through @p ctx.
bool amountOf(const rules::ScriptAbility &link,
              const QString &key,
              const EffectPlanContext &ctx,
              int *out,
              const QString &fallback = {});

/// Evaluates an amount string (plain integer, SVar name such as "X", or Count$ expression) against @p ctx.
bool evalAmount(const QString &text,
                const EffectPlanContext &ctx,
                int *out,
                const Server_Player *readableHand = nullptr);

/// An amount read from an ability parameter. @c computed is true when it came from an SVar or `Count$...` rather
/// than a plain integer, so a caller can treat 0 differently ("worked out to nothing" versus "written as 0").
struct Amount
{
    int value = 0;
    bool computed = false;
};

/// Reads @p key of @p link (@p fallback when absent): a plain integer, or an X / SVar / `Count$...` amount worked out
/// through @p ctx. Empty when it can't be worked out; unknown is never a silent 0. The one reader a handler uses
/// instead of `link.param(...).toInt()`.
inline std::optional<Amount> readAmount(const rules::ScriptAbility &link,
                                        const QString &key,
                                        const EffectPlanContext &ctx,
                                        const QString &fallback = {})
{
    bool plain = false;
    Amount amount;
    amount.value = link.param(key, fallback).trimmed().toInt(&plain);
    if (plain) {
        return amount;
    }
    amount.value = 0;
    if (!amountOf(link, key, ctx, &amount.value, fallback)) {
        return std::nullopt;
    }
    amount.computed = true;
    return amount;
}

/// #4493: how many times, how much or how many of something @p link does. The one rule for an amount of zero: a known
/// amount below 1 is 0 (CR 107.1b), and an effect told to do something 0 times resolves and does nothing (CR 609.3), so
/// an arm that gets 0 returns with no step and no refusal, having recorded a known 0 where the link remembers its
/// amount. Empty only when the amount can't be worked out: that stays refused, with the arm's own reason. Refusing
/// both in one condition mixes the two up; zero_amount_guard_test fails for it.
inline std::optional<int> readCount(const rules::ScriptAbility &link,
                                    const QString &key,
                                    const EffectPlanContext &ctx,
                                    const QString &fallback = {})
{
    int value = 0;
    if (!amountOf(link, key, ctx, &value, fallback)) {
        return std::nullopt;
    }
    return qMax(0, value);
}

/// WITH-TOTAL-CMC: reads `WithTotalCMC$` of @p link. *present says whether the key is there; returns false when it
/// is there but can't be worked out (the caller refuses and the effect stays manual).
inline bool totalCmcLimit(const rules::ScriptAbility &link, const EffectPlanContext &ctx, bool *present, int *limit)
{
    *present = link.has(QStringLiteral("WithTotalCMC"));
    *limit = 0;
    if (!*present) {
        return true;
    }
    return evalAmount(link.param(QStringLiteral("WithTotalCMC")), ctx, limit) && *limit >= 0;
}

/// The mana value a picked card counts for in a `WithTotalCMC$` bound: X in a cost is 0 off the stack, and a
/// double-faced card off the stack counts its front face. False when it can't be told (no script): the caller refuses.
bool pickManaValue(const EffectPlanContext &ctx, const Server_Card *card, int &value);

/// Bounds the answer of the PickCards @p prompt to a summed mana value of @p limit: each option weighs the mana value
/// of the matching card in @p cards (same order as the options), and the server refuses an answer over the bound.
/// False (prompt untouched) when some card's mana value is unknown: the caller refuses so the effect stays manual.
bool budgetPromptByManaValue(PromptSpec &prompt,
                             int limit,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards);

/// `Count$Devotion.Chosen` (Amount$ an SVar of that form): the amount depends on a colour a ChooseColor link ahead of
/// this one stores only when the chain runs, so it can't be worked out at plan time. Returns a function that gives the
/// amount for one colour letter (WUBRG) from the board as it is now; empty when @p text is no such amount.
std::function<std::optional<int>(const QString &)> chosenColorAmount(const QString &text, const EffectPlanContext &ctx);

/// VALID-TAIL: gives @p selector the value of SVar X when it has a `cmcLEX` style test. Returns the reason X can't be
/// worked out (empty when it can, or when the selector has no X test). @p readableHand is a player whose hand the
/// link itself reads (a Discard picks from it): its cards are listed for the count even without a reveal.
QString bindSelectorX(rules::ValidSelector &selector,
                      const QString &valid,
                      const EffectPlanContext &ctx,
                      const Server_Player *readableHand = nullptr);

/// ALTER-REPEAT (effects/repeat_expand.cpp): runs @p pass on a `Repeat` link's RepeatSubAbility$ head once per pass,
/// MaxRepeat$ (worked out through @p ctx and the live @p players) times in a row. Sets @p halted and @p refusal when
/// the count can't be read or is too big to plan.
void repeatPasses(const rules::ScriptAbility &link,
                  EffectPlanContext ctx,
                  const QList<Server_Player *> &players,
                  bool *halted,
                  QString *refusal,
                  const std::function<void(const rules::ScriptAbility &pass)> &pass,
                  bool *lazy = nullptr);

/// RP1: a Repeat with a stop param (RepeatCheckSVar$, RepeatDefined$, RepeatPresent$). repeatPasses plans its first
/// pass and the resolver keeps the link as a marker; at the marker repeatVerdict measures the planned state.
bool hasRepeatStop(const rules::ScriptAbility &link);

/// The most passes an optional Repeat runs, one more than a Commander library has cards. The passes made stay.
constexpr int kMaxOptionalPasses = 100;
/// The most links a RepeatEach expansion may splice. Large enough for a board-wide loop (Ezuri's Predation is
/// three links per opposing creature), while still bounding a runaway script.
constexpr int kMaxRepeatLinks = 1024;

enum class RepeatVerdict
{
    Stop,
    Again,
    Refuse, ///< @p why is the gap key
};

/// RP1: whether the marker's loop plans another pass, after @p passes passes, with @p ctx reading the planned state.
/// t8-988: @p live says the pass has run and nothing is planned ahead of the marker (a resumed segment opens on it), so
/// a set is counted in the zones its cards really are in, not the ones the pass is planned to leave them in.
RepeatVerdict
repeatVerdict(const rules::ScriptAbility &marker, EffectPlanContext ctx, int passes, QString *why, bool live = false);

/// REPEAT-REMEMBERED (effects/repeat_expand.cpp): why a RepeatEach at @p marker in @p links can't iterate over @p
/// cards, the cards the planner has remembered so far; empty when it can. Only the producers the planner tracks
/// (Destroy and DestroyAll `RememberDestroyed`, Discard `RememberDiscarded`, Sacrifice `RememberSacrificed`) may come
/// earlier; any other link that remembers or forgets would make the list wrong, and one with no producer reads another
/// resolve. A card that left the battlefield after a Destroy/Sacrifice has no controller to read. The result is a gap
/// key.
QString
rememberedRepeatBlocker(const QList<rules::ScriptAbility> &links, int marker, const QList<Server_Card *> &cards);

/// `RepeatCards$ Card.IsImprinted` (effects/repeat_expand.cpp): why a RepeatEach at @p marker in @p links can't loop
/// over @p cards, the cards this resolve imprinted; empty when it can. Only a `DigUntil | ImprintFound` may produce
/// them (rules::imprintedPoolSplicable), and each card must be in a zone with an owner (the resolver pauses first, so
/// they are where they landed). The result is a gap key.
QString imprintedRepeatBlocker(const QList<rules::ScriptAbility> &links,
                               int marker,
                               const QList<Server_Card *> &cards,
                               bool typesLoop = false);

/// RepeatEach `StartingWith$` (effects/repeat_expand.cpp): @p each in turn order (seat order, honouring a reversed
/// turn order), starting with @p caster, or with the player after them when @p afterCaster (`Opponent`).
QList<Server_Player *> inTurnOrderFrom(const Server_Game *game,
                                       const QList<Server_Player *> &each,
                                       const Server_Player *caster,
                                       bool afterCaster);

/// Finds the owner of @p permanent on @p battlefield and checks that it can go to one of the owner's
/// zones. Returns the reason it can't, or an empty string.
QString findOwner(Server_Game *game, const Server_Card *permanent, Server_Player *battlefield, Server_Player *&owner);
/// Moves permanents of @p owner from @p holder's battlefield straight to @p owner's zone @p destination. They must not
/// pass through their owner's battlefield: their leaves and dies triggers belong to @p holder, who last controlled them
/// (CR 603.10a). The owner makes the move, so what only they may see is sent to them. Returns the move's answer.
Response::ResponseCode leaveBattlefield(GameEventStorage &ges,
                                        Server_Player *holder,
                                        Server_Player *owner,
                                        const QList<Server_Card *> &cards,
                                        const QString &destination,
                                        int x);

/// The owner of @p card (the "Owner: name" annotation of a card that changed hands), else @p battlefield; null when the
/// annotation names nobody in the game. Unlike findOwner it refuses nothing: "your" in a duration reads it.
Server_Player *cardOwner(Server_Game *game, const Server_Card *card, Server_Player *battlefield);

/// Moves @p cards from @p from to @p to (position @p x) through the ordinary move primitive. A non-empty
/// @p activeFace is the face the cards enter the battlefield (or stack) showing; it is ignored for other zones.
/// Returns the move's answer. One missing card stops the whole list (RespNameNotFound), so check it for a list whose
/// cards something else may have moved.
Response::ResponseCode moveCards(GameEventStorage &ges,
                                 Server_Player *mover,
                                 Server_CardZone *from,
                                 const QList<Server_Card *> &cards,
                                 Server_CardZone *to,
                                 int x,
                                 const QString &activeFace = QString());

/// The card with @p id in @p zone, searched by id (a library addresses its cards by position, not id). Null when
/// @p zone is null, @p id is negative or no card has it.
[[nodiscard]] Server_Card *cardInZone(const Server_CardZone *zone, int id);

/// The key of a prompt option that stands for @p card: "p<player>c<card id>", with the player whose zone holds it. Card
/// ids are only unique per player, so a prompt that can list several players' cards must not key them by id alone.
[[nodiscard]] QString cardOptionKey(const Server_Card *card);

/// The card a @ref cardOptionKey names in its player's @p zoneName zone; null when it is no such key or the card has
/// left that zone.
[[nodiscard]] Server_Card *cardOfOptionKey(Server_Game *game, const QString &key, const QString &zoneName);

/// CHANGEZONE-V3: where a card put in a library at @p destinationX (0 top, -1 bottom, n from the top) sits now, in a
/// library of @p size cards (the position clamps to the last card when the library was short).
inline int libraryIndexOf(int destinationX, int size)
{
    return destinationX == -1 ? size - 1 : qMin(qMax(0, destinationX), size - 1);
}

/// The card's state before a resolve moves it, for undo.
ResolveSnapshotCard snapshotCard(const Server_Card *card,
                                 int controllerId,
                                 int ownerId,
                                 const QString &destinationZone = {},
                                 int destinationX = 0);

/// Puts the state in @p snap back on @p card, which undo has just returned to @p zoneName of @p owner.
void restoreCardState(Server_Player *owner,
                      const QString &zoneName,
                      Server_Card *card,
                      const ResolveSnapshotCard &snap,
                      GameEventStorage &ges);

/// The shared last act of the undo of a move: @p card has just moved back into @p origin, where it had id @p fromId
/// before the move. A move can give the card a new id (a face-down move between zones, or a move to another
/// player's zone), and then the undo can too; restoring @p fromId keeps earlier undo entries, redo and clients
/// pointing at the card. Marks the game for a final resync when the id changed.
void restoreMovedCardId(Server_Game *game, Server_Card *card, const Server_CardZone *origin, int fromId);

/// Makes a token again from its snapshot (undo of a token that left). Returns it, or nullptr.
Server_Card *
recreateToken(Server_Player *owner, const QString &zoneName, const ResolveSnapshotCard &snap, GameEventStorage &ges);

/// IMPRINT-TOKENS: `ImprintTokens$ True` on a Token or CopyPermanent link. The @p tokens a CreateTokens step made
/// join @p source's imprinted set, as Forge's TokenEffectBase does (`host.addImprintedCard`): a set is never cleared
/// here, only by the script's own `Cleanup | ClearImprinted$`. Only a source on the battlefield holds them. Writes the
/// undo keys the CreateTokens undo reads into @p undoStep, so undoing the step takes the tokens off again and puts the
/// earlier set back. Does nothing when no token is added.
void imprintMadeTokens(Server_Card *source, const QList<Server_Card *> &tokens, ResolveUndoStep &undoStep);

/// Forge's name for one of our zones, for matching `Origin$` / `Destination$`; empty when there is none.
QString forgeZone(const QString &zone);

/// One piece of damage, as the lines about damage see it. What isn't known stays empty and no line is ruled out by it.
struct DamageParties
{
    const Server_Card *source = nullptr;   ///< null when the server doesn't have the card
    int sourceControllerId = -1;           ///< whoever controls @ref source
    const Server_Player *victim = nullptr; ///< the damaged player, or the controller of @ref victimCard
    const Server_Card *victimCard = nullptr;
    bool combat = false;
};

/// #4372: what an event is about when it isn't a card, for the lines that name a player, a step or damage.
struct EventSubject
{
    static EventSubject ofDamage(const QList<DamageParties> &hits)
    {
        EventSubject subject;
        subject.damage = hits;
        return subject;
    }

    const Server_Player *player = nullptr; ///< who gains or loses the life, begins the turn, ...; null when not known
    QList<int> phases;                     ///< the steps that would begin; empty when not known
    /// A damage event: every hit of it. Empty when the caller doesn't know them yet: then every damage line counts that
    /// isn't only about its own card.
    QList<DamageParties> damage;
    /// The caller applies "prevent that damage and remove a counter" lines (damagecounters::decide), so they don't
    /// block.
    bool appliesCounterRemoval = false;
};

/// Whether the damage line @p spec, on @p holder (controlled by @p controller, in @p holderZone; Forge's name, empty
/// for a line an Effect holds) certainly leaves @p hit alone.
bool damageLineRuledOut(const rules::CardScriptLibrary &library,
                        const rules::ReplacementSpec &spec,
                        const Server_Player *controller,
                        const Server_Card *holder,
                        const QString &holderZone,
                        const DamageParties &hit);

/// A face-up permanent with a replacement effect the server can't apply, for any of the event kinds
/// in @p events (rules::ReplacementSpec::EventKind bits). A line counts unless its filters certainly rule out
/// @p affected or @p subject (rules::LineFilters). Moved lines count only when @p origin and
/// @p destination (Forge zone names, empty = any) match their Origin$ / Destination$. Inert lines never block.
/// A permanent's supported `Prevent$ True` line (DamagePrevention) blocks too unless @p appliesPrevention: callers that
/// pass it run the damage through effectPreventsDamage.
const Server_Card *blockingReplacer(const rules::CardScriptLibrary &library,
                                    const QList<Server_Player *> &players,
                                    int events,
                                    const Server_Card *affected = nullptr,
                                    const QString &origin = {},
                                    const QString &destination = {},
                                    bool appliesPrevention = false,
                                    bool appliesDamageAmount = false,
                                    const Server_Card *cause = nullptr,
                                    const EventSubject &subject = {});

/// Whether @p spell, being countered by @p cause (the counterspell; null when unknown), can't be countered now: a
/// `SelfCantBeCountered` line on the spell itself, a `GrantedCantBeCountered` line on a face-up permanent, or one an
/// Effect holds. Every condition and `ValidCause$` is judged here, as the counter resolves (CR 101.2). Yes when a
/// line covers it, No when none does, Unknown when a line might but a part can't be read (the caller refuses).
rules::Match counterShieldMatch(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QList<Server_Player *> &players,
                                const Server_Card *spell,
                                const Server_Card *cause);

/// S1-I: outcome of checking whether an automated event can proceed against face-up permanents
/// and active Effects carrying replacement lines. Counters have their own: counterGate().
struct EventGateResult
{
    const Server_Card *blockedBy = nullptr;
    QString reason;
    [[nodiscard]] bool allowed() const
    {
        return blockedBy == nullptr;
    }
};

/// REPL-STUN: the refusal for an automated RemoveCounter / RemoveCounterAll / MoveCounter / AddOrRemoveCounter link
/// that could take a stun counter off a permanent while a face-up `StunRemovalPrevention` line is live (the server
/// enforces those lines only at the untap step). Empty when the link's counter kind is certainly not stun or nothing
/// blocks.
QString stunRemovalRefusal(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const QList<Server_Player *> &players,
                           const rules::ScriptAbility &link,
                           const QString &gapSource = {});

/// S1-I: shared replacement gate for automated events. Consults blockingReplacer() for @p events and,
/// when blocked, produces a clear refusal reason and records the gap via gaplog::noteResolveGap() when @p game
/// is non-null (unless gaplog::QuietProbe::active()).
EventGateResult eventGate(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &players,
                          int events,
                          const Server_Card *affected = nullptr,
                          const QString &origin = {},
                          const QString &destination = {},
                          bool appliesPrevention = false,
                          bool appliesDamageAmount = false,
                          const QString &gapSource = {},
                          const QString &gapApi = {},
                          const QString &gapSite = QStringLiteral("resolve"),
                          const Server_Card *cause = nullptr,
                          const EventSubject &subject = {});

/// B3: the refusal for the link being planned when a face-up replacement the server can't apply changes @p event
/// (a rules::ReplacementSpec::EventKind). Records the gap as eventGate does, under @p api. Empty when nothing blocks.
inline QString replacementRefusal(const EffectPlanContext &ctx,
                                  int event,
                                  const QString &api = {},
                                  const EventSubject &subject = {},
                                  const QString &site = QStringLiteral("resolve"))
{
    if (!ctx.library) {
        return {};
    }
    const EventGateResult gate = eventGate(ctx.game, *ctx.library, ctx.players, event, nullptr, {}, {}, false, false,
                                           effecthandlers::nameOf(ctx.spell), api, site, nullptr, subject);
    return gate.allowed() ? QString() : gate.reason;
}

/// B3, for a caller with no EffectPlanContext (combat, mana): the refusal when a replacement the server can't apply
/// changes @p event for @p player (null = not known). The sentence reads "<card> changes @p what; @p closing", e.g.
/// what "how counters are put", closing "send the damage by hand". Records no gap: the caller does. Empty when nothing
/// blocks.
inline QString replacementRefusal(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  int event,
                                  const Server_Player *player,
                                  const QString &what,
                                  const QString &closing)
{
    const Server_Card *replacer =
        blockingReplacer(library, players, event, nullptr, {}, {}, false, false, nullptr, {player, {}});
    return replacer ? QStringLiteral("%1 changes %2; %3").arg(effecthandlers::nameOf(replacer), what, closing)
                    : QString();
}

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

/// S2a1: the links a Moved replacement's body runs after it sends the card elsewhere (its `SubAbility$` chain).
struct MoveFollowUp
{
    const rules::CardFace *face = nullptr; ///< the replacing face, whose SVars name the links
    QString svar;                          ///< the first link after the move (an SVar of @c face)
    const Server_Card *source = nullptr;   ///< the permanent or effect card holding the line
    const Server_Card *moved = nullptr;    ///< the card that moved; the links read it as `Remembered`
    /// T8-003: counters the body puts on the card where it lands (`WithCountersType$` on its ChangeZone), run before
    /// the links. Empty when the body puts none.
    QString counterType;
    int counterAmount = 0;
};

/// F2-5: one result of a move that several replacement lines can change in different ways.
struct MoveChoice
{
    const Server_Card *redirector =
        nullptr;             ///< the permanent whose line gives this result (the card itself for madness)
    QString zone;            ///< the owner's zone (`ZoneNames`) the card goes to
    int libraryPosition = 0; ///< for the library: 0 top, -1 bottom
    bool shuffle = false;    ///< for the library: the card is shuffled in (no fixed position)
    bool madness = false;    ///< exiled by madness: its owner may cast it for the madness cost
    QString label;           ///< what the player sees ("Exile it")
    bool reveal = false;     ///< the card is revealed as it is redirected
    MoveFollowUp followUp;   ///< the links that run after the move (empty otherwise)
    /// An Effect-held line: the EffectStatic it came from (-1 for a permanent's line), whether it is once-only
    /// (`RetiresEffect`: the Effect is used up by the move) and whether it tags the card as exiled with the Effect's
    /// source (`ExiledWithEffectSource$ True`).
    int effectId = -1;
    bool retiresEffect = false;
    bool exiledWithEffect = false;
    /// Controller of the replacement line (EffectStatic::controllerId for an Effect's line).
    int controllerId = -1;
};

/// Why a card moves from a hand to the graveyard: `Discard$ True | EffectOnly$ True` lines (Library of Leng) apply to
/// a discard an effect causes, not to a cost. A caller that does not say stays manual for such a line (it refuses).
enum class DiscardCause
{
    Unknown,
    Effect,    ///< an effect makes the player discard
    Countered, ///< a spell leaves the stack countered or fizzled (not because it finished resolving)
};

/// What the replacement layer says about one automated move of @p affected.
struct MoveVerdict
{
    /// A replacer the server can't apply (or can't decide: two redirects, a selector it can't answer): the move
    /// is refused and left to the player. Null when the move may go ahead.
    const Server_Card *blocker = nullptr;
    /// The permanent whose graveyard redirect applies, with the owner's zone (`ZoneNames`) the card goes to
    /// instead and, for the library, where (0 top, -1 bottom). Null when the move is not redirected.
    const Server_Card *redirector = nullptr;
    QString zone;
    int libraryPosition = 0;
    /// The redirect shuffles the card into its owner's library (Shuffle$ True); the caller shuffles after the move.
    bool shuffle = false;
    /// The redirect is the card's madness (CR 702.35a).
    bool madness = false;
    /// The redirect reveals the card (Nephalia Academy shape).
    bool reveal = false;
    /// F2-5: two or more different results (CR 616.1: the affected player picks). Then `blocker` is also set, so a
    /// caller that can't ask refuses as before; a planner that can ask calls askMoveChoice().
    QList<MoveChoice> choices;
    /// S2a1: the links to run after the move (only when the applied redirect's body has a follow-up). A caller that
    /// cannot run them gets a `blocker` instead.
    MoveFollowUp followUp;
    /// The applied line is an Effect's: see MoveChoice::effectId / retiresEffect / exiledWithEffect.
    int effectId = -1;
    bool retiresEffect = false;
    bool exiledWithEffect = false;
};

/// S2a1: plans the follow-up links of a Moved replacement body. Returns the refusal, or an empty string with the
/// effects appended to the caller's list. A caller with no way to run them passes no planner, and such a line refuses.
using MoveFollowUpPlanner = std::function<QString(const MoveFollowUp &)>;

/// S2a1: plans a settled verdict's follow-up (if any) with @p planFollowUp and sets the blocker when it fails.
/// A caller that asked with askMoveChoice() calls this afterwards; moveVerdict() does it for a single result.
QString planMoveFollowUp(MoveVerdict &verdict, const MoveFollowUpPlanner &planFollowUp);

/// F2-5: asks the player who orders the replacements (@p chooser: the controller of a permanent, the owner of a card
/// elsewhere) which result @p verdict takes and settles it (no blocker, no choices left). @p hidden: the card is in a
/// hand or library, so only the chooser gets the question and nobody else sees the card's name. Returns false when the
/// question is not answered yet (the planner then stops, as for any `ask`); @p verdict is then unchanged.
bool askMoveChoice(MoveVerdict &verdict,
                   const Server_Card *card,
                   int chooserId,
                   bool hidden,
                   const std::function<bool(const PromptSpec &, QStringList &)> &ask,
                   int searchSearcherId = -1);

/// True when @p card on @p controller's battlefield was granted "if this would leave the battlefield, exile it
/// instead" (EndOfTurnBuff::exileIfLeaves).
bool exiledIfLeaves(const Server_Card *card, const Server_Player *controller);

/// The verdict for an automated move of @p affected from @p origin to @p destination (Forge zone names), judged
/// as seen from the live board per call. Apart from exiledIfLeaves() and unearthed permanents, a move a Moved
/// replacement sends elsewhere is redirected (self "would die" / "would leave" and global lines); one applicable
/// redirect applies, conditional, optional and two-replacer cases refuse through `blocker`. Manual moves never call
/// this. @p cycled: the move is a card discarded by a cycling ability (a `Cycling$ False` line skips it).
MoveVerdict moveVerdict(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &players,
                        const Server_Card *affected,
                        const Server_Player *affectedController,
                        const Server_Player *affectedOwner,
                        const QString &origin,
                        const QString &destination,
                        DiscardCause cause = DiscardCause::Unknown,
                        bool cycled = false,
                        const MoveFollowUpPlanner &planFollowUp = {},
                        int causeControllerId = -1,
                        bool foundSearching = false);

/// #4353: the CantExile / CantSacrifice refusal for an automated move of @p card to @p destination (a Forge zone
/// name): a sacrifice (@p sacrifice) or a move that would end in exile. Effect moves pass @p forCost false; a move
/// paid as a cost stays exempt. @p causePlayer is the player whose spell or ability causes it (null when unknown);
/// @p causeTriggered is true when a triggered ability causes it. Empty when the move is allowed.
QString moveProhibitedRefusal(const Server_Card *card,
                              bool sacrifice,
                              const QString &destination,
                              Server_Player *causePlayer,
                              bool causeTriggered,
                              bool forCost = false);

/// #4353: what an automated move needs beyond the card and zones.
struct AutomatedMoveOptions
{
    DiscardCause cause = DiscardCause::Unknown;
    bool cycled = false;
    MoveFollowUpPlanner planFollowUp;
    int causeControllerId = -1;
    bool foundSearching = false;

    /// The move is paid as a cost: effect-only CantExile / CantSacrifice statics (ForCost$ False) do not stop it.
    bool forCost = false;
    /// The move is a sacrifice, so CantSacrifice applies.
    bool sacrifice = false;
    /// Overrides for the cause when it is not the effect resolving now (delayed duties, direct callers).
    Server_Player *causePlayer = nullptr;
    bool causeTriggered = false;
    bool causeTriggeredKnown = false;

    /// Asking the affected player which replacement applies (askMoveChoice). An empty ask or chooserId < 0 means the
    /// caller cannot ask: the choice blocker is kept and the move is refused.
    std::function<bool(const PromptSpec &, QStringList &)> ask;
    int chooserId = -1;
    bool hidden = false;
    int searchSearcherId = -1;
    /// Optional gate: when it returns false the choices are not asked and the choice blocker is kept.
    std::function<bool(const MoveVerdict &)> mayAskChoice;
};

/// #4353: the result of the shared automated move step.
struct AutomatedMoveResult
{
    MoveVerdict verdict;
    /// Non-empty when the move is refused; names the prohibition or replacer and ends "; resolve it by hand".
    QString refusal;
    /// The replacement choice question is waiting for an answer (ask returned false); verdict is unchanged.
    bool pending = false;
    /// Refused by a CantExile / CantSacrifice static (batch callers may skip such a card).
    bool prohibited = false;
    /// The verdict had two or more replacement choices before the step settled them.
    bool hadChoices = false;
};

/// #4353: the one step every automated move goes through. Calls moveVerdict(), then checks CantExile / CantSacrifice
/// for the cause (except for a cost), asks the affected player to order replacements when the caller can ask (choices
/// that all send the card to the same zone with no conflicting consequence are settled without asking), and plans the
/// settled verdict's follow-up. A caller that cannot ask keeps the blocker and refuses.
AutomatedMoveResult automatedMove(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const Server_Card *affected,
                                  const Server_Player *affectedController,
                                  const Server_Player *affectedOwner,
                                  const QString &origin,
                                  const QString &destination,
                                  const AutomatedMoveOptions &options = {});

/// R5: the verdict sends the card to exile instead (a replacement the server applied, nothing blocking).
bool exileRedirect(const MoveVerdict &verdict);

/// #4353: the verdict is @p card's own self-replacement to exile (unearthed or exiledIfLeaves) with no extra
/// follow-up, shuffle or madness flag.
bool selfExileRedirect(const MoveVerdict &verdict, const Server_Card *card, const Server_Player *controller);

/// R5: the verdict is @p card's own madness exile (CR 702.35a): the card redirects itself to exile. @p
/// requireMadnessFlag also asks that the redirect is flagged as madness (a cycled card's discard is read without it).
bool madnessExile(const MoveVerdict &verdict, const Server_Card *card, bool requireMadnessFlag = true);

/// R4: what judging a cost's move of one card found.
struct CostMoveJudgement
{
    /// findOwner's reason the card can't be moved by the server; empty when it can.
    QString ownerProblem;
    /// The replacer that leaves this cost to the player: a blocker, or a redirect the caller does not apply. Null when
    /// the move may go ahead.
    const Server_Card *culprit = nullptr;
    MoveVerdict verdict;
};

/// R4: paying a cost moves @p card from @p origin to @p destination. Finds its owner (@p lookUpOwner; else @p payer is
/// the owner) and judges the move. @p allowExile: a redirect to exile is applied (COST-LEAVE-EXILE, CR 118.11) and
/// is no culprit; every other redirect and any blocker is. The caller words its own refusal.
CostMoveJudgement costMoveRefusal(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *card,
                                  Server_Player *payer,
                                  const QString &origin,
                                  const QString &destination,
                                  bool allowExile = false,
                                  bool lookUpOwner = true);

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

/// REPL-UNTAP: the tapped permanents (player id, card id) of @p activePlayerId that a face-up permanent's supported
/// `Event$ Untap | Layer$ CantHappen` line (rules::ReplacementSpec::UntapPrevention) keeps from untapping in that
/// player's untap step. Empty with card effects off.
QList<std::pair<int, int>>
untapRestrictedCards(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId);

/// REPL-UNTAP-COUNTER: a tapped permanent of the active player that a supported
/// `Event$ Untap | ReplaceWith$ <DB$ RemoveCounter | Defined$ ReplacedCard>` line (printed or granted;
/// rules::ReplacementSpec::UntapCounterRemoval) takes counters off in the untap step instead of untapping it.
struct UntapCounterTake
{
    int cardId = -1;
    QString counterType;
    int amount = 0; ///< 0: every counter of that kind
    bool untapIfRemoved = false;
};
/// The permanents (of @p activePlayerId's table) whose untap such a line replaces. Empty with card effects off.
QList<UntapCounterTake>
untapCounterTakes(Server_Game *game, const rules::CardScriptLibrary &library, int activePlayerId);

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

/// Lists @p ids (cards still in @p library, top first) as the DIG_UNTIL notice's revealed_cards: id, name and printing,
/// so clients can show what a reveal-until effect turned up (cockatrice-commander#636). Ids not in @p library are
/// skipped.
void addRevealedCards(Event_GameLogNotice &notice, Server_CardZone *library, const QList<int> &ids);

/// DRAW-REVEAL: the public notice for a draw that reveals what it drew (`Reveal$ True/All`): @p drawnCardIds are
/// the cards now in @p drawer's hand.
void noteRevealedDraw(GameEventStorage &ges, Server_Player *drawer, const QList<int> &drawnCardIds);

/// The DAMAGE_PREVENTED notice for damage an effect stopped (effectPreventsDamage), sent to @p noticePlayerId's view.
void noticeEffectPrevented(GameEventStorage &ges,
                           int noticePlayerId,
                           const Server_Card *victimCard,
                           int amount,
                           const QString &effectName);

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

/// The player `ControlledBy NextOpponentToYourLeft` names: the seat to @p caster's left in
/// `Server_Game::seatsFrom`, skipping players who have left; -1 for a table of one or an unreadable seat order.
/// @p players is kept for the existing callers; the game's seat order is authoritative.
int nextOpponentLeftOf(const Server_Game *game, const QList<Server_Player *> &players, const Server_Player *caster);

/// The `targetedBy` / `NotDefinedTargeted` facts of @p card from the effect's targets: a card in the chain's target
/// set is targeted; when @p ctx has `targetsKnown` every other card is known not to be.
void applyEffectTargetFacts(rules::CardFacts &facts, const EffectPlanContext &ctx, const Server_Card *card);

/// `RememberTargets$ True`: keeps the link's own target cards and players in the resolve's remembered set (before the
/// link plans, so its own amounts can read them). `ForgetOtherTargets$ True` clears the earlier memory first.
void applyRememberTargets(const rules::ScriptAbility &link, const EffectPlanContext &ctx);

/// Target legality (`ValidTgts$`): fills the player references a selector reads by id or by the offer's memory, for a
/// target whose controller is @p controller: `ControlledBy NextOpponentToYourLeft` (seat after @p caster),
/// `ControlledBy ChoosingPlayer` (left unknown: the chooser can be an opponent and the server doesn't record who
/// chose) and `ControlledBy DelayTriggerRemembered` (the players the offered trigger @p offer remembers;
/// left unknown when it carries no readable memory).
void applyTargetPlayerRefFacts(rules::CardFacts &facts,
                               const Server_Game *game,
                               const QList<Server_Player *> &players,
                               const Server_Player *caster,
                               const Server_Card *offer,
                               const Server_Player *controller);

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
/// beside @p survivor in the game-wide stack order (Server_Game::getStackOrder) merges; any other object, from any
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

/// Library cards whose characteristics the server can't read (no Forge script for the name) don't refuse a search,
/// look or dig: they are offered by hand, marked unchecked. A search refuses only when more than a quarter of the
/// cards it looks through are unchecked: then the list is mostly guesswork and the checked picks would mislead.
bool tooManyUnchecked(int unchecked, int considered);
/// The prompt label of an unchecked card. Prompt options reach only the player who may see the card.
QString uncheckedLabel(const QString &name);
/// The prompt text addition saying how many listed cards weren't checked; names no card. Empty for 0.
QString uncheckedNote(int unchecked);

/// C1-4: one replacement line of one permanent, identified by its source card, that card's zoneChanges and the line's
/// index in the face's replacements (CR 614.5: each gets one opportunity per event).
struct ReplacementUse
{
    const Server_Card *source = nullptr;
    int zoneChanges = 0;
    int lineIndex = -1;
    bool operator==(const ReplacementUse &o) const
    {
        return source == o.source && zoneChanges == o.zoneChanges && lineIndex == o.lineIndex;
    }
};
inline size_t qHash(const ReplacementUse &u, size_t seed = 0) noexcept
{
    return qHashMulti(seed, quintptr(u.source), u.zoneChanges, u.lineIndex);
}

/// What a plan already changed for one player before a draw, while nothing has moved yet.
struct PlannedDraws
{
    int hand = 0;          ///< change to the hand size
    int library = 0;       ///< change to the library size (negative: cards taken)
    int drawnThisTurn = 0; ///< draws planned
};

/// F2-8: extra context for planDrawReplacement when a draw runs after an in-flight hand/library change or from
/// Cycling (CR 121.6, 614.11, 702.52).
struct DrawCheckContext
{
    bool isCycling = false;     ///< true when the draw comes from a Cycling ability
    int handSizeDelta = 0;      ///< change to the drawer's hand size already planned before this draw
    int librarySizeDelta = 0;   ///< change to the drawer's library size already planned before this draw
    int drawnThisTurnDelta = 0; ///< draws already planned for the drawer this turn before this draw
    /// #4432: the same three numbers for the other players, whose draw a body can turn this one into (Notion Thief).
    QHash<const Server_Player *, PlannedDraws> others;
    bool assumeUnknownDrawStep = false; ///< true when earlier draws in the same resolve may have run in draw step
    /// C1-4, CR 614.5: replacement lines already applied to this event. A body that itself draws passes the incoming
    /// set plus the line it came from; a new draw instruction starts with an empty set.
    QSet<ReplacementUse> usedReplacements;
    /// C1-9: how many body draws deep this plan is (a body that draws plans the new drawer's draw again).
    int bodyDepth = 0;
    /// C1-9: the drawer's hand size is not known (draws by another player's body were planned earlier in this resolve),
    /// so a line that reads it refuses.
    bool assumeUnknownHand = false;
};

/// C1-4: whether planDrawReplacement may turn a `ReplaceWith$ <DB$>` body line into an outcome. `Refuse` keeps every
/// result what it was before bodies existed.
enum class DrawBodies
{
    Refuse,
    Allow
};

/// C1-4: one step of a draw that a body replaced: draw `draws` cards, or (body set) run that permanent's body once.
struct DrawOutcome
{
    int draws = 0;                                 ///< draw this many, or
    const Server_Card *body = nullptr;             ///< run this permanent's body once
    const Server_Player *bodyController = nullptr; ///< "You" for that body
    int lineIndex = -1;                            ///< index in the face's replacements
    /// C1-7: `Optional$ True`: the resolver asks bodyController first; "no" makes this one a plain draw of
    /// replacedDraws cards.
    bool optional = false;
    /// C1-9: with no body, who draws `draws`; null is the player planDrawReplacement was called for. Another player
    /// draws when a replacing body says `Defined$ You` or `ReplacedPlayer`.
    const Server_Player *drawer = nullptr;
    /// With a body: the cards the replaced draw would have drawn. A declined optional body draws this many instead.
    int replacedDraws = 1;
    /// t8-339: `Prevent$ True | Optional$ True` (Obstinate Familiar): the resolver asks bodyController whether to
    /// skip the draw; "yes" draws nothing and runs no body, "no" draws replacedDraws cards.
    bool skipInstead = false;
    /// D3: with a body held by an Effect: the EffectStatic that holds the line (retired once the body ran, -1 for a
    /// permanent's own line), the held line (it is not in the face's replacements) and what the Effect remembers.
    int effectId = -1;
    rules::ScriptAbility line;
    /// t8-341: with @ref line carried for a line the face does not hold itself (a static's grant): the face whose
    /// SVars define the body, so the planner reads the same script the rules reader did.
    const rules::CardFace *lineFace = nullptr;
    QList<const Server_Card *> remembered;
    QList<int> rememberedPlayers; ///< t8-832: the players an Effect-held line's Effect remembers
};

struct DrawReplacementPlan
{
    int draws = 0; ///< final number of cards to draw (0 if requested <= 0); with outcomes, the sum of their draws
    QList<DrawOutcome> outcomes; ///< empty unless DrawBodies::Allow turned a body line into outcomes, in order
    int loseLife = 0;            ///< life lost from applied draw replacements (e.g. Blood Scrivener)
    const Server_Card *refusedBy = nullptr; ///< non-null when a replacement or usable Dredge leaves the draw manual
    QString refusalReason;                  ///< human-readable refusal (uses only public info)
    QString gapApi;                         ///< `Draw`, `DrawCards`, `LoseLife`, or `Dredge` for gaplog::recordGap
};

/// F2-8: resolves every DrawAmountLine (Thought Reflection, Teferi's Ageless Insight, Blood Scrivener, etc.)
/// applying to @p drawer drawing @p count cards using orderReplacements (CR 121.6, 614.11, 616.1), and refuses
/// when an unsupported draw replacement could apply or a usable Dredge N card is in @p drawer's graveyard
/// (library size >= N). Manual cmdDrawCards and mulligans never call this.
DrawReplacementPlan planDrawReplacement(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Player *drawer,
                                        int count,
                                        const DrawCheckContext &ctx = {},
                                        DrawBodies bodies = DrawBodies::Refuse);

/// Tests only: treat any parsed `ReplaceWith$ <DB$>` body as supported, since the production allow-list is empty
/// until an enabling slice adds APIs to it.
void setDrawBodiesTrustedForTest(bool trusted);

/// R9: puts an ability offer on @p stack as a token of @p ref marked with @p mark (the face and offered SVar are set
/// by the caller, which differs per site). The token goes on top of the stack and is removed when it changes zone.
Server_Card *createAbilityOffer(Server_AbstractPlayer *player,
                                Server_CardZone *stack,
                                const TokenCardRef &ref,
                                const QString &annotation,
                                const AbilityTokenMark &mark,
                                GameEventStorage &ges);

/// R13: the context a resolve built outside the stack (an entering permanent, a combat redirect) starts from: the game,
/// library, caster, @p spell, source permanent, the SVars of the face read and the players still in the game.
inline EffectPlanContext makePlanContext(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         Server_Player *caster,
                                         Server_Card *spell,
                                         Server_Card *sourcePermanent,
                                         const QMap<QString, QString> *svars,
                                         const QList<Server_Player *> &players)
{
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = caster;
    ctx.library = &library;
    ctx.spell = spell;
    ctx.sourcePermanent = sourcePermanent;
    ctx.svars = svars;
    ctx.players = players;
    return ctx;
}

/// B1: asks a yes/no question through ctx.ask. Empty when the question was asked (or is stale): stop planning and
/// return an empty string, as for ask(). Otherwise true for `yes`, false for any other answer.
inline std::optional<bool> askYesNo(const EffectPlanContext &ctx, const PromptSpec &spec)
{
    QStringList keys;
    if (!ctx.ask(spec, keys)) {
        return std::nullopt;
    }
    return keys.value(0) == QLatin1String("yes");
}

/// The random rank kept on @p spell under the (negative) roll @p key: read when an earlier plan already drew it, else
/// drawn once with rng->rand(0, @p maxRank) and stored, so a replan or an undo plans the same pick again. A null
/// @p spell keeps nothing (the draw is fresh each time).
inline int keptRandomRank(Server_Card *spell, int key, int maxRank)
{
    std::optional<int> rank = spell ? spell->getRolledResult(key) : std::nullopt;
    if (!rank) {
        rank = static_cast<int>(rng->rand(0, maxRank));
        if (spell) {
            spell->setRolledResult(key, *rank);
        }
    }
    return *rank;
}

/// A kept random index below @p size (> 0): keptRandomRank(spell, key, 1000000) % size, the draw every replan reads
/// back. The modulo bias is at most size / 1000001.
inline int keptRandomPick(Server_Card *spell, int key, int size)
{
    return keptRandomRank(spell, key, 1000000) % size;
}

/// Picks @p count of @p candidates at random: each gets a kept rank (see keptRandomRank, key from @p keyOf) and the
/// lowest ranks win, ties in candidate order. One draw per candidate without a kept rank, in candidate order.
template <typename KeyOf>
QList<Server_Card *>
randomSubset(Server_Card *spell, const QList<Server_Card *> &candidates, int count, int maxRank, KeyOf keyOf)
{
    QList<QPair<int, Server_Card *>> ranked;
    for (Server_Card *card : candidates) {
        ranked.append({keptRandomRank(spell, keyOf(card), maxRank), card});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QList<Server_Card *> picked;
    for (const auto &entry : ranked.mid(0, count)) {
        picked.append(entry.second);
    }
    return picked;
}

/// The targets a link reads: `ctx.targets`, else the single `targetCard` / `targetPlayer` for a context built without
/// the list. Empty when the link has no target. @p cardOnly keeps the older gate of a site that only ever read a
/// single `targetCard` (a player-only single target then adds nothing).
inline QList<EffectTarget> linkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    QList<EffectTarget> named = ctx.targets;
    if (named.isEmpty() && (ctx.targetCard || (!cardOnly && ctx.targetPlayer))) {
        named.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
    }
    return named;
}

/// The targets a `Defined$ Targeted` read names: every target the chain chose (`ctx.chainTargets`), else this link's
/// own (linkTargets). Forge getAllTargetChoices; CR 608.2c "that"/"it" refers to the object the spell chose.
inline QList<EffectTarget> chainLinkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    return ctx.chainTargets.isEmpty() ? linkTargets(ctx, cardOnly) : ctx.chainTargets;
}

/// The targets a `ParentTarget` read names: the nearest earlier targeted link's (`ctx.parentTargets`), else this
/// link's own (linkTargets) for a context built without the chain.
inline QList<EffectTarget> parentLinkTargets(const EffectPlanContext &ctx, bool cardOnly = false)
{
    return ctx.parentTargets.isEmpty() ? linkTargets(ctx, cardOnly) : ctx.parentTargets;
}

/// DR2c: why `Defined$ TargetedPlayer` cannot be read from @p targets (the list the site reads: linkTargets for the
/// resolver, parentLinkTargets for a reflexive trigger), or empty when it can. It refuses when the list holds no
/// player but does hold a card: a card target is not a player, and reading it as "nobody" would let the effect
/// silently do nothing (CR 608.2c: the instruction uses the object the spell chose, and none is a player). @p form is
/// the Defined$ word, for the message.
QString targetedPlayerRefusal(const QList<EffectTarget> &targets, const QString &form);

/// std::shuffle of @p items with @p gen (the caller keeps its generator): for a draw that must repeat from a seed
/// (the Draft offer). Every other shuffle goes through randompick::shuffle on the server RNG.
template <typename List, typename Generator> void shuffleInPlace(List &items, Generator &&gen)
{
    std::shuffle(items.begin(), items.end(), gen);
}

/// A7: what a handler does with a subject card an earlier link of this resolve already sends off the battlefield.
/// By CR 400.7 a later instruction does nothing to a card that left (Skip); Refuse hands the link to the players.
enum class LeavingPolicy
{
    Skip,
    Refuse
};

/// Copies @p in to @p kept, dealing with each card an earlier link sends away by @p policy: Skip drops it, Refuse
/// returns "<name> is leaving the battlefield; <verb> by hand" (@p verb such as "regenerate it") and leaves @p kept
/// as it was. Entries with no card (players) are kept. Empty when nothing was refused.
QString liveSubjects(const EffectPlanContext &ctx,
                     const QList<EffectTarget> &in,
                     LeavingPolicy policy,
                     const QString &verb,
                     QList<EffectTarget> &kept);

/// The cards of @p in that no earlier link of this resolve sends off the battlefield (CR 400.7: a card that changed
/// zones is a new object, so a later instruction does nothing to it). Order kept; the Skip policy of liveSubjects for
/// plain card lists.
QList<Server_Card *> liveCards(const EffectPlanContext &ctx, const QList<Server_Card *> &in);

/// @p player's permanents that exist (not phased out) and that no earlier link of this resolve sends off the
/// battlefield: serverrules::permanentsOf through liveCards.
QList<Server_Card *> livePermanentsOf(const EffectPlanContext &ctx, const Server_Player *player);

/// What kind of stack object @p card is, as TargetType$ names it: Triggered, Activated or Spell.
QString stackKindOf(const Server_Card *card);

/// Sends an annotation for @p card in @p zone (setCardAttrHelper refuses annotations outside the table and stack).
void sendAnnotation(GameEventStorage &ges, int playerId, Server_CardZone *zone, Server_Card *card, const QString &text);

/// `Op n` bound (`LE`/`LT`/`GE`/`GT`, else equality) over @p value.
bool valueInBound(const QString &op, int value, int n);

/// "playerId/zone/cardId" for each card, where it is now: how an undo step finds the cards again.
QStringList cardRefs(const QList<Server_Card *> &cards);

/// Cards named by cardRefs(), skipping any that moved or vanished.
QList<Server_Card *> cardsFromRefs(Server_Game *game, const QStringList &refs);

} // namespace effectsupport

#endif
