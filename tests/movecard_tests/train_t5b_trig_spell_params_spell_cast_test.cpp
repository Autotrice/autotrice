/** @file train_t5b_trig_spell_params_spell_cast_test.cpp
 *  @brief Spell-shape filters on SpellCast triggers, end to end: `HasXManaCost$` at the cast, and `NoColoredMana$` /
 *         `SnowSpentForCardsColor$` on the paid event the server raises with the spell's spent mana.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_provenance.h>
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
    {"x_watch", "Name:Test X Watch\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | HasXManaCost$ True | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"nocolor_watch", "Name:Test No Color Watch\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | NoColoredMana$ True | "
                      "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"snow_watch", "Name:Test Snow Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | "
                   "SnowSpentForCardsColor$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"each_watch", "Name:Test Each Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                   "ActivatorThisTurnCastEach$ EQ1 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"x_spell", "Name:Test X Spell\nManaCost:X R\nTypes:Sorcery\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"rite", "Name:Test Rite\nManaCost:B\nTypes:Sorcery\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test X Watch", "Test No Color Watch", "Test Snow Watch", "Test Each Watch",
                             "Test X Spell", "Test Bear", "Test Bolt", "Test Rite"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Rite", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrigSpellParamsServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    /// Moves the first card called @p name from the library or hand to @p to.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Draws @p name into player 0's hand and casts it (hand -> stack).
    Server_Card *cast(const QString &name)
    {
        Server_Player *player = players[0];
        Server_Card *card = place(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return card;
    }

    /// Raises the paid event the server raises once a spell's cost is paid, with @p spent as the CostPayer records it,
    /// and offers the triggers it sets off (a command does the same in one go).
    void pay(Server_Card *spell, const QList<int> &spent, const rules::SpentProvenance &provenance = {})
    {
        ASSERT_NE(spell, nullptr);
        spell->setManaSpent(spent);
        spell->setSpentFrom(provenance);
        game->noteSpellCostPaid(spell);
        GameEventStorage ges;
        game->offerTriggers(ges);
        ges.sendToGame(game);
    }

    /// Offered triggers on player 0's stack whose source is called @p name.
    int offers(const QString &name = QString()) const
    {
        int count = 0;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && (name.isEmpty() || card->getName() == name)) {
                ++count;
            }
        }
        return count;
    }
};

} // namespace

TEST_F(TrigSpellParamsServerTest, HasXManaCostOffersOnlyForXSpells)
{
    startGame();
    place(players[0], "Test X Watch", ZoneNames::TABLE);
    cast("Test Bear");
    EXPECT_EQ(offers(), 0) << "no {X} in the bear's cost";
    cast("Test X Spell");
    EXPECT_EQ(offers(), 1) << "{X} in the cost";
}

TEST_F(TrigSpellParamsServerTest, NoColoredManaReadsTheSpentMana)
{
    startGame();
    place(players[0], "Test No Color Watch", ZoneNames::TABLE);
    Server_Card *red = cast("Test Bolt");
    pay(red, {0, 0, 0, 1, 0, 0});
    EXPECT_EQ(offers(), 0) << "one red mana was spent";
    Server_Card *colorless = cast("Test Bolt");
    pay(colorless, {0, 0, 0, 0, 0, 1});
    EXPECT_EQ(offers(), 1) << "colorless mana only";
    Server_Card *manual = cast("Test Bolt");
    ASSERT_NE(manual, nullptr);
    ASSERT_TRUE(manual->getManaSpent().isEmpty());
    pay(manual, manual->getManaSpent()); // empty: a manual cast records nothing
    EXPECT_EQ(offers(), 1) << "a manual cast records nothing: stays manual";
}

TEST_F(TrigSpellParamsServerTest, SnowSpentForCardsColorUsesTheColourOfTheSnowMana)
{
    startGame();
    place(players[0], "Test Snow Watch", ZoneNames::TABLE);
    rules::SpentProvenance greenSnow;
    greenSnow.known = true;
    greenSnow.snowLow[4] = 1; // green
    greenSnow.snowHigh[4] = 1;
    Server_Card *green = cast("Test Bear");
    pay(green, {0, 0, 0, 0, 1, 1}, greenSnow);
    EXPECT_EQ(offers(), 1) << "green snow mana on a green spell";
    rules::SpentProvenance blueSnow;
    blueSnow.known = true;
    blueSnow.snowLow[1] = 1; // blue
    blueSnow.snowHigh[1] = 1;
    Server_Card *blue = cast("Test Bear");
    pay(blue, {0, 1, 0, 0, 1, 0}, blueSnow);
    EXPECT_EQ(offers(), 1) << "snow mana of a colour the spell is not";
}

TEST_F(TrigSpellParamsServerTest, ActivatorThisTurnCastEachCountsAlternativesSeparately)
{
    startGame();
    place(players[0], "Test Each Watch", ZoneNames::TABLE);
    cast("Test Bolt");
    EXPECT_EQ(offers(), 1) << "the first instant";
    cast("Test Bolt");
    EXPECT_EQ(offers(), 1) << "the second instant is not a first of anything";
    cast("Test Rite");
    EXPECT_EQ(offers(), 2) << "the first sorcery";
    cast("Test Bolt");
    EXPECT_EQ(offers(), 2) << "a second instant is not the first sorcery either";
}
