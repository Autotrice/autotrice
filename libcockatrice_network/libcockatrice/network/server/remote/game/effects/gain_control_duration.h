#ifndef COCKATRICE_GAIN_CONTROL_DURATION_H
#define COCKATRICE_GAIN_CONTROL_DURATION_H

class Server_Game;
class GameEventStorage;

namespace effecthandlers
{

/// Gives back every permanent taken "for as long as" its source stays (`LoseControl$ LeavesPlay`,
/// `LoseControl`, `Untap`) whose source has left the battlefield, changed controller or untapped. Called from
/// Server_Game::recomputeStatics, so it runs after every command and turn step. Moves go into @p ges.
void endGainedControlWhileSource(Server_Game &game, GameEventStorage &ges);

} // namespace effecthandlers

#endif
