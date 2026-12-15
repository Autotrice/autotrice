/** @file mana_exert_chosen_test.cpp
 *  @brief MANA-EXERT: `Exert<1/CARDNAME>` in a mana ability's cost really keeps the permanent tapped through its
 *         controller's next untap step, and undo takes the exert back. MANA-CHOSEN: `DB$ Mana | Produced$ Chosen`
 *         adds mana of the colour the source chose earlier in the same chain. Made-up cards; three players.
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

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/restricted_mana.h>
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
    {"idol", "Name:Test Idol\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T Exert<1/CARDNAME> | Produced$ G | Amount$ 2\n"
             "A:AB$ Mana | Cost$ T | Produced$ G\n"
             "A:AB$ Mana | Cost$ R T Exert<1/CARDNAME/this land> | Produced$ R R | AddsKeywords$ Haste | "
             "AddsKeywordsValid$ Spell.Creature | AddsKeywordsUntil$ UntilEOT\n"
             "A:AB$ Mana | Cost$ Exert<1/CARDNAME> | Produced$ G\n"},
    {"prism", "Name:Test Prism\nManaCost:1\nTypes:Artifact\n"
              "A:AB$ ChooseColor | Cost$ 0 | Defined$ You | Exclude$ white,blue,black,red | SubAbility$ DBMana\n"
              "SVar:DBMana:DB$ Mana | Produced$ Chosen | Amount$ 2\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBBare\n"
              "SVar:DBBare:DB$ Mana | Produced$ Chosen | Amount$ 2\n"
              "A:AB$ ChooseColor | Cost$ 0 | Defined$ You | Exclude$ white,blue,black,red | SubAbility$ DBRestricted\n"
              "SVar:DBRestricted:DB$ Mana | Produced$ Chosen | Amount$ 1 | RestrictValid$ Spell.Creature\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Idol", "Test Idol", "Test Prism"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaExertChosenTest : public ::testing::Test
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
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *card, int ability)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(ability);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(player->getZones().value(ZoneNames::STACK)->getCards().last()->getId());
        ResponseContainer rc2(0);
        return player->cmdResolveCard(resolve, rc2, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(ManaExertChosenTest, ExertAbilityIsSupportedAndKeywordRiderStaysManual)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    const rules::CardFace &face = server.library.find(idol->getName()).script->faces[0];
    EXPECT_TRUE(rules::manaAbilityReasons(face, 0).isEmpty());
    EXPECT_EQ(rules::manaAbilityReasons(face, 2), QStringList{"param:Mana.AddsKeywords"})
        << "the haste rider is not read, so the line stays manual";
    EXPECT_FALSE(rules::manaAbilityReasons(face, 3).isEmpty()) << "an exert without {T} is not read";
}

TEST_F(ManaExertChosenTest, ExertAddsManaTapsExertsAndUndoTakesItBack)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    ASSERT_EQ(tap(players[0], idol, 0), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    EXPECT_TRUE(idol->getTapped());
    EXPECT_TRUE(idol->getExerted());
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(idol->getTapped());
    EXPECT_FALSE(idol->getExerted());
}

TEST_F(ManaExertChosenTest, ExertedPermanentSkipsOnlyItsControllersNextUntapStep)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    Server_Card *mine = put(players[0], "Test Idol", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Idol", ZoneNames::TABLE);
    ASSERT_EQ(tap(players[0], mine, 0), Response::RespOk);
    theirs->setTapped(true);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(mine->getExerted()) << "another player's untap step does not spend the mark";
    EXPECT_FALSE(theirs->getDoesntUntap());
    game->setActivePlayer(players[2]->getPlayerId());
    EXPECT_TRUE(mine->getExerted());
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_FALSE(mine->getExerted()) << "its controller's untap step spent the mark";
    EXPECT_TRUE(mine->getDoesntUntap()) << "and held it tapped";
    EXPECT_TRUE(mine->getTapped());
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_FALSE(mine->getDoesntUntap()) << "released afterwards: only one untap step is skipped";
}

TEST_F(ManaExertChosenTest, RefusalsChangeNothing)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    idol->setTapped(true);
    EXPECT_NE(tap(players[0], idol, 0), Response::RespOk) << "already tapped: the {T} can't be paid";
    EXPECT_FALSE(idol->getExerted());
    EXPECT_EQ(pool(players[0], "g"), 0);
    idol->setTapped(false);
    EXPECT_NE(tap(players[0], idol, 2), Response::RespOk) << "the keyword rider line is manual";
    EXPECT_FALSE(idol->getExerted());
    EXPECT_FALSE(idol->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaExertChosenTest, PlainAbilityDoesNotExert)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    ASSERT_EQ(tap(players[0], idol, 1), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_FALSE(idol->getExerted());
}

TEST_F(ManaExertChosenTest, AlreadyExertedStaysExertedAfterUndo)
{
    startGame();
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    idol->setExerted(true); // exerted earlier (for instance as it attacked)
    ASSERT_EQ(tap(players[0], idol, 0), Response::RespOk);
    EXPECT_TRUE(idol->getExerted());
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(idol->getExerted()) << "undo gives back only what this activation exerted";
    EXPECT_FALSE(idol->getTapped());
}

TEST_F(ManaExertChosenTest, ChosenColourIsReadWhenTheManaIsAddedAndUndoTakesItBack)
{
    startGame();
    Server_Card *prism = put(players[1], "Test Prism", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[1], prism, 0, ges), Response::RespOk);
    EXPECT_EQ(prism->getChosenColor(), QString("Green"));
    EXPECT_EQ(pool(players[1], "g"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[2], "g"), 0);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

TEST_F(ManaExertChosenTest, NothingChosenAddsNothingAndSaysSo)
{
    startGame();
    Server_Card *prism = put(players[0], "Test Prism", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], prism, 1, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_TRUE(hasNotice(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED));
}

TEST_F(ManaExertChosenTest, ChosenManaKeepsItsSpendingRestriction)
{
    startGame();
    Server_Card *prism = put(players[2], "Test Prism", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[2], prism, 2, ges), Response::RespOk);
    EXPECT_EQ(pool(players[2], "g"), 1);
    EXPECT_EQ(players[2]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 1);
    ASSERT_EQ(undoResolve(players[2]), Response::RespOk);
    EXPECT_EQ(pool(players[2], "g"), 0);
    EXPECT_EQ(players[2]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G'))), 0);
}
