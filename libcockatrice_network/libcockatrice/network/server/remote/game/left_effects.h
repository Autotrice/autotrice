#ifndef LEFT_EFFECTS_H
#define LEFT_EFFECTS_H

#include "server_card_effects.h"
#include "server_game.h"

#include <QList>

/// #3563: what runs because of a permanent as it leaves the battlefield and ends or loses it with the move. Taken with
/// its snapshot (effectsupport::snapshotCard); Server_Game::restoreLeftEffects gives it to the permanent an undo put
/// back.
struct LeftEffects
{
    int turn = -1; ///< the turn it was then, its number and player, and the phase
    int activePlayer = -1;
    int phase = -1;
    int combatsBegun = 0;          ///< in that turn
    int returnsBefore = 0;         ///< how many returns Server_Game::returnedAs held then: only later ones matter
    QList<EndOfTurnBuff> buffs;    ///< the temporary effects on it
    QList<EndOfTurnBuff> attacker; ///< the must-block effects that name it as the attacker
    QList<EndOfTurnBuff> source;   ///< the temporary effects that last only while it stays
    QList<EndStepDuty> duties;     ///< what is to happen to it later
};

#endif
