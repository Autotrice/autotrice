/** @file server_swiss.h
 *  @brief Swiss pairing and standings for prerelease events (cockatrice-commander#720).
 *  @ingroup Server
 */
#ifndef SERVER_SWISS_H
#define SERVER_SWISS_H

#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <functional>

namespace swiss
{

/** Match points (MTR 3.1): a match win is 3, a draw 1, a loss 0. A bye counts as a 2-0 match win (MTR 2.5). */
constexpr int kWinPoints = 3;
constexpr int kDrawPoints = 1;
/** MTR Appendix C: match-win and game-win percentages below 1/3 count as 1/3 in the opponents' averages. */
constexpr double kPercentFloor = 1.0 / 3.0;

/** One table of a round. An empty @c second is a bye for @c first. */
struct Pairing
{
    QString first;
    QString second;
    bool isBye() const
    {
        return second.isEmpty();
    }
};

/** A finished match: games won by each side and drawn games. A bye is recorded as 2-0 with no opponent. */
struct MatchResult
{
    QString first;
    QString second;
    int firstWins = 0;
    int secondWins = 0;
    int draws = 0;
    bool agreedDraw = false; ///< the match is a draw whatever the game score (MTR 2.4 intentional/agreed draw)

    /** The same result seen from the other seat. */
    MatchResult swapped() const
    {
        return {second, first, secondWins, firstWins, draws, agreedDraw};
    }
};

struct Standing
{
    QString name;
    int matchPoints = 0;
    int matchesPlayed = 0;
    int gamePoints = 0;
    int gamesPlayed = 0;
    double matchWinPercent = 0;         ///< MW%: own match points over 3 per match, floored at 1/3
    double opponentMatchWinPercent = 0; ///< OMW%: average MW% of the opponents faced (byes excluded)
    double gameWinPercent = 0;          ///< GW%: own game points over 3 per game, floored at 1/3
    double opponentGameWinPercent = 0;  ///< OGW%: average GW% of the opponents faced
    bool dropped = false;
};

/** Random integer in [0, bound). */
using RandBelow = std::function<int(int bound)>;

/** Fisher-Yates shuffle of @p list in place, drawing each swap index from @p randBelow. */
void shuffle(QStringList &list, const RandBelow &randBelow);

/**
 * A Swiss event: register players, pair a round, record the round's results, repeat. Round 1 pairs at random; later
 * rounds pair by match points (ties in random order), avoiding rematches where any pairing allows. With an odd
 * number of players the lowest-ranked player without a bye gets one.
 */
class Event
{
public:
    explicit Event(int maxRounds = 3) : maxRounds(maxRounds)
    {
    }

    bool addPlayer(const QString &name);
    /** A dropped player keeps their record but isn't paired again. */
    void drop(const QString &name);
    const QStringList &players() const
    {
        return names;
    }

    int roundNumber() const
    {
        return rounds.size();
    }
    int maxRoundCount() const
    {
        return maxRounds;
    }
    bool finished() const
    {
        return rounds.size() >= maxRounds && !roundOpen();
    }
    /** True while the latest round has pairings without a result. */
    bool roundOpen() const;

    /** Pairs the next round (byes recorded at once). Empty when a round is open, the event is over or fewer than two
     *  players remain. */
    QList<Pairing> pairNextRound(const RandBelow &randBelow);
    const QList<Pairing> &pairings(int round) const
    {
        return rounds.at(round - 1);
    }

    /** Records the result of the current round's table where @p result.first sits; false when no such open table. */
    bool report(const MatchResult &result);
    /** Replaces a recorded result in the current round (host correction). */
    bool correct(const MatchResult &result);

    /** Everyone, best first: match points, then OMW%, GW%, OGW%, then name. */
    QList<Standing> standings() const;

    bool havePlayed(const QString &a, const QString &b) const;

    /** Whether @p player's table in @p round has a recorded result (a bye counts). */
    bool hasResult(int round, const QString &player) const;

    /** The whole event state as JSON, and back: for keeping an event across a restart. */
    QJsonObject toJson() const;
    static Event fromJson(const QJsonObject &json);

private:
    int maxRounds;
    QStringList names;
    QSet<QString> droppedNames;
    QList<QList<Pairing>> rounds;
    QList<MatchResult> results; ///< every recorded result, byes included
    QList<int> resultRound;     ///< the round each result belongs to

    int resultIndex(int round, const QString &player) const;
};

} // namespace swiss

#endif
