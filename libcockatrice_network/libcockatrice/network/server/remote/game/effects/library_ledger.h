// B4 LibraryLedger: what the links planned so far take off each library and put into each hand.
//
// One resolve plans its links one after the other while nothing has moved yet, so a later Draw, Discard or Mill must
// know what the earlier ones will take. The ledger owns that state (the cards drawn per player in draw order, how many
// cards left each library, the players whose draw a replacement body replaced, the libraries a body may have changed)
// and answers the two questions asked of it: the DrawCheckContext for the next draw, and "can these N cards be milled".
// It reads no card name. The "outside a resolve" draw (the monarch's and cycling's) is classified by planDrawOutside().
#pragma once

#include "../effect_support_draw.h"
#include "../effect_support_move_verdict.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <libcockatrice/utility/zone_names.h>

class LibraryLedger
{
public:
    /// PROMPT-AFTER: the cards earlier Draw links of this plan put into each hand, in draw order (still in the
    /// library).
    QHash<const Server_Player *, QList<Server_Card *>> plannedDrawn;
    /// How many cards earlier Mill and Draw links of this plan take off the top of each library.
    QHash<const Server_Player *, int> milledSoFar;
    /// The draws asked for by Draw links that run as effects, not as the resolver's own Draw steps, however many
    /// cards the library holds. plannedDrawn has their cards too.
    QHash<const Server_Player *, int> drawnByEffect;
    /// C1-6: players whose draw an earlier body replaced.
    QSet<const Server_Player *> libraryBodyRan;
    /// Libraries a replacement body may have changed, so their tops can't be remembered.
    QSet<const Server_Player *> libraryTouched;

    /// The draw check for @p player's next draw: earlier planned draws count as drawn this turn and in hand, earlier
    /// mills and draws as gone from the library. @p chainDrawn and @p chainMilled are what replacement bodies take.
    effectsupport::DrawCheckContext checkFor(const Server_Player *player, int chainDrawn = 0, int chainMilled = 0) const
    {
        effectsupport::DrawCheckContext check;
        const int drawnEarlier = int(plannedDrawn.value(player).size()) + chainDrawn;
        check.handSizeDelta = drawnEarlier;
        check.drawnThisTurnDelta = drawnEarlier;
        check.librarySizeDelta = -milledSoFar.value(player) - chainDrawn - chainMilled;
        return check;
    }

    /// Notes @p count cards drawn by @p player: they leave the library's top and wait in the hand.
    void noteDrawn(Server_Player *player, int count)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const int already = milledSoFar.value(player);
        const int size = deck ? int(deck->getCards().size()) : 0;
        const int taken = qMax(0, qMin(count, size - already));
        for (int i = 0; i < taken; ++i) {
            plannedDrawn[player].append(deck->getCards().at(already + i));
        }
        milledSoFar[player] = already + taken;
    }

    /// Notes @p count cards milled by @p player (fewer when the library is short).
    void noteMilled(const Server_Player *player, int count, int librarySize)
    {
        const int already = milledSoFar.value(player);
        milledSoFar[player] = already + qMax(0, qMin(count, librarySize - already));
    }

    /// "Can these @p count cards be milled from @p player's library": the first card a replacement moves elsewhere (or
    /// a blocker stops) is returned and nothing is noted. Otherwise the cards are noted as milled and null is returned.
    /// @p redirectsOk: a redirect is not a blocker (the mill runs each card through the move verdicts, as the Mill
    /// body of a run chain does); only a blocker is returned.
    const Server_Card *millBlocker(const rules::CardScriptLibrary &library,
                                   const QList<Server_Player *> &players,
                                   Server_Player *player,
                                   int count,
                                   bool redirectsOk = false)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const int size = deck ? int(deck->getCards().size()) : 0;
        const int already = milledSoFar.value(player);
        const int taken = qMax(0, qMin(count, size - already));
        for (int i = 0; i < taken; ++i) {
            const effectsupport::AutomatedMoveResult move =
                effectsupport::automatedMove(library, players, deck->getCards().at(already + i), player, player,
                                             QStringLiteral("Library"), QStringLiteral("Graveyard"));
            if (const Server_Card *replacer = move.verdict.blocker ? move.verdict.blocker
                                              : redirectsOk        ? nullptr
                                                                   : move.verdict.redirector) {
                return replacer;
            }
        }
        noteMilled(player, count, size);
        return nullptr;
    }
};

namespace effectsupport
{
/// R7: how a draw outside a resolve (the monarch's, a cycling card's) goes after the draw replacements are read.
struct OutsideDraw
{
    enum Kind
    {
        Plain,   ///< draw `draws` cards and lose `loseLife`
        Refused, ///< a replacement leaves it manual: the gap is recorded, `reason` says why
        OnStack  ///< a replacement body changes the draw: it waits on the stack and resolves through the Draw arm
    };
    Kind kind = Plain;
    int draws = 1;
    int loseLife = 0;
    QString reason;
    QString cardName; ///< Refused: the card whose replacement refuses
    QString api;      ///< Refused: the API for gaplog::recordGap
};

/// Reads the draw replacements for @p player's one draw outside a resolve. A refusal carries the card and API the
/// caller passes to gaplog::recordGap right before it posts its notice.
inline OutsideDraw planDrawOutside(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const Server_Player *player,
                                   const DrawCheckContext &ctx)
{
    OutsideDraw out;
    const DrawReplacementPlan plan = planDrawReplacement(game, library, player, 1, ctx, DrawBodies::Allow);
    if (plan.refusedBy) {
        out.kind = OutsideDraw::Refused;
        out.reason = plan.refusalReason;
        out.cardName = plan.refusedBy->getName();
        out.api = plan.gapApi;
    } else if (!plan.outcomes.isEmpty()) {
        out.kind = OutsideDraw::OnStack;
    } else {
        out.draws = plan.draws;
        out.loseLife = plan.loseLife;
    }
    return out;
}
} // namespace effectsupport
