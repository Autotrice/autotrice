/** @file server_swiss_pods.h
 *  @brief Swiss pairing and standings for multiplayer (Commander pod) events.
 *  @ingroup Server
 */
#ifndef SERVER_SWISS_PODS_H
#define SERVER_SWISS_PODS_H

#include "server_swiss.h"

#include <QList>
#include <QSet>
#include <QString>

namespace swiss
{

/** One table of a pod round: two to four players, or a single player on a bye. */
struct Pod
{
    QStringList players;
    bool isBye() const
    {
        return players.size() == 1;
    }
};

/**
 * One pod game's result. The winner takes the match and the game; everyone else loses. On a draw (or an agreed
 * draw) every player scores a drawn match and a drawn game.
 */
struct PodResult
{
    QStringList players;
    QStringList winners; ///< empty on a draw
    bool agreedDraw = false;

    bool isDraw() const
    {
        return agreedDraw || winners.isEmpty();
    }
};

/**
 * A Swiss event played in pods of up to four: register players, pair a round, record one result per pod, repeat.
 * Round 1 pairs at random; later rounds pair by match points (ties in random order), avoiding rematches inside a
 * pod where possible. Pods are as even as they can be (never larger than @c maxPodSize, and never a table of one
 * unless a single player is left).
 */
class PodEvent
{
public:
    explicit PodEvent(int maxRounds = 3, int maxPodSize = 4) : maxRounds(maxRounds), maxPodSize(maxPodSize)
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
    /** True while the latest round has tables without a result. */
    bool roundOpen() const;

    /** Pairs the next round (byes recorded at once). Empty when a round is open, the event is over or no player is
     *  left. */
    QList<Pod> pairNextRound(const RandBelow &randBelow);
    const QList<Pod> &pairings(int round) const
    {
        return rounds.at(round - 1);
    }

    /** Records the result of the current round's pod holding @p result.players; false when no such open pod. */
    bool report(const PodResult &result);
    /** Replaces a recorded result in the current round (host correction). */
    bool correct(const PodResult &result);

    /** Everyone, best first: match points, then OMW%, GW%, OGW%, then name. */
    QList<Standing> standings() const;

    bool havePlayed(const QString &a, const QString &b) const;

    /** Whether @p player's pod in @p round has a recorded result (a bye counts). */
    bool hasResult(int round, const QString &player) const;

    int maxPodCount() const
    {
        return maxPodSize;
    }

    /** The whole event state as JSON, and back: for keeping an event across a restart. */
    QJsonObject toJson() const;
    static PodEvent fromJson(const QJsonObject &json);

    /** How many pods a round of @p count players makes, and their sizes (2..maxPodSize; a lone player is a bye). */
    static QList<int> podSizes(int count, int maxPodSize);

    /** Places @p ordered into pods of @p sizes, backtracking so no pod holds a pair @p may refuses. Empty when no
     *  such arrangement exists (or the search gives up). Pure, for tests. */
    static QList<Pod> arrange(const QStringList &ordered,
                              const QList<int> &sizes,
                              const std::function<bool(const QString &, const QString &)> &may);

private:
    int maxRounds;
    int maxPodSize;
    QStringList names;
    QSet<QString> droppedNames;
    QList<QList<Pod>> rounds;
    QList<PodResult> results; ///< every recorded result, byes included
    QList<int> resultRound;   ///< the round each result belongs to

    int resultIndex(int round, const QString &player) const;
};

} // namespace swiss

#endif
