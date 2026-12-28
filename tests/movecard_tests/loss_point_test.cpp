/** @file loss_point_test.cpp
 *  @brief #3974: every way to lose the game goes through Server_Game::playerWouldLose: held "would lose" bodies run,
 *         GameLoss CantHappen shields apply per reason, an unreadable replacement is named instead of a plain notice,
 *         and no server source sends a loss notice outside the loss point.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    int count(Event_GameLogNotice::NoticeType type) const
    {
        int n = 0;
        for (const Event_GameLogNotice &notice : all) {
            n += notice.notice_type() == type ? 1 : 0;
        }
        return n;
    }
    QList<Event_GameLogNotice> ofType(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        for (const Event_GameLogNotice &notice : all) {
            if (notice.notice_type() == type) {
                out.append(notice);
            }
        }
        return out;
    }
    QList<Event_GameLogNotice> all;
};

class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Nira, Hellkite Duelist's "the next time you would lose the game this turn" effect.
    {"nira", "Name:Test Nira\nManaCost:1\nTypes:Instant\n"
             "A:SP$ Effect | ReplacementEffects$ LoseReplace | SubAbility$ DBExile\n"
             "SVar:LoseReplace:Event$ GameLoss | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ DrawThree | "
             "Description$ x\n"
             "SVar:DrawThree:DB$ Draw | NumCards$ 3 | SubAbility$ DBSetLife\n"
             "SVar:DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 5 | SubAbility$ ExileEffect\n"
             "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
             "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile\n"},
    {"stunning",
     "Name:Test Stunning Reversal\nManaCost:1\nTypes:Instant\n"
     "A:SP$ Effect | ReplacementEffects$ LoseReplace | SubAbility$ DBExile\n"
     "SVar:LoseReplace:Event$ GameLoss | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ DrawSeven | "
     "Description$ x\n"
     "SVar:DrawSeven:DB$ Draw | NumCards$ 7 | SubAbility$ DBSetLife\n"
     "SVar:DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 1 | SubAbility$ ExileEffect\n"
     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile\n"},
    {"colossus", "Name:Test Colossus\nManaCost:4\nTypes:Creature Giant\nPT:5/5\n"},
    {"lifelink", "Name:Test Lifelink Knight\nManaCost:2 W\nTypes:Creature Knight\nPT:3/3\nK:Lifelink\n"},
    {"drain", "Name:Test Drain\nManaCost:1\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 0\n"},
    {"poison", "Name:Test Poison\nManaCost:1\nTypes:Sorcery\nA:SP$ Poison | Defined$ You | Num$ 10\n"},
    {"cantlose", "Name:Test CantLose\nManaCost:2\nTypes:Artifact\n"
                 "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                 "Description$ You can't lose the game.\n"},
    {"zerolife", "Name:Test ZeroLifeOnly\nManaCost:2\nTypes:Artifact\n"
                 "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | "
                 "ValidLoseReason$ LifeReachedZero | Layer$ CantHappen | "
                 "Description$ You don't lose the game for having 0 or less life.\n"},
    // An applied GameLoss shield the server can't read: it must name the card instead of the plain notice.
    {"unclear", "Name:Test Unclear Shield\nManaCost:2\nTypes:Artifact\n"
                "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                "CheckSVar$ X | SVarCompare$ GE1 | Description$ x\n"
                "SVar:X:Count$ValidBattlefield Creature.YouCtrl\n"},
    // A permanent's own GameLoss body is not one the server runs: it must be named too.
    {"unrunnable", "Name:Test Unrunnable Loss\nManaCost:2\nTypes:Artifact\n"
                   "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body | "
                   "Description$ x\n"
                   "SVar:Body:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Nira", "Test Stunning Reversal", "Test Colossus", "Test Lifelink Knight", "Test Drain", "Test Poison",
          "Test CantLose", "Test ZeroLifeOnly", "Test Unclear Shield", "Test Unrunnable Loss"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LossPointTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    RecordingUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    bool commanderRules = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 3; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        clearNotices();
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (qstrcmp(from, to) == 0) {
                continue;
            }
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *placeOnStack(Server_Player *player, const QString &name)
    {
        return put(player, name, ZoneNames::STACK);
    }

    static Response::ResponseCode resolveCard(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer container(0);
        return player->cmdResolveCard(cmd, container, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer container(0);
        return player->cmdUndoResolve(cmd, container, ges);
    }

    void clearNotices()
    {
        for (auto *ui : uis) {
            ui->all.clear();
        }
    }

    void send(GameEventStorage &ges)
    {
        ges.sendToGame(game);
    }

    void castAndSend(Server_Player *player, const QString &name)
    {
        Server_Card *spell = placeOnStack(player, name);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(player, spell, ges), Response::RespOk);
        send(ges);
    }

    void castNira()
    {
        castAndSend(players[0], QStringLiteral("Test Nira"));
        ASSERT_EQ(heldLossReplacements(players[0]), 1);
        clearNotices();
    }

    void castStunningReversal()
    {
        castAndSend(players[0], QStringLiteral("Test Stunning Reversal"));
        ASSERT_EQ(heldLossReplacements(players[0]), 1);
        clearNotices();
    }

    int heldLossReplacements(Server_Player *player) const
    {
        int n = 0;
        for (const auto &effect : game->getEffectStatics()) {
            if (effect.controllerId == player->getPlayerId() && !effect.replacements.isEmpty()) {
                ++n;
            }
        }
        return n;
    }

    void leaveInLibrary(Server_Player *player, int left)
    {
        GameEventStorage ges;
        const int draw = size(player, ZoneNames::DECK) - left;
        if (draw > 0) {
            ASSERT_EQ(player->drawCards(ges, draw), Response::RespOk);
        }
    }

    int commanderDamageCounterFor(Server_Player *victim)
    {
        Server_Card *commander = nullptr;
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            commander = zone(players[1], from)->getCards().value(0);
            if (commander) {
                break;
            }
        }
        EXPECT_NE(commander, nullptr);
        if (!commander) {
            return -1;
        }
        victim->addCommanderDamageCounter(commander, players[1], nullptr);
        const int id = victim->getCommanderDamageCounterId(commander);
        EXPECT_NE(id, -1);
        return id;
    }

    void dealCommanderDamage(Server_Player *victim)
    {
        const int id = commanderDamageCounterFor(victim);
        GameEventStorage ges;
        victim->changeCounter(id, Server_Player::COMMANDER_DAMAGE_LETHAL, ges);
        send(ges);
    }

    void emptyDraw(Server_Player *player)
    {
        leaveInLibrary(player, 0);
        clearNotices();
        GameEventStorage ges;
        ASSERT_EQ(player->drawCards(ges, 1), Response::RespOk);
        send(ges);
    }

    Server_Card *putCreature(Server_Player *player, const QString &name, const QString &pt)
    {
        Server_Card *card = put(player, name, ZoneNames::TABLE);
        if (card) {
            card->setPT(pt);
        }
        return card;
    }

    void attackWithTwoAndDeal(const QList<Server_Card *> &attackers,
                              Server_Card *blocker = nullptr,
                              Server_Card *blocked = nullptr)
    {
        game->setActivePhase(5); // declare attackers
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(attacker->getId());
            cmd.set_defender_player_id(players[1]->getPlayerId());
            ResponseContainer container(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, container, ges), Response::RespOk);
        }
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::ATTACKERS);
            ResponseContainer container(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, container, ges), Response::RespOk);
        }
        game->setActivePhase(6); // declare blockers
        if (blocker && blocked) {
            Command_DeclareBlocker cmd;
            cmd.set_card_id(blocker->getId());
            cmd.set_attacker_player_id(players[0]->getPlayerId());
            cmd.set_attacker_card_id(blocked->getId());
            ResponseContainer container(0);
            GameEventStorage ges;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, container, ges), Response::RespOk);
        }
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::BLOCKERS);
            ResponseContainer container(0);
            GameEventStorage ges;
            ASSERT_EQ(players[1]->cmdConfirmCombat(cmd, container, ges), Response::RespOk);
        }
        {
            Command_DealCombatDamage cmd;
            ResponseContainer container(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, container, ges), Response::RespOk);
            send(ges);
        }
    }
};

} // namespace

TEST_F(LossPointTest, NiraReplacesZeroLife)
{
    startGame();
    castNira();
    const int hand = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], placeOnStack(players[0], QStringLiteral("Test Drain")), ges), Response::RespOk);
    send(ges);
    EXPECT_EQ(players[0]->getLifeTotal(), 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 3);
    EXPECT_EQ(heldLossReplacements(players[0]), 0) << "the Effect is used up";
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    EXPECT_EQ(uis[1]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
}

TEST_F(LossPointTest, NiraReplacesTenPoison)
{
    startGame();
    castNira();
    const int hand = size(players[0], ZoneNames::HAND);
    castAndSend(players[0], QStringLiteral("Test Poison"));
    ASSERT_EQ(players[0]->getCounters().value(players[0]->getPoisonCounterId())->getCount(), 10);
    EXPECT_EQ(players[0]->getLifeTotal(), 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 3);
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 0);
}

TEST_F(LossPointTest, NiraReplacesAnEmptyLibraryDrawAndThenTheFailedDrawLoses)
{
    startGame();
    castNira();
    emptyDraw(players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), 5);
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
    // Nira's body draws three more from the same empty library: that is a new failed draw (CR 704.5b), and the
    // Effect is already used up, so the player is told about the new loss.
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);
}

TEST_F(LossPointTest, StunningReversalShortDrawCausesANewEmptyLibraryLoss)
{
    startGame();
    castStunningReversal();
    leaveInLibrary(players[0], 2);
    clearNotices();
    {
        GameEventStorage ges;
        players[0]->changeLife(-players[0]->getLifeTotal(), ges);
        send(ges);
    }
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);
}

TEST_F(LossPointTest, HeldBodyReplacesTwoCombatHitsOnce)
{
    startGame();
    castAndSend(players[1], QStringLiteral("Test Stunning Reversal"));
    ASSERT_EQ(heldLossReplacements(players[1]), 1);
    clearNotices();
    {
        GameEventStorage ges;
        players[1]->changeLife(-35, ges);
        send(ges);
    }
    ASSERT_EQ(players[1]->getLifeTotal(), 5);
    const int hand = size(players[1], ZoneNames::HAND);
    Server_Card *first = putCreature(players[0], QStringLiteral("Test Colossus"), QStringLiteral("5/5"));
    Server_Card *second = putCreature(players[0], QStringLiteral("Test Colossus"), QStringLiteral("5/5"));
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    attackWithTwoAndDeal({first, second});
    EXPECT_EQ(players[1]->getLifeTotal(), 1) << "both hits are one event; the body runs once after it";
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand + 7);
    EXPECT_EQ(heldLossReplacements(players[1]), 0);
    EXPECT_EQ(uis[1]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
}

TEST_F(LossPointTest, LifelinkGainInSameCombatDropsZeroLifeReason)
{
    startGame();
    castAndSend(players[1], QStringLiteral("Test Stunning Reversal"));
    ASSERT_EQ(heldLossReplacements(players[1]), 1);
    clearNotices();
    {
        GameEventStorage ges;
        players[1]->changeLife(-35, ges);
        send(ges);
    }
    ASSERT_EQ(players[1]->getLifeTotal(), 5);
    const int hand = size(players[1], ZoneNames::HAND);
    Server_Card *unblocked = putCreature(players[0], QStringLiteral("Test Colossus"), QStringLiteral("5/5"));
    Server_Card *blocked = putCreature(players[0], QStringLiteral("Test Colossus"), QStringLiteral("5/5"));
    Server_Card *blocker = putCreature(players[1], QStringLiteral("Test Lifelink Knight"), QStringLiteral("3/3"));
    ASSERT_NE(unblocked, nullptr);
    ASSERT_NE(blocked, nullptr);
    ASSERT_NE(blocker, nullptr);
    // The unblocked hit takes life to 0; the blocker's lifelink gain in the same damage event takes it back to 3.
    attackWithTwoAndDeal({unblocked, blocked}, blocker, blocked);
    EXPECT_EQ(players[1]->getLifeTotal(), 3);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand) << "no loss, so the held body did not run";
    EXPECT_EQ(heldLossReplacements(players[1]), 1) << "the Effect is still held";
    EXPECT_EQ(uis[1]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
}

TEST_F(LossPointTest, NiraReplacesCommanderHitThatAlsoEmptiesLifeOnce)
{
    commanderRules = true;
    startGame();
    castNira();
    {
        GameEventStorage ges;
        players[0]->changeLife(-39, ges); // 40 -> 1
        send(ges);
    }
    ASSERT_EQ(players[0]->getLifeTotal(), 1);
    const int hand = size(players[0], ZoneNames::HAND);
    dealCommanderDamage(players[0]); // life mirror to -20 and the 21st commander damage in one event
    EXPECT_EQ(players[0]->getLifeTotal(), 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 3);
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL), 0);
}

TEST_F(LossPointTest, NiraReplacesCommanderDamage)
{
    commanderRules = true;
    startGame();
    castNira();
    const int hand = size(players[0], ZoneNames::HAND);
    dealCommanderDamage(players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 3);
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL), 0);
}

TEST_F(LossPointTest, NiraReplacementUndoesAsOneUnit)
{
    startGame();
    castNira();
    Server_Card *drain = placeOnStack(players[0], QStringLiteral("Test Drain"));
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], drain, ges), Response::RespOk);
    send(ges);
    ASSERT_EQ(players[0]->getLifeTotal(), 5);
    ASSERT_EQ(heldLossReplacements(players[0]), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk) << "one undo takes back the body and the Effect";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(heldLossReplacements(players[0]), 1);
}

TEST_F(LossPointTest, CantLoseShieldDropsLifePoisonAndEmptyDrawLosses)
{
    startGame();
    put(players[0], QStringLiteral("Test CantLose"), ZoneNames::TABLE);
    {
        GameEventStorage ges;
        players[0]->changeLife(-players[0]->getLifeTotal(), ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    clearNotices();
    {
        GameEventStorage ges;
        players[0]->changeCounter(players[0]->getPoisonCounterId(), Server_Player::POISON_LETHAL, ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 0);
    clearNotices();
    emptyDraw(players[0]);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 0);
}

TEST_F(LossPointTest, CantLoseShieldDropsCommanderDamageLoss)
{
    commanderRules = true;
    startGame();
    put(players[0], QStringLiteral("Test CantLose"), ZoneNames::TABLE);
    dealCommanderDamage(players[0]);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL), 0);
}

TEST_F(LossPointTest, AZeroLifeOnlyShieldCoversOnlyZeroLife)
{
    startGame();
    put(players[0], QStringLiteral("Test ZeroLifeOnly"), ZoneNames::TABLE);
    {
        GameEventStorage ges;
        players[0]->changeLife(-players[0]->getLifeTotal(), ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0) << "0 life is shielded";
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 0);
    clearNotices();
    {
        GameEventStorage ges;
        players[0]->changeLife(40, ges); // back to 40 for the other routes
        send(ges);
    }
    {
        GameEventStorage ges;
        players[0]->changeCounter(players[0]->getPoisonCounterId(), Server_Player::POISON_LETHAL, ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::POISON_LETHAL), 1) << "a life-only shield does not cover poison";
    clearNotices();
    emptyDraw(players[0]);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1)
        << "a life-only shield does not cover an empty draw";
}

TEST_F(LossPointTest, AZeroLifeOnlyShieldDoesNotCoverCommanderDamage)
{
    commanderRules = true;
    startGame();
    put(players[0], QStringLiteral("Test ZeroLifeOnly"), ZoneNames::TABLE);
    dealCommanderDamage(players[0]);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL), 1);
}

TEST_F(LossPointTest, AnUnreadableShieldNamesTheCardInsteadOfThePlainNotice)
{
    startGame();
    put(players[0], QStringLiteral("Test Unclear Shield"), ZoneNames::TABLE);
    {
        GameEventStorage ges;
        players[0]->changeLife(-players[0]->getLifeTotal(), ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    const QList<Event_GameLogNotice> partial = uis[0]->ofType(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_EQ(partial.first().card_name(), "Test Unclear Shield");
    EXPECT_NE(partial.first().reason().find("may replace"), std::string::npos);
}

TEST_F(LossPointTest, AnUnrunnableLossBodyNamesTheCardInsteadOfThePlainNotice)
{
    startGame();
    put(players[0], QStringLiteral("Test Unrunnable Loss"), ZoneNames::TABLE);
    {
        GameEventStorage ges;
        players[0]->changeLife(-players[0]->getLifeTotal(), ges);
        send(ges);
    }
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::LIFE_LETHAL), 0);
    const QList<Event_GameLogNotice> partial = uis[0]->ofType(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_EQ(partial.first().card_name(), "Test Unrunnable Loss");
}

TEST_F(LossPointTest, OnlyTheLossPointSendsLossNotices)
{
#ifdef COCKATRICE_SOURCE_DIR
    const QString root = QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    const QString root = dir.absolutePath();
#endif
    const QString serverDir = QDir(root).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server"));
    static const QRegularExpression lossNotice(
        QStringLiteral("Event_GameLogNotice::(?:LIFE_LETHAL|POISON_LETHAL|COMMANDER_DAMAGE_LETHAL|"
                       "EMPTY_LIBRARY_DRAW)\\b"));
    QStringList bad;
    int scanned = 0;
    QDirIterator it(serverDir, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        ++scanned;
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
        const QString relative = QDir(root).relativeFilePath(path);
        const bool allowedFile = QFileInfo(path).fileName() == QStringLiteral("server_game.cpp");
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString trimmed = lines.at(i).trimmed();
            if (trimmed.startsWith(QLatin1String("//")) || trimmed.startsWith(QLatin1Char('*')) ||
                trimmed.startsWith(QLatin1String("/*"))) {
                continue;
            }
            if (!lossNotice.match(lines.at(i)).hasMatch()) {
                continue;
            }
            // The one loss point (Server_Game::playerWouldLose) is the only place that names a loss notice type.
            if (!allowedFile) {
                bad << relative + QLatin1Char(':') + QString::number(i + 1) + QStringLiteral(": ") + trimmed;
            }
        }
    }
    EXPECT_GT(scanned, 100);
    EXPECT_TRUE(bad.isEmpty()) << "loss notices sent outside Server_Game::playerWouldLose:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}
