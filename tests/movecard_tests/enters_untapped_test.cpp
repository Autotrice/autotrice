/** @file enters_untapped_test.cpp
 *  @brief F2-6 ENTERS-UNTAPPED: "enter untapped" lines win over every "enter tapped" line (MTG 616.1: the affected
 * permanent's controller orders them, tapped first). Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"token", "Name:Test Token\nManaCost:no cost\nTypes:Creature Bear\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"tapland", "Name:Test Tapland\nManaCost:no cost\nTypes:Land\n"
                "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
                "ReplacementResult$ Updated\n"
                "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True\n"},
    {"vivid", "Name:Test Vivid\nManaCost:no cost\nTypes:Land\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
              "ReplacementResult$ Updated\n"
              "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBAddCounter\n"
              "SVar:DBAddCounter:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ CHARGE | CounterNum$ 2\n"},
    {"shock", "Name:Test Shock\nManaCost:no cost\nTypes:Land\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
              "ReplacementResult$ Updated | Description$ As CARDNAME enters, you may pay 2 life.\n"
              "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"untapper", "Name:Test Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                 "R:Event$ Moved | ValidCard$ Land.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
                 "ReplacementResult$ Updated | ActiveZones$ Battlefield | Description$ Lands you control enter "
                 "untapped.\n"
                 "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"creatureuntapper", "Name:Test Creature Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                         "R:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
                         "ReplaceWith$ ETBUntapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                         "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"oppuntapper", "Name:Test Opp Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                    "R:Event$ Moved | ValidCard$ Land.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
                    "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                    "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"kismet", "Name:Test Kismet\nManaCost:3 W\nTypes:Enchantment\n"
               "R:Event$ Moved | ValidCard$ Land.OppCtrl,Creature.OppCtrl | Destination$ Battlefield | "
               "ReplaceWith$ ETBTapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"archelos", "Name:Test Archelos\nManaCost:1 B G U\nTypes:Creature Turtle\nPT:2/4\n"
                 "R:Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | IsPresent$ Card.Self+untapped | "
                 "ReplaceWith$ ETBUntapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                 "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"opaque", "Name:Test Opaque\nManaCost:1 B G U\nTypes:Creature Turtle\nPT:2/4\n"
               "R:Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | IsPresent$ Card.Self+flipped | "
               "ReplaceWith$ ETBUntapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Tapland", "Test Tapland", "Test Vivid",
                             "Test Shock", "Test Untapper", "Test Opp Untapper", "Test Creature Untapper",
                             "Test Kismet", "Test Archelos", "Test Opaque"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EntersUntappedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from hand or library onto the battlefield. With @p endCommand false the
    /// move stays part of the command in progress, so the next put enters simultaneously with it.
    Server_Card *put(Server_Player *player, const QString &name, bool endCommand = true)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    if (endCommand) {
                        game->applyEnterReplacements(ges);
                        game->clearTriggerEvents(); // the command ends: later moves are not simultaneous with it
                    }
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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
};

} // namespace

TEST_F(EntersUntappedTest, TaplandEntersUntapped)
{
    startGame();
    EXPECT_TRUE(put(players[0], "Test Tapland")->getTapped()); // control: nothing says untapped yet
    put(players[0], "Test Untapper");
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
    EXPECT_FALSE(put(players[0], "Forest")->getTapped());
}

TEST_F(EntersUntappedTest, TheUntappedLineAppliesToLandsOnly)
{
    startGame();
    put(players[0], "Test Untapper");
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_FALSE(bear->getTapped()); // nothing taps it either
    put(players[1], "Test Kismet");
    EXPECT_TRUE(put(players[0], "Test Bear")->getTapped()); // Kismet taps it
}

TEST_F(EntersUntappedTest, KismetLosesToUntapped)
{
    startGame();
    put(players[1], "Test Kismet"); // player 0's lands and creatures enter tapped
    EXPECT_TRUE(put(players[0], "Forest")->getTapped());
    put(players[0], "Test Untapper");
    EXPECT_FALSE(put(players[0], "Forest")->getTapped());
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
    EXPECT_TRUE(put(players[0], "Test Bear")->getTapped()); // the untapped line covers lands only
}

TEST_F(EntersUntappedTest, AnOpponentsUntappedLineStillWinsForTheAffectedPlayer)
{
    startGame();
    put(players[1], "Test Opp Untapper"); // lands its opponents control enter untapped
    put(players[1], "Test Kismet");
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
    EXPECT_FALSE(put(players[0], "Forest")->getTapped());
    EXPECT_TRUE(put(players[0], "Test Bear")->getTapped());
}

TEST_F(EntersUntappedTest, AnOpponentsYouCtrlLineDoesNotCoverMyLands)
{
    startGame();
    put(players[1], "Test Untapper"); // lands player 1 controls only
    EXPECT_TRUE(put(players[0], "Test Tapland")->getTapped());
    EXPECT_FALSE(put(players[1], "Test Tapland")->getTapped());
}

TEST_F(EntersUntappedTest, TheLineIsGoneOnceItsHolderLeaves)
{
    startGame();
    Server_Card *line = put(players[0], "Test Untapper");
    CardToMove move;
    move.set_card_id(line->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(put(players[0], "Test Tapland")->getTapped());
}

TEST_F(EntersUntappedTest, TheTappedLinesOtherEffectsStillHappen)
{
    startGame();
    put(players[0], "Test Untapper");
    Server_Card *vivid = put(players[0], "Test Vivid");
    EXPECT_FALSE(vivid->getTapped());
    EXPECT_EQ(vivid->getCounter(vivid->counterIdForType("CHARGE")), 2);
}

TEST_F(EntersUntappedTest, PayLifeLandDoesNotAsk)
{
    startGame();
    put(players[0], "Test Untapper");
    Server_Card *shock = put(players[0], "Test Shock");
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40); // nothing was paid, so there is nothing to undo
}

TEST_F(EntersUntappedTest, PayLifeLandStillAsksWithoutTheUntappedLine)
{
    startGame();
    Server_Card *shock = put(players[0], "Test Shock");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->enterTapUnlessLife, 2);
    EXPECT_FALSE(shock->getTapped());
}

TEST_F(EntersUntappedTest, AnUnreadableConditionStaysManual)
{
    startGame();
    // The untapped line depends on `IsPresent$ Card.Self+flipped`: parseEntersTappedLine only reads +tapped /
    // +untapped.
    const auto lookup = server.library.find(QStringLiteral("Test Opaque"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    EXPECT_EQ(rules::ReplacementSpec::parse(face, face.replacements.first()).kind, rules::ReplacementSpec::Unsupported);
    put(players[0], "Test Opaque");
    // The server can't tell whether the land would be untapped, so it neither taps it nor asks.
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
    put(players[0], "Test Untapper");
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
}

TEST_F(EntersUntappedTest, AnotherPermanentsTapIsLeftAloneAndRecordedOnce)
{
    startGame();
    put(players[0], "Test Opaque"); // unreadable untapped line
    put(players[1], "Test Kismet"); // would tap player 0's lands and creatures
    Server_Card *land = put(players[0], "Forest");
    EXPECT_FALSE(land->getTapped());
    int hits = 0;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("refused:enters-untapped") && gap.card == land->getName()) {
            hits += gap.count;
        }
    }
    EXPECT_EQ(hits, 1);
}

TEST_F(EntersUntappedTest, ASupportedSelfUntappedConditionOverridesAnotherPermanentsTap)
{
    startGame();
    put(players[0], "Test Archelos"); // `IsPresent$ Card.Self+untapped` is a supported holder-state condition
    put(players[1], "Test Kismet");   // would tap player 0's lands and creatures
    Server_Card *land = put(players[0], "Forest");
    EXPECT_FALSE(land->getTapped());
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        EXPECT_NE(gap.code, QLatin1String("refused:enters-untapped")) << "nothing is left to do by hand";
    }
}

TEST_F(EntersUntappedTest, ATokenUnderATappedLineAndAnUntappedLineEntersUntapped)
{
    startGame();
    put(players[1], "Test Kismet"); // player 0's creatures enter tapped
    ResponseContainer rc(0);
    auto makeToken = [&]() {
        GameEventStorage ges;
        Command_CreateToken token;
        token.set_zone(ZoneNames::TABLE);
        token.set_card_name("Test Token");
        token.set_pt("1/1");
        EXPECT_EQ(players[0]->cmdCreateToken(token, rc, ges), Response::RespOk);
        Server_Card *made = zone(players[0], ZoneNames::TABLE)->getCards().last();
        game->noteEntered(made); // what a resolving effect does for each token it creates (TOKEN-ETB)
        game->applyEnterReplacements(ges);
        game->clearTriggerEvents();
        return made;
    };
    EXPECT_TRUE(makeToken()->getTapped()); // control: the tapped line reaches tokens
    put(players[0], "Test Creature Untapper");
    EXPECT_FALSE(makeToken()->getTapped());
}

TEST_F(EntersUntappedTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    put(players[0], "Test Untapper");
    EXPECT_FALSE(put(players[0], "Test Tapland")->getTapped());
}

TEST_F(EntersUntappedTest, TheUntappedLineParses)
{
    startGame();
    const auto lookup = server.library.find(QStringLiteral("Test Untapper"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    EXPECT_EQ(rules::ReplacementSpec::parse(face, face.replacements.first()).kind,
              rules::ReplacementSpec::EntersUntappedLine);
}
