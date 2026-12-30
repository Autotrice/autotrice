/** @file hiddenkeyword_test.cpp
 *  @brief Continuous AddHiddenKeyword$: Continuous AddHiddenKeyword$
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"paradise", "Name:Test Paradise\nManaCost:no cost\nTypes:Land\n"
                 "A:AB$ Mana | Cost$ T | Produced$ Any | SpellDescription$ Add one mana of any color. | SubAbility$ "
                 "DBReturn\n"
                 "SVar:DBReturn:DB$ Pump | Defined$ Self | KW$ HIDDEN During your next untap step, as you untap your "
                 "permanents, return CARDNAME to its owner's hand. | Duration$ Permanent\n"},
    {"errant", "Name:Test Errant\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
               "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 3 | AddHiddenKeyword$ "
               "CARDNAME can only attack alone. | Description$ x\n"},
    {"gift", "Name:Test Gift\nManaCost:4\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 1 | AddToughness$ 1 | "
             "AddHiddenKeyword$ All creatures able to block CARDNAME do so. | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 4 == 3   ? "Test Paradise"
                     : i % 3 == 1 ? "Test Errant"
                     : i % 3 == 2 ? "Test Gift"
                                  : "Test Bear",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HiddenkeywordTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    ResponseContainer rc{0};

    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(aura->getZone()->getName().toStdString());
        cmd->set_card_id(aura->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ASSERT_EQ(aura->getParentCard(), host);
    }

    QStringList issues(const QList<CombatAttack> &attacks)
    {
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, attacks, true)) {
            result.append(issue.reason);
        }
        return result;
    }

    static CombatAttack attackOf(const Server_Card *attacker, int attackerPlayer, int defender)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayer;
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = defender;
        return attack;
    }

    static int mentions(const QStringList &list, const QString &text)
    {
        int n = 0;
        for (const QString &entry : list) {
            n += entry.contains(text) ? 1 : 0;
        }
        return n;
    }
};

TEST_F(HiddenkeywordTest, OnlyAttackAloneBarsTheSecondAttacker)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    EXPECT_TRUE(issues({attackOf(host, 0, 1), attackOf(other, 0, 1)}).isEmpty());
    attach(players[0], put(players[0], "Test Errant"), host);
    EXPECT_TRUE(issues({attackOf(host, 0, 1)}).isEmpty()) << "alone is fine";
    const QStringList both = issues({attackOf(host, 0, 1), attackOf(other, 0, 1)});
    EXPECT_EQ(mentions(both, "can only attack alone"), 1) << both.join("|").toStdString();
    EXPECT_TRUE(issues({attackOf(other, 0, 1)}).isEmpty());
}

TEST_F(HiddenkeywordTest, AllMustBlockBesideAdditivePt)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    attach(players[0], put(players[0], "Test Gift"), host);
    EXPECT_EQ(mentions(issues({attackOf(host, 0, 1)}), "must block"), 2);
}

TEST_F(HiddenkeywordTest, AutomationOffAppliesNothing)
{
    startGame(false, false);
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    attach(players[0], put(players[0], "Test Errant"), host);
    EXPECT_TRUE(issues({attackOf(host, 0, 1), attackOf(other, 0, 1)}).isEmpty());
}

class ReturnAtUntapTest : public HiddenkeywordTest
{
protected:
    Response::ResponseCode tap(Server_Player *p, Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.add_choice("G");
        ResponseContainer tapRc(0);
        GameEventStorage tapGes;
        return p->cmdTapForMana(cmd, tapRc, tapGes);
    }
    void toTurnOf(int playerId)
    {
        for (int i = 0; i < 6 && game->getActivePlayer() != playerId; ++i) {
            game->nextTurn();
        }
        ASSERT_EQ(game->getActivePlayer(), playerId);
    }
};

TEST_F(ReturnAtUntapTest, TappedLandReturnsToHandAtItsControllersNextUntapStep)
{
    startGame();
    toTurnOf(0);
    Server_Card *land = put(players[0], "Test Paradise");
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(tap(players[0], land), Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_TRUE(land->getReturnAtUntap());
    const int id = land->getId();
    game->nextTurn(); // an opponent's untap step does not fire it
    ASSERT_NE(game->getActivePlayer(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), land);
    EXPECT_TRUE(land->getReturnAtUntap());
    toTurnOf(0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr) << "left the battlefield";
    bool inHand = false;
    for (const Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        inHand = inHand || c->getName() == "Test Paradise";
    }
    EXPECT_TRUE(inHand);
}

TEST_F(ReturnAtUntapTest, ALandAnotherPlayerOwnsReturnsToThatPlayersHand)
{
    startGame();
    toTurnOf(1);
    Server_Card *land = put(players[1], "Test Paradise");
    ASSERT_NE(land, nullptr);
    land->setAnnotation(QStringLiteral("Owner: A"));
    ASSERT_EQ(tap(players[1], land), Response::RespOk);
    ASSERT_TRUE(land->getReturnAtUntap());
    const int id = land->getId();
    const auto inHand = [&](Server_Player *player) {
        int n = 0;
        for (const Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            n += c->getName() == "Test Paradise" ? 1 : 0;
        }
        return n;
    };
    game->nextTurn();
    toTurnOf(0);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(id), land) << "the owner's untap step does not fire it";
    const int ownersBefore = inHand(players[0]);
    const int controllersBefore = inHand(players[1]);
    toTurnOf(1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(id), nullptr) << "left the battlefield";
    EXPECT_EQ(inHand(players[0]), ownersBefore + 1);
    EXPECT_EQ(inHand(players[1]), controllersBefore);
}

TEST_F(ReturnAtUntapTest, ALandThatIsStillPhasedOutStaysAndKeepsItsMark)
{
    startGame();
    toTurnOf(0);
    Server_Card *land = put(players[0], "Test Paradise");
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(tap(players[0], land), Response::RespOk);
    const int id = land->getId();
    land->setPhasedOut(true);
    land->setPhasedOutHeld(true); // an effect holds it out: the untap step doesn't phase it in
    game->nextTurn();
    toTurnOf(0);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), land) << "phased out, so it doesn't exist (CR 702.26)";
    EXPECT_TRUE(land->getPhasedOut());
    EXPECT_TRUE(land->getReturnAtUntap());
    land->setPhasedOut(false);
    game->nextTurn();
    toTurnOf(0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr) << "back in play, it returns";
}

TEST_F(ReturnAtUntapTest, UndoOfTheTurnChangePutsTheLandBackWithItsMark)
{
    startGame();
    toTurnOf(0);
    Server_Card *land = put(players[0], "Test Paradise");
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(tap(players[0], land), Response::RespOk);
    const int id = land->getId();
    toTurnOf(2);
    const auto passTurn = [&] {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer passRc(0);
        GameEventStorage ges;
        return players[2]->processGameCommand(command, passRc, ges);
    };
    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);

    int turnEntry = -1;
    for (int i = 0; i < game->resolveRecordCount(); ++i) {
        if (game->resolveRecordAt(i).spellName == QLatin1String("Next turn")) {
            turnEntry = game->resolveRecordAt(i).id;
        }
    }
    ASSERT_GE(turnEntry, 0);
    Command_UndoResolve undo;
    undo.set_to_record_id(turnEntry);
    ResponseContainer undoRc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[2]->cmdUndoResolve(undo, undoRc, undoGes), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), 2);
    const Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCard(id);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getTapped());
    EXPECT_TRUE(back->getReturnAtUntap());

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr) << "the same turn change returns it again";
}

TEST_F(ReturnAtUntapTest, MarkIsGoneAfterTheLandLeftAndCameBack)
{
    startGame();
    toTurnOf(0);
    Server_Card *land = put(players[0], "Test Paradise");
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(tap(players[0], land), Response::RespOk);
    CardToMove move;
    move.set_card_id(land->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    Server_Card *again = put(players[0], "Test Paradise");
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(again->getReturnAtUntap());
    toTurnOf(1);
    toTurnOf(0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(again->getId()), again);
}

} // namespace
