#ifndef SERVER_EFFECT_SUPPORT_DRAW_H
#define SERVER_EFFECT_SUPPORT_DRAW_H

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <libcockatrice/rules/card_script.h>

class Event_GameLogNotice;
class GameEventStorage;
class Server_Card;
class Server_CardZone;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
} // namespace rules

/**
 * Draw replacements (planDrawReplacement) and the notices for revealed draws and digs.
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// Lists @p ids (cards still in @p library, top first) as the DIG_UNTIL notice's revealed_cards: id, name and printing,
/// so clients can show what a reveal-until effect turned up (cockatrice-commander#636). Ids not in @p library are
/// skipped.
void addRevealedCards(Event_GameLogNotice &notice, Server_CardZone *library, const QList<int> &ids);

/// DRAW-REVEAL: the public notice for a draw that reveals what it drew (`Reveal$ True/All`): @p drawnCardIds are
/// the cards now in @p drawer's hand.
void noteRevealedDraw(GameEventStorage &ges, Server_Player *drawer, const QList<int> &drawnCardIds);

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

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_DRAW_H
