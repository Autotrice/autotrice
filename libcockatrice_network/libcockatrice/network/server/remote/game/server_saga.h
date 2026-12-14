#ifndef SERVER_SAGA_H
#define SERVER_SAGA_H

#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>

class GameEventStorage;
class QObject;
class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
struct CardFace;
}

/**
 * Saga chapters as offers (SAGA-S2). Everything is generic: a face is a Saga when its script has a supported
 * `K:Chapter` line, and each chapter runs the SVar that line names. Offers are tokens on the Saga controller's stack
 * (resolve to run, move away to decline), with the Saga as their source, and follow the trigger flood caps.
 *
 * - A lore counter that goes up by any route (a hand edit, an effect, the lore offer itself) offers each chapter it
 *   reaches. Counters stay hand-editable.
 * - As a Saga enters (by a move, or put onto the battlefield by a resolve), and at the start of its controller's
 *   precombat main phase (after the draw step), a lore counter is offered while the Saga has fewer lore counters than
 *   chapters. A Read ahead Saga is offered a chapter choice instead on entry (rules::kReadAheadOffer): resolving it
 *   asks which chapter to start on, puts that many lore counters on the Saga, and offers only that chapter.
 * - A final chapter that is offered raises the ChapterTriggered trigger event; when its token resolves, the resolver
 *   raises ChapterResolved (rules/triggers/final_chapter.cpp), which other cards' triggers can key on.
 * - A Saga with its last chapter reached and no chapter of it waiting on the stack gets an advisory notice
 *   (SBA_SAGA_SACRIFICE, from computeAdvisorySbas); the server never sacrifices it.
 *
 * Nothing here runs in a game with automation off.
 */

/// F1-6: what Sagas did in the first part of a resolve that paused, offered once it has finished.
struct HeldSagas
{
    /// A Saga whose lore counters went up. Held with its name: a token may be gone by the time it is offered.
    struct Raised
    {
        QPointer<Server_Card> card;
        QString name;
        int controllerId = -1;
        int was = 0;
        int now = 0;
        int skipBelow = 0; ///< Read ahead: the chapters before the chosen one are skipped
    };
    QList<Raised> raised;
    QList<QPointer<QObject>> readAhead; ///< Read ahead Sagas that entered and still need their chapter choice
};

/// The lore counters of every face-up Saga permanent, taken before a command so offerChapters() can see which went up.
class SagaLoreWatch
{
public:
    explicit SagaLoreWatch(Server_Game *game);
    ~SagaLoreWatch();
    SagaLoreWatch(const SagaLoreWatch &) = delete;
    SagaLoreWatch &operator=(const SagaLoreWatch &) = delete;
    /// Offers every chapter a lore counter reached since the snapshot. Does nothing if nothing went up. @p made
    /// collects the offers' (player id, stack card id), as for offerSagaEntry.
    void offerChapters(GameEventStorage &ges, QList<QPair<int, int>> *made = nullptr);
    /// F1-6: keeps those chapters in @p held instead of offering them.
    void holdChapters(HeldSagas &held);

private:
    QList<HeldSagas::Raised> takeRaised();

    Server_Game *game;
    bool active = false;
    QList<QPair<QPointer<Server_Card>, int>> before;
};

/// Each of @p entered (cards that just entered a battlefield) that is a Saga gets its lore counter as it enters
/// (rule 714.3a: no stack; counter replacements may make it more); the command's SagaLoreWatch then offers the chapter
/// it reaches. A Read ahead Saga is offered its chapter choice instead. When @p made is set, each offer's (player id,
/// stack card id) is appended so a resolve's undo can withdraw it. When @p held is set, the chapter choices are kept
/// there instead of offered.
void offerSagaEntry(Server_Game *game,
                    const QList<QPointer<QObject>> &entered,
                    GameEventStorage &ges,
                    QList<QPair<int, int>> *made = nullptr,
                    HeldSagas *held = nullptr);

/// F1-6: offers what @p held kept, to the players still in the game. @p made as for offerSagaEntry.
void offerHeldSagas(Server_Game *game, const HeldSagas &held, GameEventStorage &ges, QList<QPair<int, int>> *made);

/// Puts a lore counter on each Saga @p turnPlayerId controls, as their precombat main phase begins (rule 714.3b: a
/// turn-based action, no stack), and offers the chapters that reaches (through the open command's SagaLoreWatch
/// when there is one, else here).
void offerSagaDrawLore(Server_Game *game, int turnPlayerId, GameEventStorage &ges);

/// How many chapters @p card has when it is a Saga whose last chapter is reached and none of its chapters is waiting
/// on its controller's stack (it is to be sacrificed); 0 otherwise.
int sagaChaptersAwaitingSacrifice(const Server_Card *card, const rules::CardFace &face, Server_Player *controller);

#endif
