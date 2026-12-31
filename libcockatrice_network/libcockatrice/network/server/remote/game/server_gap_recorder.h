#ifndef SERVER_GAP_RECORDER_H
#define SERVER_GAP_RECORDER_H

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>

class Server_Game;
class Server_AbstractParticipant;
class DeckList;

/**
 * GAP-LOG: a silent, structured record of every place the rules engine could not automate something because it
 * is not implemented. It is separate from the game chat and log: nothing here reaches a player. Each game keeps
 * one aggregate (deduplicated by code + card + ability, with a count) and hands it to a GapSink when the game
 * ends or the server shuts down. Records carry card names (data) and script text, never player names or ids.
 */
namespace gaplog
{

struct GapRecord
{
    QString code;        ///< reason code: `expr:Draw.NumCards`, `valid:unknown`, `refused:resolve`, ...
    QString card;        ///< card name (data)
    QString ability;     ///< the script line or ability involved: `A:1`, `T:0`, `SP`, or the script text
    QString api;         ///< the effect API (`Draw`, `ChangeZone`) when known
    QString detail;      ///< script text or the refusal wording, with the card name replaced by CARDNAME and
                         ///< player names by PLAYER
    QString triggerMode; ///< the trigger mode (`ChangesZone`) when a trigger is involved
    QString site;        ///< which hook recorded it (`resolve`, `activate`, `trigger`, `mana`, `selector`, ...)
    QString deckKey;     ///< stable hash of the decklist of the player whose card hit the gap (no deck name or owner)
    QString playerKey;   ///< pseudonymous player key: HMAC of the user id under a per-server salt; never a name
    int phase = -1;      ///< the game phase when first seen
    int count = 0;
};

/// What a sink receives for one game. @p automation is always true for a report that has records.
struct GapReport
{
    QString gameKey; ///< random per-game id, not the room's game id
    QDateTime started;
    QDateTime ended;
    bool automation = true;
    QString endReason; ///< `live`, `ended`, or `shutdown`
    int players = 0;   ///< how many players were in the game (spectators not counted)
    QList<GapRecord> gaps;
};

/// Where a finished game's aggregate goes. FileGapSink writes JSON; a queue sink can later submit the same
/// report as a new item kind (see the PR body).
class GapSink
{
public:
    virtual ~GapSink() = default;
    virtual void submit(const GapReport &report) = 0;
};

/// One JSON file per game in a directory, written to a temporary file and renamed into place.
class FileGapSink : public GapSink
{
public:
    explicit FileGapSink(const QString &directory) : dir(directory)
    {
    }
    void submit(const GapReport &report) override;
    /// The JSON text of @p report (one object, `gaps` is an array).
    static QByteArray toJson(const GapReport &report);

private:
    QString dir;
};

/// The per-game aggregate. Not thread-safe: used under the game's mutex.
class GapRecorder
{
public:
    /// Most distinct records one game keeps; a pathological script must not grow the aggregate without bound.
    static constexpr int MAX_DISTINCT = 2000;

    GapRecorder();
    void record(const GapRecord &gap);
    /// Total recordings so far (counts repeats); lets a caller see whether a nested hook already recorded.
    /// The number of players in the game, as of the latest recording.
    void setPlayerCount(int count)
    {
        playerCount = count;
    }
    [[nodiscard]] int total() const
    {
        return recorded;
    }
    [[nodiscard]] bool empty() const
    {
        return records.isEmpty();
    }
    /// The aggregate so far, in first-seen order.
    [[nodiscard]] GapReport snapshot() const;
    /// Hands the pending aggregate to @p sink and clears it. When @p reason is `live`, records the emitted keys in
    /// @c flushedIds so repeated hits in the same game are not re-emitted; `ended`/`shutdown` clears @c flushedIds.
    bool flush(GapSink *sink, const QString &reason);

private:
    QString key;
    QDateTime started;
    QList<GapRecord> records;
    QHash<QString, int> index;
    QSet<QString> flushedIds;
    int recorded = 0;
    int playerCount = 0;
};

/// Sorts a refusal at the one recording point: only NotImplemented is a gap; WaitingForPlayer is a normal step for
/// the player and DoNothing is the rules making the action do nothing (neither is refused nor recorded).
enum class RefusalKind
{
    NotImplemented,
    WaitingForPlayer,
    DoNothing,
};

/// Marks the refusal being built in the current resolve as @p kind and hands @p reason back (empty for DoNothing),
/// so a site can write `return gaplog::refusal(RefusalKind::WaitingForPlayer, reason);`.
QString refusal(RefusalKind kind, const QString &reason);
inline QString waitingForPlayer(const QString &reason)
{
    return refusal(RefusalKind::WaitingForPlayer, reason);
}

/// The one entry every fallback site calls. Records nothing unless @p game automates card effects. @p card is a card's
/// name or empty, never a player's; player names in @p detail are replaced here. An empty card is filled from the
/// active GapScope; a record that still has no card is not written (a record without a card cannot be acted on).
void recordGap(const Server_Game *game,
               const QString &code,
               const QString &card,
               const QString &ability = {},
               const QString &api = {},
               const QString &detail = {},
               const QString &site = {},
               const QString &triggerMode = {});

/// The shared handler entry. While a resolve is in progress it notes the refusal's details for the one recording
/// point (ResolveRefusalScope::finish), instead of writing the record itself; outside a resolve it records at once.
void noteResolveGap(const Server_Game *game,
                    const QString &code,
                    const QString &card,
                    const QString &ability = {},
                    const QString &api = {},
                    const QString &detail = {},
                    const QString &site = {},
                    const QString &triggerMode = {});

/// Collects the refusal notes of one resolve and writes them (or the bare refusal) once when the resolve returns.
/// Handlers never write gap records directly.
class ResolveRefusalScope
{
public:
    struct Impl;
    explicit ResolveRefusalScope(const Server_Game *game);
    ~ResolveRefusalScope();
    ResolveRefusalScope(const ResolveRefusalScope &) = delete;
    ResolveRefusalScope &operator=(const ResolveRefusalScope &) = delete;

    void setKind(RefusalKind kind);
    [[nodiscard]] RefusalKind kind() const;
    /// Records the pending notes and, unless the refusal waits for the player / does nothing or a nested rules gap
    /// was already written, records @p refusal itself under @p code and @p site.
    void finish(const QString &refusal,
                const QString &code = QStringLiteral("refused:resolve"),
                const QString &site = QStringLiteral("resolve"));

private:
    Impl *impl;
};

/// B1: records a refusal as a gap and hands @p reason back, so a resolver site can `return refuseResolve(...)`. @p kind
/// is the gap code (`refused:resolve`, `refused:mana`, ...) and @p where the hook tag.
inline QString refuseResolve(const Server_Game *game,
                             const QString &cardName,
                             const QString &api,
                             const QString &reason,
                             const QString &kind = QStringLiteral("refused:resolve"),
                             const QString &where = QStringLiteral("resolve"))
{
    noteResolveGap(game, kind, cardName, {}, api, reason, where);
    return reason;
}

/// B1 companion: the RESOLVE_REFUSED log notice for a card, to hand to Server_Game::enqueueRefusal or
/// GameEventStorage::enqueueGameEvent. Records nothing. A @p cardId below 0 and an empty @p cardName or @p zoneName
/// leave that field unset; @p alwaysNamed sets an empty card name anyway (a hidden card is not named; a trigger with no
/// object has no id).
inline Event_GameLogNotice resolveRefusedNotice(int cardId,
                                                const QString &cardName,
                                                const QString &zoneName,
                                                const QString &reason,
                                                bool alwaysNamed = false)
{
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    if (cardId >= 0) {
        notice.set_card_id(cardId);
    }
    if (alwaysNamed || !cardName.isEmpty()) {
        notice.set_card_name(cardName.toStdString());
    }
    if (!zoneName.isEmpty()) {
        notice.set_zone_name(zoneName.toStdString());
    }
    notice.set_reason(reason.toStdString());
    return notice;
}

/// Reads the per-server salt from @p path, creating it (32 random bytes) when it is missing. Empty when the file
/// cannot be read or written; with no salt, no player key is recorded.
QByteArray loadOrCreateSalt(const QString &path);

/// Pseudonymous key for a user: hex HMAC-SHA256 of @p userId (the name when the id is unset) under @p salt, cut to
/// 16 hex characters. Empty when @p salt is empty.
QString playerKeyFor(const QByteArray &salt, int userId, const QString &fallbackName);

/// Stable key for a decklist: the hash of its cards (main and side), which carries no deck name or owner.
QString deckKeyFor(const DeckList *deck);

/// Records each reason of @p reasons (reason codes from checkSupport) as one gap.
void recordGaps(const Server_Game *game,
                const QStringList &reasons,
                const QString &card,
                const QString &ability,
                const QString &api,
                const QString &site);

/// Shared-point companion of recordGaps for handlers: notes each reason for the current resolve, or records it at
/// once outside a resolve.
void noteResolveGaps(const Server_Game *game,
                     const QStringList &reasons,
                     const QString &card,
                     const QString &ability,
                     const QString &api,
                     const QString &site);

/// Evaluates amounts for a probe that tolerates failure: while one is alive on this thread, the amount
/// evaluator records no `amount:*` gap. Only a failure that leaves work to the player should be recorded.
class QuietProbe
{
public:
    QuietProbe();
    ~QuietProbe();
    QuietProbe(const QuietProbe &) = delete;
    QuietProbe &operator=(const QuietProbe &) = delete;
    static bool active();
};

/// Names the card and ability a command is working on, so gaps reported from rules code (which has no game in
/// reach) are attributed. Nest freely; the innermost scope wins.
class GapScope
{
public:
    /// @p player is the player whose card is being worked on, when known; otherwise recordGap looks for the
    /// player whose decklist holds the card.
    GapScope(const Server_Game *game,
             const QString &card,
             const QString &ability = {},
             const QString &api = {},
             const Server_AbstractParticipant *player = nullptr);
    ~GapScope();
    GapScope(const GapScope &) = delete;
    GapScope &operator=(const GapScope &) = delete;

private:
    struct Impl;
    Impl *impl;
};

} // namespace gaplog

#endif
