#ifndef SERVER_TURN_HOOKS_H
#define SERVER_TURN_HOOKS_H

#include <QList>
#include <functional>

class Server_Game;

/**
 * Ordered callback lists for the two turn seams of a game, so subsystems that need to act when a turn ends or a
 * phase begins register here instead of each editing Server_Game::setActivePlayer / setActivePhase.
 *
 * Turn-ended hooks run when the turn changes, before the new active player is announced. Phase-began hooks run
 * after the phase change is announced, with the phase left and the phase entered. Hooks run in registration order
 * and must not register further hooks. They are advisory: they never block a turn or phase change.
 */
class Server_TurnHooks
{
public:
    using TurnEndedHook = std::function<void(Server_Game &)>;
    using PhaseBeganHook = std::function<void(Server_Game &, int fromPhase, int toPhase)>;

    void addTurnEnded(TurnEndedHook hook)
    {
        turnEnded.append(std::move(hook));
    }
    void addPhaseBegan(PhaseBeganHook hook)
    {
        phaseBegan.append(std::move(hook));
    }

    void runTurnEnded(Server_Game &game) const
    {
        for (const TurnEndedHook &hook : turnEnded) {
            hook(game);
        }
    }
    void runPhaseBegan(Server_Game &game, int fromPhase, int toPhase) const
    {
        for (const PhaseBeganHook &hook : phaseBegan) {
            hook(game, fromPhase, toPhase);
        }
    }

    int turnEndedCount() const
    {
        return static_cast<int>(turnEnded.size());
    }
    int phaseBeganCount() const
    {
        return static_cast<int>(phaseBegan.size());
    }

private:
    QList<TurnEndedHook> turnEnded;
    QList<PhaseBeganHook> phaseBegan;
};

/// SKIP-PHASE: matching a move between phases against the pending skips, kept here so the turn-structure rules can be
/// checked without a game. Server_Game owns the entries (who they belong to, when they last) and uses this to decide
/// what a move uses up and whether it has to be redirected.
namespace phasetrack
{
/// One pending "skip this step or phase": the server phase numbers it covers, one bit each (combat is 4..8), and how
/// long it lasts (Server_Game::PhaseSkipSpan's numeric value: next one, next one this turn, whole turn, whole next
/// turn).
struct Skip
{
    quint32 phases = 0;
    int span = 0;
};

struct SkipMatch
{
    int index = -1;    ///< the skip the move uses, -1 when it uses none
    int runStart = -1; ///< the contiguous skipped run it enters or passes
    int runEnd = -1;
    bool redirect = false; ///< the move enters that run from before it: it ends at runEnd instead of newPhase
};

/// The skip a move from @p origin to @p newPhase uses. A move forward that passes a skipped step or phase without
/// landing in it still uses that skip up (a manual jump past draw or combat), it just isn't redirected. A move into a
/// skipped run is redirected to the run's end, except when it was already inside the run (a step of a phase already
/// being skipped). Moving backwards or nowhere uses nothing. With several skips to choose from, the most specific one
/// (the shortest span) wins, then the earliest in the list.
inline SkipMatch matchSkip(const QList<Skip> &entries, int origin, int newPhase)
{
    SkipMatch out;
    if (newPhase <= origin) {
        return out;
    }
    for (int i = 0; i < entries.size(); ++i) {
        const quint32 phases = entries.at(i).phases;
        int first = -1;
        for (int phase = qMax(0, origin + 1); phase <= newPhase && phase < 31; ++phase) {
            if (phases & (1u << phase)) {
                first = phase;
                break;
            }
        }
        if (first == -1) {
            continue;
        }
        if (out.index != -1 && entries.at(out.index).span <= entries.at(i).span) {
            continue;
        }
        // A lasting skip (whole turn/next turn) applies to every run, so landing in a later one (the second main
        // phase) is what the move entered. A one-shot skip is spent by the first run it crosses.
        int chosen = first;
        if (entries.at(i).span >= 2 && newPhase < 31 && (phases & (1u << newPhase))) {
            chosen = newPhase;
        }
        int start = chosen;
        while (start > 0 && (phases & (1u << (start - 1)))) {
            --start;
        }
        int end = chosen;
        while (end < 30 && (phases & (1u << (end + 1)))) {
            ++end;
        }
        out.index = i;
        out.runStart = start;
        out.runEnd = end;
    }
    if (out.index != -1 && newPhase >= out.runStart && newPhase <= out.runEnd && origin < out.runStart) {
        out.redirect = true;
    }
    return out;
}
} // namespace phasetrack

#endif
