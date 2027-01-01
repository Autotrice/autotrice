#ifndef SERVER_EFFECT_SUPPORT_BOARD_EVAL_H
#define SERVER_EFFECT_SUPPORT_BOARD_EVAL_H

#include "effect_handler.h"

#include <QList>
#include <QMap>
#include <QString>
#include <functional>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/effect_support_board_eval_link_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <optional>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Reading the board for a resolve: amounts (amountOf, evalAmount, readAmount, readCount), names, remembered sets and
 * the target and player facts a selector reads, and hand reveals.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// Count$ResolvedThisTurn as the resolve of @p ctx begins: the resolutions already counted on the source, plus this
/// one. Unset for an offer that isn't counted (granted, effect, Saga, Ward, ...).
std::optional<int> resolutionNumberOf(const EffectPlanContext &ctx);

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

/// Shows @p owner's @p hand (only @p cardIds when not empty) to the table, or privately to @p lookerId.
void showHand(Server_AbstractPlayer *owner,
              Server_CardZone *hand,
              const QList<int> &cardIds,
              bool toAll,
              int lookerId,
              GameEventStorage &ges);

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

/// The SVars @p ctx reads: its own, or those of the resolving spell's printed face. Null without a script.
const QMap<QString, QString> *svarsOf(const EffectPlanContext &ctx);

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
/// instead of converting a spec value with toInt().
inline std::optional<Amount> readAmount(const rules::ScriptAbility &link,
                                        const QString &key,
                                        const EffectPlanContext &ctx,
                                        const QString &fallback = {})
{
    const rules::EffectSupportBoardEvalLinkSpec linkSpec{link};
    bool plain = false;
    Amount amount;
    amount.value = linkSpec.named(key, fallback).trimmed().toInt(&plain);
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
    const rules::EffectSupportBoardEvalLinkSpec linkSpec{link};
    *present = linkSpec.hasWithTotalCMC();
    *limit = 0;
    if (!*present) {
        return true;
    }
    return evalAmount(linkSpec.withTotalCMC(), ctx, limit) && *limit >= 0;
}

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

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_BOARD_EVAL_H
