/** @file server_draft.h
 *  @brief One draft pod: submitted packs, pick-and-pass rounds and each player's drafted pool.
 *  @ingroup Server
 */
#ifndef SERVER_DRAFT_H
#define SERVER_DRAFT_H

#include <QList>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>

/**
 * A draft pod of up to eight seats. The clients collate their own packs (as they do for a prerelease
 * kit) and submit them; the server only deals them out, takes one card per pick and passes the rest.
 *
 * Seat order is the passing order: a pack passes to the next seat in round 1, the previous seat in
 * round 2, and alternates from there. Every seat picks once per wave, and a wave ends only when all
 * seats have picked, so a pack is never passed mid-wave. Not thread-safe: the event holds its mutex.
 */
class Server_Draft
{
public:
    enum class Status
    {
        Ok,
        Full,
        UnknownPlayer,
        NotStarted,
        AlreadyStarted,
        AlreadySubmitted,
        WrongPhase,
        AlreadyPicked,
        BadIndex,
        BadPacks,
    };

    /// A pod holds at most this many players; a draft event runs as many pods as its lobby needs.
    static constexpr int kMaxSeats = 8;
    /// Pack rounds in one draft (three packs is the usual draft).
    static constexpr int kMaxPacks = 6;
    /// Upper bound on the cards in one submitted pack.
    static constexpr int kMaxPackCards = 60;

    /** @p seats in passing order, each player drafting @p packCount packs. */
    explicit Server_Draft(const QStringList &seats, int packCount = 3);

    const QStringList &seats() const
    {
        return names;
    }
    int packCount() const
    {
        return packsPerPlayer;
    }
    int packSize() const
    {
        return expectedPackSize;
    }

    /** Every seat submitted its packs and the first round is dealt. */
    bool started() const
    {
        return isStarted;
    }
    /** Every pack of every round has been picked. */
    bool complete() const
    {
        return isComplete;
    }
    /** 1-based pack round, 0 before the first round is dealt. */
    int packRound() const
    {
        return round;
    }
    /** 1-based pick within the round (the wave number), 0 before the first round is dealt. */
    int pickNumber() const
    {
        return pickInRound;
    }

    /** The player has submitted their packs. */
    bool hasSubmitted(const QString &player) const;
    /** Seats that have not submitted yet, in seat order. */
    QStringList missingPacks() const;

    /**
     * Stores @p packs for @p player: exactly packCount() non-empty packs of at most kMaxPackCards
     * one-copy cards, every pack of the pod the same size. The first round is dealt once every seat
     * has submitted. @p why explains a BadPacks refusal.
     */
    Status submitPacks(const QString &player, const QList<QList<PrereleasePoolCard>> &packs, QString *why = nullptr);

    /** The pack in front of @p player, empty for an unknown player or before the start. */
    QList<PrereleasePoolCard> currentPack(const QString &player) const;
    /** @p player already picked in this wave and waits for the others. */
    bool hasPickedThisWave(const QString &player) const;
    /** @p player's drafted cards so far. */
    QList<PrereleasePoolCard> pool(const QString &player) const;

    /**
     * Takes card @p cardIndex of @p player's current pack into their pool. Once every seat has
     * picked, the packs pass on and the next wave starts; after the last wave of the last round the
     * draft is complete.
     */
    Status pick(const QString &player, int cardIndex);

private:
    int seatOf(const QString &player) const;
    void dealRound();
    void finishWave();

    const QStringList names;
    const int packsPerPlayer;
    QList<QList<QList<PrereleasePoolCard>>> submitted; ///< per seat, per round, the pack
    QList<bool> hasPack;                               ///< per seat
    QList<QList<PrereleasePoolCard>> current;          ///< per seat, the pack in front of it
    QList<QList<PrereleasePoolCard>> drafted;          ///< per seat
    QList<bool> pickedThisWave;                        ///< per seat
    int expectedPackSize = 0;
    int round = 0;
    int pickInRound = 0;
    int pickedInWave = 0;
    bool isStarted = false;
    bool isComplete = false;
};

#endif
