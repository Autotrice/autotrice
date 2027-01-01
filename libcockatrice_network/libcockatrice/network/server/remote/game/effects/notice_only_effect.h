#pragma once

#include "../effect_handler.h"
#include "../server_gap_recorder.h"

#include <QString>
#include <utility>

namespace effecthandlers
{

/// A planned effect that only tells the players something was left to them or skipped (CR 608.2b/c: the rest of the
/// chain still happens). It records the gap, shows @p shownText as a CARD_PARTIALLY_RESOLVED notice to @p playerId's
/// table, changes nothing and writes no undo entry.
class NoticeOnlyEffect : public PlannedEffect
{
public:
    NoticeOnlyEffect(Server_Game *_game,
                     int _playerId,
                     QString _cardName,
                     QString _api,
                     QString _gapReason,
                     QString _shownText)
        : game(_game), playerId(_playerId), cardName(std::move(_cardName)), api(std::move(_api)),
          gapReason(std::move(_gapReason)), shownText(std::move(_shownText))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), cardName, {}, api, gapReason,
                               QStringLiteral("resolve"));
        effecthandlers::notice(ges, playerId, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, cardName, shownText);
    }

private:
    Server_Game *game;
    int playerId;
    QString cardName;
    QString api;
    QString gapReason;
    QString shownText;
};

} // namespace effecthandlers
