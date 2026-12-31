#ifndef ABSTRACT_PARTICIPANT_H
#define ABSTRACT_PARTICIPANT_H

#include "../serverinfo_user_container.h"
#include "server_arrowtarget.h"

#include <QList>
#include <QMutex>
#include <QPair>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/utility/game_role_info.h>
#include <qtmetamacros.h>

class Server_Game;
class Server_AbstractUserInterface;
class ServerInfo_User;
class ServerInfo_Player;
class ServerInfo_PlayerProperties;
class GameEventContainer;
class GameEventStorage;
class ResponseContainer;
class GameCommand;
class Command_KickFromGame;
class Command_LeaveGame;
class Command_GameSay;
class Command_Shuffle;
class Command_Mulligan;
class Command_CommanderParty;
class Command_RollDie;
class Command_DrawCards;
class Command_UndoDraw;
class Command_FlipCard;
class Command_AttachCard;
class Command_CreateToken;
class Command_CreateArrow;
class Command_DeleteArrow;
class Command_SetCardAttr;
class Command_SetCardCounter;
class Command_IncCardCounter;
class Command_ReadyStart;
class Command_Concede;
class Command_Unconcede;
class Command_Judge;
class Command_IncCounter;
class Command_CreateCounter;
class Command_SetCounter;
class Command_DelCounter;
class Command_NextTurn;
class Command_SetActivePhase;
class Command_DumpZone;
class Command_RevealCards;
class Command_RevealRandomCards;
class Command_ReverseTurn;
class Command_MoveCard;
class Command_SetSideboardPlan;
class Command_DeckSelect;
class Command_SetSideboardLock;
class Command_SetDesignation;
class Command_ResolveCard;
class Command_PromptResponse;
class Command_QueryValidTargets;
class Command_QueryCardSupport;
class Command_UndoResolve;
class Command_ActivateAbility;
class Command_TapForMana;
class Command_UndoMana;
class Command_KeepHand;
class Command_KeepHandSize;
class Command_RewindVote;
class Command_SetPhaseStops;
class Command_SetFreeformBattlefield;
class Command_SetCardPrinting;
class Command_PayCost;
class Command_DeclareAttacker;
class Command_DeclareBlocker;
class Command_ConfirmCombat;
class Command_DealCombatDamage;
class Command_ChangeZoneProperties;
class Command_SetPlaymat;
class Command_SetPlayerOrder;
class Command_AddTestPlayer;
class Command_RemoveTestPlayer;

class Server_AbstractParticipant : public Server_ArrowTarget, public ServerInfo_User_Container
{
    Q_OBJECT
protected:
    Server_Game *game;
    Server_AbstractUserInterface *userInterface;
    int pingTime;
    int playerId;
    GameRoleInfo roleInfo;
    /// #2325: the player id of the admin seat that controls this test player, or -1 for a normal seat.
    int testPlayerControllerId = -1;
    /// #2325: the controlling admin's user id, whose saved decks this test player loads.
    int testPlayerDeckOwnerId = -1;
    virtual void getPlayerProperties(ServerInfo_PlayerProperties &result);
    /// OPPONENT-RESOLVES: Command_ResolveCard for a trigger offer on another player's stack. Runs as that player's own
    /// command when serverrules::opponentWhoMayResolve names this one; refused otherwise.
    Response::ResponseCode
    resolveForOpponent(const Command_ResolveCard &cmd, ResponseContainer &rc, GameEventStorage &ges);
    /// Routes @p command to its cmdX handler; processGameCommand wraps this.
    Response::ResponseCode
    dispatchGameCommand(const GameCommand &command, ResponseContainer &rc, GameEventStorage &ges);
    mutable QMutex playerMutex;

public:
    /// #4662: the most game commands one container (or one judge command) may carry. A client sends one command per
    /// selected card at most; more is refused before any of them runs.
    static constexpr int MaxGameCommandsPerContainer = 1000;
    /// #4681: whether @p command changes who sits in the game. Such a command comes from the sender's own seat only:
    /// never through a test player's seat, nor inside a judge command.
    static bool changesSeating(const GameCommand &command);

    Server_AbstractParticipant(Server_Game *_game,
                               int _playerId,
                               const ServerInfo_User &_userInfo,
                               const GameRoleInfo &_roleInfo,
                               Server_AbstractUserInterface *_handler);
    ~Server_AbstractParticipant() override;
    virtual void prepareDestroy()
    {
        removeFromGame();
    }
    void removeFromGame();
    /// #4662: whether this participant still sits in its game. After it leaves (or is kicked) the rest of the
    /// commands it sent with the leave are dropped: its zones are gone.
    bool isSeatedInGame() const;
    Server_AbstractUserInterface *getUserInterface() const
    {
        return userInterface;
    }
    void setUserInterface(Server_AbstractUserInterface *_userInterface);
    void disconnectClient(Server_AbstractUserInterface *expectedUi = nullptr);

    /// Step auto-advance memory: the turn draw was made by hand in the draw step (in the turn whose history epoch this
    /// is) but a trigger, stack item or prompt held the hop to main 1 back. Resolving or declining what waits finishes
    /// it.
    int pendingDrawHopEpoch = -1;

    int getPlayerId() const
    {
        return playerId;
    }
    void setPlayerId(int _playerId)
    {
        playerId = _playerId;
    }
    bool isSpectator() const
    {
        return roleInfo.isSpectator;
    }
    bool isJudge() const
    {
        return roleInfo.isJudge;
    }
    /// #2325: an admin-only test player, a seat with no session of its own.
    bool isTestPlayer() const
    {
        return testPlayerControllerId != -1;
    }
    int getTestPlayerControllerId() const
    {
        return testPlayerControllerId;
    }
    int getTestPlayerDeckOwnerId() const
    {
        return testPlayerDeckOwnerId;
    }
    void markAsTestPlayer(int controllerPlayerId, int deckOwnerUserId)
    {
        testPlayerControllerId = controllerPlayerId;
        testPlayerDeckOwnerId = deckOwnerUserId;
    }
    Server_Game *getGame() const
    {
        return game;
    }
    int getPingTime() const
    {
        return pingTime;
    }
    bool updatePingTime();
    void getProperties(ServerInfo_PlayerProperties &result, bool withUserInfo);

    virtual Response::ResponseCode
    cmdLeaveGame(const Command_LeaveGame &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdKickFromGame(const Command_KickFromGame &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode cmdConcede(const Command_Concede &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdUnconcede(const Command_Unconcede &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode cmdJudge(const Command_Judge &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdReadyStart(const Command_ReadyStart &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDeckSelect(const Command_DeckSelect &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetSideboardPlan(const Command_SetSideboardPlan &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetSideboardLock(const Command_SetSideboardLock &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetDesignation(const Command_SetDesignation &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdCommanderParty(const Command_CommanderParty &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdResolveCard(const Command_ResolveCard &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdQueryValidTargets(const Command_QueryValidTargets &cmd, ResponseContainer &rc, GameEventStorage &ges);
    /// Stateless read-only answer from the card script library; any participant may ask.
    Response::ResponseCode cmdQueryCardSupport(const Command_QueryCardSupport &cmd, ResponseContainer &rc);
    virtual Response::ResponseCode
    cmdUndoResolve(const Command_UndoResolve &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdPromptResponse(const Command_PromptResponse &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDeclareAttacker(const Command_DeclareAttacker &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdConfirmCombat(const Command_ConfirmCombat &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDeclareBlocker(const Command_DeclareBlocker &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdActivateAbility(const Command_ActivateAbility &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdTapForMana(const Command_TapForMana &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetPhaseStops(const Command_SetPhaseStops &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetFreeformBattlefield(const Command_SetFreeformBattlefield &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetCardPrinting(const Command_SetCardPrinting &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdUndoMana(const Command_UndoMana &cmd, ResponseContainer &rc, GameEventStorage &ges);
    /// #2325: seat / remove an admin-only test player (Server_Game::testPlayerCommandAllowed gates both).
    Response::ResponseCode
    cmdAddTestPlayer(const Command_AddTestPlayer &cmd, ResponseContainer &rc, GameEventStorage &ges);
    Response::ResponseCode
    cmdRemoveTestPlayer(const Command_RemoveTestPlayer &cmd, ResponseContainer &rc, GameEventStorage &ges);
    /// UNDO-S4: an answer to (or the withdrawal of) the pending rewind request.
    Response::ResponseCode cmdRewindVote(const Command_RewindVote &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdKeepHand(const Command_KeepHand &cmd, ResponseContainer &rc, GameEventStorage &ges);
    Response::ResponseCode
    cmdKeepHandSize(const Command_KeepHandSize &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual int getManaActionsRecorded() const
    {
        return 0;
    }
    virtual void addOffersToLastMana(const QList<QPair<int, int>> & /*offers*/)
    {
    }
    virtual Response::ResponseCode cmdPayCost(const Command_PayCost &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDealCombatDamage(const Command_DealCombatDamage &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetPlaymat(const Command_SetPlaymat &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode cmdGameSay(const Command_GameSay &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode cmdShuffle(const Command_Shuffle &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdMulligan(const Command_Mulligan &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdRollDie(const Command_RollDie &cmd, ResponseContainer &rc, GameEventStorage &ges) const;
    virtual Response::ResponseCode
    cmdDrawCards(const Command_DrawCards &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdUndoDraw(const Command_UndoDraw &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdMoveCard(const Command_MoveCard &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdFlipCard(const Command_FlipCard &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdAttachCard(const Command_AttachCard &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdCreateToken(const Command_CreateToken &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdCreateArrow(const Command_CreateArrow &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDeleteArrow(const Command_DeleteArrow &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetCardAttr(const Command_SetCardAttr &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetCardCounter(const Command_SetCardCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdIncCardCounter(const Command_IncCardCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdIncCounter(const Command_IncCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdCreateCounter(const Command_CreateCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetCounter(const Command_SetCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDelCounter(const Command_DelCounter &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdNextTurn(const Command_NextTurn &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetActivePhase(const Command_SetActivePhase &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdDumpZone(const Command_DumpZone &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdRevealCards(const Command_RevealCards &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdRevealRandomCards(const Command_RevealRandomCards &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdReverseTurn(const Command_ReverseTurn & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdSetPlayerOrder(const Command_SetPlayerOrder &cmd, ResponseContainer &rc, GameEventStorage &ges);
    virtual Response::ResponseCode
    cmdChangeZoneProperties(const Command_ChangeZoneProperties &cmd, ResponseContainer &rc, GameEventStorage &ges);

    /// Runs one command, offers any triggered abilities, recomputes what the server derives from the board
    /// (Server_Game::recomputeStatics), and flushes derived rules state (the stack order) into the event storage.
    Response::ResponseCode processGameCommand(const GameCommand &command, ResponseContainer &rc, GameEventStorage &ges);
    void sendGameEvent(const GameEventContainer &event);

    virtual void
    getInfo(ServerInfo_Player *info, Server_AbstractParticipant *recipient, bool omniscient, bool withUserInfo);
};

#endif
