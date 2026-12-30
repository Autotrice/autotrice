#ifndef ABSTRACT_PLAYER_H
#define ABSTRACT_PLAYER_H

#include "libcockatrice/protocol/pb/response.pb.h"
#include "server_abstract_participant.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSharedPointer>
#include <QString>
#include <functional>
#include <libcockatrice/utility/card_ref.h>
#include <qtmetamacros.h>

class CardToMove;
class Server_Card;

/// Marks a stack token as an ability (activated: abilityIndex >= 0; trigger offer: triggerIndex >= 0) of `source`.
/// createTokenCard applies it before the create event goes out.
struct AbilityTokenMark
{
    Server_Card *source = nullptr;
    int abilityIndex = -1;
    int triggerIndex = -1;
    /// R6a: the card that granted the ability, for a token made from a Continuous `AddAbility$` (`OriginalHost`).
    Server_Card *originalHost = nullptr;
    /// A copy of an ability on the stack: the original's offeredSourceZoneChanges (LKI, CR 400.7 / 707.10), kept
    /// instead of the source's count now. -2 = read the source's current count.
    int sourceZoneChanges = -2;
    /// A copy or undo of an ability on the stack: the source's never-reused serial (0 = read from @ref source).
    quintptr sourceSerial = 0;
};
/// What createTokenCard makes a token from: the card ref plus, for a token made from a token script, the script (file
/// name) and the face's type line. Both are set before the create event goes out; a face-down token gets neither.
struct TokenCardRef
{
    QString name;
    QString providerId = QString();
    QString tokenScript = QString();
    QString types = QString();

    TokenCardRef() = default;
    TokenCardRef(QString _name,
                 QString _providerId = QString(),
                 QString _tokenScript = QString(),
                 QString _types = QString())
        : name(std::move(_name)), providerId(std::move(_providerId)), tokenScript(std::move(_tokenScript)),
          types(std::move(_types))
    {
    }
    TokenCardRef(const CardRef &ref) : name(ref.name), providerId(ref.providerId) // NOLINT: a plain card is a ref
    {
    }
};
class DeckList;
class Server_Arrow;
class Server_Card;
class Server_CardZone;
struct MoveCardStruct;
struct BorrowedCast;
class GameEventStorage;
class ServerInfo_User;
class Server_AbstractUserInterface;
class Server_Game;
enum CardAttribute : int;
template <typename T> class QList;

namespace gamestate
{
struct Access;
}

class Server_AbstractPlayer : public Server_AbstractParticipant
{
    Q_OBJECT
    friend struct gamestate::Access; // game_state_snapshot.cpp: whole-state capture and restore
protected:
    void getPlayerProperties(ServerInfo_PlayerProperties &result) override;

private:
    class MoveCardCompareFunctor;

    QMap<int, Server_Arrow *> arrows;
    /// T8-412: the counters the last turn-face-up put on the permanent (getLastFlipCounters), for the undo record.
    QList<std::pair<QString, int>> lastFlipCounters;
    QList<QSharedPointer<BorrowedCast>> borrowedCasts; ///< CAST-OTHERS: what taking such a cast back restores

    /// Names the owner in the annotation of @p card, which just moved to another player: @p recordedOwner if the card
    /// already had one, else the player it came from. A card back with its owner needs none.
    void noteOwner(GameEventStorage &ges,
                   Server_Card *card,
                   const QString &recordedOwner,
                   const Server_CardZone *startzone,
                   const Server_CardZone *targetzone);
    /// CAST-OTHERS: whether @p cmd plays exactly one face-up card from @p startZone, another player's graveyard or
    /// exile, that this player has a play permission for now: a land onto their own battlefield, any other card onto
    /// their own stack. Never with automation off.
    bool isPermittedPlay(const Command_MoveCard &cmd, Server_CardZone *startZone, Server_CardZone *targetZone) const;
    /// CAST-OTHERS: makes the move isPermittedPlay() allowed.
    Response::ResponseCode playBorrowedCard(const Command_MoveCard &cmd,
                                            Server_CardZone *startZone,
                                            Server_CardZone *targetZone,
                                            GameEventStorage &ges);
    /// CAST-OTHERS: the play that @p cmd takes back (the same spell from this player's stack, or the same land from
    /// their battlefield, to the very zone it was played from), this turn, or null.
    QSharedPointer<BorrowedCast> borrowedCastTakenBackBy(const Command_MoveCard &cmd,
                                                         Server_CardZone *startZone,
                                                         const Server_CardZone *targetZone) const;
    /// CAST-OTHERS: returns the card, its payment, the permissions and the effects that remember it, as one unit; a
    /// land play gives the land play back too. Refused, changing nothing, while a later payment, cast or land play has
    /// to be undone first, or once something came of a land play (tapped, changed, a trigger it offered taken up).
    Response::ResponseCode takeBackBorrowedCast(const QSharedPointer<BorrowedCast> &cast,
                                                Server_CardZone *startZone,
                                                Server_CardZone *targetZone,
                                                GameEventStorage &ges);

    void sendCreateTokenEvents(Server_CardZone *zone, Server_Card *card, int xCoord, int yCoord, GameEventStorage &ges);

    /// Validates the preconditions shared by every reveal and resolves the source zone.
    Response::ResponseCode
    resolveRevealZone(const std::string &zoneName, bool hasRecipient, int recipientId, Server_CardZone *&zone);

public:
    /// Builds the private and public reveal events for an already chosen set of cards and enqueues them.
    Response::ResponseCode revealCards(Server_CardZone *zone,
                                       const QList<Server_Card *> &cardsToReveal,
                                       const QList<int> &cardIdsForOthers,
                                       bool hasRecipient,
                                       int recipientId,
                                       bool grantWriteAccess,
                                       GameEventStorage &ges);

protected:
    bool conceded;
    DeckList *deck;
    bool sideboardLocked;
    bool freeformBattlefield = false;
    bool crossOwnerMoves = false; ///< see CrossOwnerMoves
    bool restoringSpell = false;  ///< see RestoringSpell
    /// see EnterControlHonoured
    const Server_Card *enterControlHonouredCard = nullptr;
    QMap<QString, Server_CardZone *> zones;
    bool readyStart;
    int nextCardId;
    AbilityTokenMark nextTokenMark;
    int nextTokenId = -1;
    QList<int> releasedTokenIds; ///< ids of tokens an undo removed, waiting for the redo; read by every token creation

    void revealTopCardIfNeeded(Server_CardZone *zone, GameEventStorage &ges);

public:
    Server_AbstractPlayer(Server_Game *_game,
                          int _playerId,
                          const ServerInfo_User &_userInfo,
                          bool _judge,
                          Server_AbstractUserInterface *_handler);
    ~Server_AbstractPlayer() override;
    void prepareDestroy() override;
    /// Total cards across all of this player's zones. The caller must hold the game's mutex.
    int getCardCount() const;
    const DeckList *getDeckList() const
    {
        return deck;
    }
    bool getSideboardLocked() const
    {
        return sideboardLocked;
    }
    bool getFreeformBattlefield() const
    {
        return freeformBattlefield;
    }
    bool getReadyStart() const
    {
        return readyStart;
    }
    void setReadyStart(bool _readyStart)
    {
        readyStart = _readyStart;
    }
    bool getConceded() const
    {
        return conceded;
    }
    void setConceded(bool _conceded)
    {
        conceded = _conceded;
    }

    const QMap<QString, Server_CardZone *> &getZones() const
    {
        return zones;
    }
    const QMap<int, Server_Arrow *> &getArrows() const
    {
        return arrows;
    }

    int newCardId();

    /// Marks the token the next cmdCreateToken makes (an undo rebuilding an ability token on the stack); consumed
    /// by that command.
    void setNextTokenMark(const AbilityTokenMark &mark)
    {
        nextTokenMark = mark;
    }

    /// The next token createTokenCard makes gets @p id when no card of this player has it (an undo giving a token the
    /// id it had), otherwise a new one. Consumed by that token.
    void setNextTokenId(int id)
    {
        nextTokenId = id;
    }

    /// An undo took the token @p id off the table or stack: the next token this player creates gets the id back when
    /// it is free. Shared by offered triggers/abilities and every other token.
    void releaseTokenId(int id)
    {
        releaseTokenIdsInCreationOrder({id});
    }

    /// An undo hands @p ids back in creation/offered order. Undo runs steps last first, so they go in front of ids
    /// released earlier, keeping the order the redone resolve creates its tokens (and offers) in.
    void releaseTokenIdsInCreationOrder(const QList<int> &ids)
    {
        int at = 0;
        for (int id : ids) {
            if (id < 0 || releasedTokenIds.contains(id)) {
                continue;
            }
            releasedTokenIds.insert(at++, id);
        }
        while (releasedTokenIds.size() > 256) {
            releasedTokenIds.removeLast();
        }
    }

    /// Creates a token in @p zone and sends the events for it. Returns the token, or null when a battlefield token
    /// that would enter under an "enters under an opponent's control" line is refused (CR 614.12: the token has no
    /// planned enter to choose an opponent for). Color and P/T are ignored for a face-down token. @p manualToken is
    /// true for a hand-made token with explicit types, which has no card face to judge.
    Server_Card *createTokenCard(Server_CardZone *zone,
                                 const TokenCardRef &cardRef,
                                 int xCoord,
                                 int yCoord,
                                 const QString &annotation,
                                 bool destroyOnZoneChange,
                                 GameEventStorage &ges,
                                 bool faceDown = false,
                                 const QString &color = QString(),
                                 const QString &pt = QString(),
                                 const AbilityTokenMark &mark = AbilityTokenMark(),
                                 bool manualToken = false,
                                 const std::function<void(Server_Card *)> &beforeInsert = {});

    void addZone(Server_CardZone *zone);
    void addArrow(Server_Arrow *arrow);
    void updateArrowId(int id);
    bool deleteArrow(int arrowId);
    /// Takes the arrow out of this player's list without deleting it (null when there is none), to hand it to another.
    Server_Arrow *takeArrow(int arrowId);

    virtual void setupZones();
    virtual void clearZones();

    /// While alive, moveCard() may also move a card between two players outside the battlefield. Only for server
    /// effects that cast another player's card and send it back to its owner (CR 400.3), and for a client's own
    /// command that plays such a card by permission or takes that cast back (isPermittedPlay).
    class CrossOwnerMoves
    {
    public:
        explicit CrossOwnerMoves(Server_AbstractPlayer *_player) : player(_player), previous(_player->crossOwnerMoves)
        {
            player->crossOwnerMoves = true;
        }
        ~CrossOwnerMoves()
        {
            player->crossOwnerMoves = previous;
        }
        CrossOwnerMoves(const CrossOwnerMoves &) = delete;
        CrossOwnerMoves &operator=(const CrossOwnerMoves &) = delete;

    private:
        Server_AbstractPlayer *player;
        bool previous;
    };

    /// While alive, moveCard() lets this one card, which has an "enters under an opponent's control of your choice"
    /// line, onto the battlefield: the resolving permanent spell has planned that enter (EnterBatch::planPreMove) and
    /// puts the card on the right battlefield itself. Any other card moved by the player meanwhile, and any other move
    /// of such a card, is checked in moveCard() as usual.
    class EnterControlHonoured
    {
    public:
        EnterControlHonoured(Server_AbstractPlayer *_player, const Server_Card *card)
            : player(_player), previous(_player->enterControlHonouredCard)
        {
            player->enterControlHonouredCard = card;
        }
        ~EnterControlHonoured()
        {
            player->enterControlHonouredCard = previous;
        }
        EnterControlHonoured(const EnterControlHonoured &) = delete;
        EnterControlHonoured &operator=(const EnterControlHonoured &) = delete;

    private:
        Server_AbstractPlayer *player;
        const Server_Card *previous;
    };

    /// While alive, a card moved onto the stack is a restore (an undo putting a resolved spell back), not a cast: no
    /// cast count, cast trigger or mode question.
    class RestoringSpell
    {
    public:
        explicit RestoringSpell(Server_AbstractPlayer *_player) : player(_player), previous(_player->restoringSpell)
        {
            player->restoringSpell = true;
        }
        ~RestoringSpell()
        {
            player->restoringSpell = previous;
        }
        RestoringSpell(const RestoringSpell &) = delete;
        RestoringSpell &operator=(const RestoringSpell &) = delete;

    private:
        Server_AbstractPlayer *player;
        bool previous;
    };

    Response::ResponseCode moveCard(GameEventStorage &ges,
                                    Server_CardZone *startzone,
                                    const QList<const CardToMove *> &_cards,
                                    Server_CardZone *targetzone,
                                    int xCoord,
                                    int yCoord,
                                    bool fixFreeSpaces = true,
                                    bool undoingDraw = false,
                                    bool isReversed = false);

    Server_Card *processMoveCard(GameEventStorage &ges,
                                 Server_CardZone *startzone,
                                 Server_CardZone *targetzone,
                                 MoveCardStruct cardStruct,
                                 int xCoord,
                                 int yCoord,
                                 int &xIndex,
                                 bool &revealTopStart,
                                 bool &revealTopTarget,
                                 bool isReversed,
                                 bool undoingDraw,
                                 bool keepsCounters = false,
                                 bool autoPlaceX = false);

    virtual void onCardBeingMoved(GameEventStorage &ges,
                                  const MoveCardStruct &cardStruct,
                                  Server_CardZone *startzone,
                                  Server_CardZone *targetzone,
                                  bool undoingDraw);

    virtual void onCardsMoved(GameEventStorage &ges,
                              const QList<Server_Card *> &movedCards,
                              Server_CardZone *startzone,
                              Server_CardZone *targetzone);

    void unattachCard(GameEventStorage &ges, Server_Card *card);
    /// A manual P/T edit makes the card's P/T a sticky override that the automated P/T leaves alone, until
    /// the player clears it (empty value, or the card's base).
    void markPtOverride(const QString &zoneName, int cardId, const QString &value, const QHash<int, QString> &ptBefore);
    Response::ResponseCode setCardAttrHelper(GameEventStorage &ges,
                                             int targetPlayerId,
                                             const QString &zone,
                                             int cardId,
                                             CardAttribute attribute,
                                             const QString &attrValue,
                                             Server_Card *unzonedCard = nullptr);

    Response::ResponseCode
    cmdConcede(const Command_Concede &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdUnconcede(const Command_Unconcede &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode cmdSetFreeformBattlefield(const Command_SetFreeformBattlefield &cmd,
                                                     ResponseContainer &rc,
                                                     GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetCardPrinting(const Command_SetCardPrinting &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdReadyStart(const Command_ReadyStart &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdRollDie(const Command_RollDie &cmd, ResponseContainer &rc, GameEventStorage &ges) const override;
    virtual Response::ResponseCode
    cmdMoveCard(const Command_MoveCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdFlipCard(const Command_FlipCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    /// T8-412: the counters the last successful turn-face-up put on the permanent; a caller that records an undo
    /// takes them off again with it.
    [[nodiscard]] QList<std::pair<QString, int>> getLastFlipCounters() const
    {
        return lastFlipCounters;
    }
    virtual Response::ResponseCode
    cmdAttachCard(const Command_AttachCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdCreateToken(const Command_CreateToken &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdCreateArrow(const Command_CreateArrow &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdDeleteArrow(const Command_DeleteArrow &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdSetCardAttr(const Command_SetCardAttr &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdSetCardCounter(const Command_SetCardCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdIncCardCounter(const Command_IncCardCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdDumpZone(const Command_DumpZone &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    virtual Response::ResponseCode
    cmdRevealCards(const Command_RevealCards &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdRevealRandomCards(const Command_RevealRandomCards &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode cmdChangeZoneProperties(const Command_ChangeZoneProperties &cmd,
                                                   ResponseContainer &rc,
                                                   GameEventStorage &ges) override;

    void getInfo(ServerInfo_Player *info,
                 Server_AbstractParticipant *playerWhosAsking,
                 bool omniscient,
                 bool withUserInfo) override;
};

#endif
