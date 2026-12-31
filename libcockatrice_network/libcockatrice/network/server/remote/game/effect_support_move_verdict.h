#ifndef SERVER_EFFECT_SUPPORT_MOVE_VERDICT_H
#define SERVER_EFFECT_SUPPORT_MOVE_VERDICT_H

#include "server_prompt.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
} // namespace rules

/**
 * The replacement verdict for an automated move (moveVerdict) and the one step every automated move goes through
 * (automatedMove).
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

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

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_MOVE_VERDICT_H
