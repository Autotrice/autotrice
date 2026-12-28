/** @file zone_all_multi_origin_test.cpp
 *  @brief ChangeZoneAll naming several origin zones without UseAllOriginZones (t8-216 part 2): one move per origin.
 * Made-up cards in the shape of Cantankerous Keepers, Thought Distortion, Legion's End and Moratorium Stone.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"keepers", "Name:Test Keepers\nManaCost:1 G\nTypes:Sorcery\n"
                "A:SP$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | SubAbility$ DBBack\n"
                "SVar:DBBack:DB$ ChangeZoneAll | ChangeType$ Bear.IsRemembered | Origin$ Graveyard,Exile | "
                "Destination$ Hand | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"distort", "Name:Test Distort\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZoneAll | Origin$ Hand,Graveyard | Destination$ Exile | "
                "ChangeType$ Card.nonCreature+nonLand+TargetedPlayerCtrl\n"},
    {"legion", "Name:Test Legion\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Creature.OppCtrl+cmcLE2 | SubAbility$ DBExileAll\n"
               "SVar:DBExileAll:DB$ ChangeZoneAll | Defined$ TargetedController | ChangeType$ "
               "TargetedCard.Self,Creature.NotDefinedTargeted+sharesNameWith Targeted | Origin$ Battlefield | "
               "Destination$ Exile | SubAbility$ DBChangeZoneAll\n"
               "SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Defined$ TargetedController | ChangeType$ Targeted.sameName "
               "| Origin$ Graveyard,Hand | Destination$ Exile\n"},
    {"stone", "Name:Test Stone\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card.nonLand | "
              "RememberTargets$ True | ForgetOtherTargets$ True | SubAbility$ DBChangeAll\n"
              "SVar:DBChangeAll:DB$ ChangeZoneAll | Origin$ Graveyard,Battlefield | Destination$ Exile | "
              "ChangeType$ Remembered.sameName | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"clock", "Name:Test Clock\nManaCost:2 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Library | ChangeType$ Card.YouOwn | "
              "Shuffle$ True | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 7\n"},
    {"hourglass", "Name:Test Hourglass\nManaCost:2 U\nTypes:Artifact\n"
                  "A:AB$ ChangeZoneAll | Cost$ 0 | Origin$ Graveyard,Hand | Destination$ Library | "
                  "ChangeType$ Card.YouOwn | Shuffle$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 7 | SubAbility$ DBExile\n"
                  "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Keepers", "Test Distort", "Test Legion", "Test Stone", "Test Clock", "Test Hourglass"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Rock", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Golem", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllMultiOriginTest : public ::testing::Test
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
    static Response::ResponseCode
    arrow(Server_Player *player, Server_Card *spell, Server_Player *toPlayer, Server_Card *toCard = nullptr)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(toPlayer->getPlayerId());
        if (toCard) {
            cmd.set_target_zone(toCard->getZone()->getName().toStdString());
            cmd.set_target_card_id(toCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int bearsAmongTop(Server_Player *player, int n)
    {
        int bears = 0;
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::DECK)->getCards();
        for (int i = 0; i < n && i < cards.size(); ++i) {
            bears += cards[i]->getName() == QLatin1String("Test Bear") ? 1 : 0;
        }
        return bears;
    }
};

TEST_F(ZoneAllMultiOriginTest, MilledBearsGoToHandFromTheGraveyardAndNothingElseDoes)
{
    startGame();
    Server_Card *oldBear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Keepers", ZoneNames::STACK);
    const int milledBears = bearsAmongTop(players[0], 3);
    const int hand = count(players[0], ZoneNames::HAND);
    const int bearsInHandBefore = countNamed(players[0], ZoneNames::HAND, "Test Bear");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), bearsInHandBefore + milledBears);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + milledBears);
    // The bear that was already in the graveyard was not milled, so it stays there.
    EXPECT_EQ(oldBear->getZone()->getName(), QString(ZoneNames::GRAVE));
    // The milled non-bears stay in the graveyard (old bear, spell, and the three milled minus the bears).
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1 + 1 + (3 - milledBears));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1);
}

TEST_F(ZoneAllMultiOriginTest, TargetedPlayersNoncreatureNonlandCardsLeaveHandAndGraveyardOnly)
{
    startGame();
    Server_Card *oppRockHand = put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *oppBearHand = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *oppBoltGrave = put(players[1], "Test Bolt", ZoneNames::GRAVE);
    Server_Card *oppGolemGrave = put(players[1], "Test Golem", ZoneNames::GRAVE); // an artifact creature
    Server_Card *oppRockTable = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *myRockHand = put(players[0], "Test Rock", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Distort", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(oppRockHand->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(oppBoltGrave->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(oppBearHand->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(oppGolemGrave->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(oppRockTable->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(myRockHand->getZone()->getName(), QString(ZoneNames::HAND));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(oppRockHand->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(oppBoltGrave->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ZoneAllMultiOriginTest, SameNameCardsLeaveThatPlayersHandAndGraveyardAfterTheBattlefield)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *handBear = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *graveBear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *otherName = put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *mineHand = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Legion", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1], target), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // (The first link's `TargetedCard.Self` word is a single-origin matter outside this slice; the check here is the
    // second link, which names two origins.)
    EXPECT_EQ(twin->getZone()->getName(), QString(ZoneNames::EXILE)) << "twin";
    EXPECT_EQ(handBear->getZone()->getName(), QString(ZoneNames::EXILE)) << "hand";
    EXPECT_EQ(graveBear->getZone()->getName(), QString(ZoneNames::EXILE)) << "grave";
    EXPECT_EQ(otherName->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(mineHand->getZone()->getName(), QString(ZoneNames::HAND));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(twin->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(handBear->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(graveBear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ZoneAllMultiOriginTest, TargetedCardsNameLeavesEveryGraveyardAndTheBattlefield)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *otherGrave = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *table = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *myTable = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *handBear = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *otherName = put(players[1], "Test Rock", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Stone", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1], target), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    for (Server_Card *gone : {target, otherGrave, table, myTable}) {
        EXPECT_EQ(gone->getZone()->getName(), QString(ZoneNames::EXILE));
    }
    EXPECT_EQ(handBear->getZone()->getName(), QString(ZoneNames::HAND)); // only graveyards and the battlefield
    EXPECT_EQ(otherName->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(target->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(table->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(ZoneAllMultiOriginTest, HandAndGraveyardShuffleIntoLibraryWithoutUseAllOriginZonesIsSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Destination$ Library | ";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + "Origin$ Graveyard,Hand | Shuffle$ True")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + "Origin$ Hand,Graveyard,Battlefield | Shuffle$ True")),
              QStringList{});
    // Still refused: no shuffle, repeated or foreign origin zones.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + "Origin$ Graveyard,Hand")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + "Origin$ Hand,Hand | Shuffle$ True")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + "Origin$ Hand,Exile | Shuffle$ True")).isEmpty());
}

TEST_F(ZoneAllMultiOriginTest, SelfExileWithoutRememberChangedIsSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile")),
              QStringList{});
}

TEST_F(ZoneAllMultiOriginTest, HandAndGraveyardGoToTheLibraryThenSevenAreDrawnAndOpponentsAreUntouched)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    for (int i = 0; i < 4; ++i) {
        put(players[0], "Test Rock", ZoneNames::GRAVE);
    }
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Rock", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Clock", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const int grave = count(players[0], ZoneNames::GRAVE);
    const int lib = count(players[0], ZoneNames::DECK);
    const int oppHand = count(players[1], ZoneNames::HAND);
    const int oppGrave = count(players[1], ZoneNames::GRAVE);
    const int oppLib = count(players[1], ZoneNames::DECK);
    ASSERT_GE(hand, 3);
    ASSERT_GE(grave, 4);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 7);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1); // the resolved spell
    EXPECT_EQ(count(players[0], ZoneNames::DECK), lib + hand + grave - 7);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), oppHand);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), oppGrave);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), oppLib);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), lib);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), oppHand);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), oppGrave);
}

TEST_F(ZoneAllMultiOriginTest, PermanentShufflesHandAndGraveyardDrawsSevenThenExilesItself)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    for (int i = 0; i < 4; ++i) {
        put(players[0], "Test Rock", ZoneNames::GRAVE);
    }
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Rock", ZoneNames::GRAVE);
    Server_Card *clock = put(players[0], "Test Hourglass", ZoneNames::TABLE);
    const int oppHand = count(players[1], ZoneNames::HAND);
    const int oppGrave = count(players[1], ZoneNames::GRAVE);
    const int grave = count(players[0], ZoneNames::GRAVE);
    Command_ActivateAbility activation;
    activation.set_card_id(clock->getId());
    activation.set_ability_index(0);
    activation.set_pay_cost(false);
    ResponseContainer activationRc(0);
    GameEventStorage activationGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(activation, activationRc, activationGes), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card;
    }
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(clock->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 7);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), oppHand);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), oppGrave);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(clock->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), 3);
}

} // namespace
