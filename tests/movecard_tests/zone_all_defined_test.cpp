/** @file zone_all_defined_test.cpp
 *  @brief ChangeZoneAll into libraries with Shuffle$ True: the support check, who shuffles, the following links and
 *         the refused undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

class LowestRng : public RNG_Abstract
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
    {"mine", "Name:Test Mine\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZoneAll | Defined$ You | ChangeType$ Card | "
             "Origin$ Graveyard | Destination$ Hand\n"},
    {"foes", "Name:Test Foes\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | Defined$ Opponent | ChangeType$ Card | "
             "Origin$ Graveyard | Destination$ Exile\n"},
    {"each", "Name:Test Each\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | Defined$ Player | ChangeType$ Card | "
             "Origin$ Graveyard | Destination$ Library | Shuffle$ True\n"},
    {"nobody", "Name:Test Nobody\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | Defined$ TargetedPlayer | "
               "ChangeType$ Card | Origin$ Graveyard | Destination$ Exile\n"},
    {"sac_tgt", "Name:Test Sac Tgt\nManaCost:1 B\nTypes:Sorcery\nA:SP$ TargetOnly | ValidTgts$ Creature | "
                "SubAbility$ DBSac\nSVar:DBSac:DB$ SacrificeAll | Defined$ Targeted\n"},
    {"sac_rem", "Name:Test Sac Rem\nManaCost:1 B\nTypes:Sorcery\nA:SP$ TargetOnly | ValidTgts$ Creature | "
                "RememberTargets$ True | SubAbility$ DBSac\n"
                "SVar:DBSac:DB$ SacrificeAll | Defined$ Remembered | RememberSacrificed$ True | SubAbility$ DBRet\n"
                "SVar:DBRet:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mine", "Test Foes", "Test Each", "Test Nobody", "Test Sac Tgt", "Test Sac Rem"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllDefinedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static void drawArrow(Server_Player *caster,
                          Server_Card *from,
                          Server_Player *targetPlayer,
                          Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(targetCard->getId());
        } else {
            cmd.set_target_card_id(-1);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ZoneAllDefinedTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Hand";
    for (const char *who : {"You", "Opponent", "Player"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + " | Defined$ " + who)), QStringList{}) << who;
    }
    // Targeted / TriggeredPlayer forms on ChangeZoneAll stay manual until script_support chain visibility is wired.
    for (const char *who : {"Targeted", "TargetedPlayer", "TargetedController", "TriggeredPlayer", "Remembered",
                            "Player.IsRemembered", "TargetedOwner"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + " | Defined$ " + who)).isEmpty()) << who;
    }
}

TEST_F(ZoneAllDefinedTest, SacrificeAllSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *defined : {"Self", "Remembered", "Targeted"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString("SP$ SacrificeAll | Defined$ ") + defined)),
                  QStringList{})
            << defined;
    }
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | RememberSacrificed$ True")),
              QStringList{});
    // automated by #1983: a card ValidTgts$ beside Defined$ Targeted names the same permanent, which is sacrificed.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Creature")),
              QStringList{});
    // A player target (no card to sacrifice) or another RememberSacrificed$ stays manual.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Player")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | RememberSacrificed$ False"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | ValidCards$ Creature | ValidTgts$ Creature"))
                     .isEmpty());
    // automated by #1989: RememberedLKI is the remembered set the shared Defined resolver reads.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ RememberedLKI")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Imprinted")).isEmpty());
}

TEST_F(ZoneAllDefinedTest, TargetedPlayerWithoutTargetMovesNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Nobody", ZoneNames::STACK);
    resolve(players[0], spell); // refused: no earlier link targeted a player, so it is left for the players
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
}

TEST_F(ZoneAllDefinedTest, YouReturnsOnlyOwnGraveyardAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Mine", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ZoneAllDefinedTest, OpponentExilesOpponentGraveyardsOnlyAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Foes", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 1);
}

TEST_F(ZoneAllDefinedTest, PlayerShufflesEveryGraveyardIntoItsLibrary)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Each", ZoneNames::STACK);
    const int deck0 = count(players[0], ZoneNames::DECK);
    const int deck1 = count(players[1], ZoneNames::DECK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck1 + 1);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck0 + 1);
}

TEST_F(ZoneAllDefinedTest, SacrificeAllTargetedAndUndo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sacTgt = put(players[0], "Test Sac Tgt", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(sacTgt, nullptr);
    drawArrow(players[0], sacTgt, players[0], bear);
    ASSERT_EQ(resolve(players[0], sacTgt), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(ZoneAllDefinedTest, SacrificeAllRememberedChainAndUndo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sacRem = put(players[0], "Test Sac Rem", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(sacRem, nullptr);
    const int handBefore = count(players[0], ZoneNames::HAND);
    drawArrow(players[0], sacRem, players[0], bear);
    ASSERT_EQ(resolve(players[0], sacRem), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
}

} // namespace
