/** @file hand_count_after_draw_test.cpp
 *  @brief #3109: an effect that counts a hand counts the cards an earlier effect of the same resolve draws into it,
 *         and not the ones it discards (Inscription of Insight, Castle Locthwain). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // Inscription of Insight's shape: the mode that draws comes before the one that counts the target's hand.
    {"inscription", "Name:Test Inscription\nManaCost:3 U\nTypes:Sorcery\n"
                    "A:SP$ Charm | MinCharmNum$ 2 | CharmNum$ 2 | Choices$ DBDraw,DBToken\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 2 | SpellDescription$ Draw two cards.\n"
                    "SVar:DBToken:DB$ Token | ValidTgts$ Player | TokenScript$ u_x_x_illusion | "
                    "TokenOwner$ TargetedPlayer | TokenPower$ Z | TokenToughness$ Z | "
                    "SpellDescription$ Target player creates a token.\n"
                    "SVar:Z:TargetedPlayer$CardsInHand\n"},
    {"study", "Name:Test Study\nManaCost:3 U\nTypes:Sorcery\n"
              "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBToken\n"
              "SVar:DBToken:DB$ Token | ValidTgts$ Player | TokenScript$ u_x_x_illusion | "
              "TokenOwner$ TargetedPlayer | TokenPower$ Z | TokenToughness$ Z\n"
              "SVar:Z:TargetedPlayer$CardsInHand\n"},
    {"mirage", "Name:Test Mirage\nManaCost:3 U\nTypes:Sorcery\n"
               "A:SP$ Token | ValidTgts$ Player | TokenScript$ u_x_x_illusion | "
               "TokenOwner$ TargetedPlayer | TokenPower$ Z | TokenToughness$ Z\n"
               "SVar:Z:TargetedPlayer$CardsInHand\n"},
    // The target draws, then takes damage for their hand.
    {"overload", "Name:Test Overload\nManaCost:3 R\nTypes:Sorcery\n"
                 "A:SP$ Draw | ValidTgts$ Player | NumCards$ 3 | SubAbility$ DBDamage\n"
                 "SVar:DBDamage:DB$ DealDamage | Defined$ Targeted | NumDmg$ Z\n"
                 "SVar:Z:TargetedPlayer$CardsInHand\n"},
    // Castle Locthwain's shape: your own hand.
    {"locthwain", "Name:Test Locthwain\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBLose\n"
                  "SVar:DBLose:DB$ LoseLife | LifeAmount$ X\n"
                  "SVar:X:Count$ValidHand Card.YouOwn\n"},
    // Draw, discard, count: the discarded cards are gone from the hand.
    {"loot", "Name:Test Loot\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBDiscard\n"
             "SVar:DBDiscard:DB$ Discard | NumCards$ 2 | Mode$ TgtChoose | SubAbility$ DBLose\n"
             "SVar:DBLose:DB$ LoseLife | LifeAmount$ X\n"
             "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"wheel", "Name:Test Wheel\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ Discard | Mode$ Hand | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 3 | SubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | LifeAmount$ X\n"
              "SVar:X:Count$ValidHand Card.YouOwn\n"},
    // The same card is not counted in the library as well.
    {"census", "Name:Test Census\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"
               "SVar:X:Count$ValidHand,Library Card.YouOwn\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Inscription", "Test Study", "Test Mirage", "Test Overload", "Test Locthwain",
                             "Test Loot", "Test Wheel", "Test Census"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HandCountAfterDrawTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("u_x_x_illusion", "Name:Illusion Token\nManaCost:no cost\nColors:blue\n"
                                                        "Types:Creature Illusion\nPT:*/*\nOracle:\n");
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Moves every card of @p player's hand back into their library.
    void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
        }
    }

    /// Points @p source's arrow at @p to's player (no card target).
    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    static int handSize(Server_Player *player)
    {
        return int(zone(player, ZoneNames::HAND)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Puts @p name on the stack and leaves @p mine and @p theirs cards in the two hands.
    Server_Card *ready(const QString &name, int mine, int theirs)
    {
        startGame();
        Server_Card *spell = place(players[0], name, ZoneNames::STACK);
        for (int i = 0; i < 2; ++i) {
            emptyHand(players[i]);
            for (int n = 0; n < (i == 0 ? mine : theirs); ++n) {
                place(players[i], "Forest", ZoneNames::HAND);
            }
        }
        return spell;
    }

    /// The P/T of the Illusion token @p player has; empty without one.
    static QString tokenSize(Server_Player *player)
    {
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Illusion Token")) {
                return card->getPT();
            }
        }
        return {};
    }
};

// Inscription of Insight, drawing two before the token mode: the token counts the two drawn cards.
TEST_F(HandCountAfterDrawTest, TokenForYouCountsTheCardsTheModeBeforeItDraws)
{
    Server_Card *spell = ready("Test Inscription", 0, 3);
    spell->setCastModes({QStringLiteral("DBDraw"), QStringLiteral("DBToken")});
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(tokenSize(players[0]), QString("2/2"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0);
    EXPECT_EQ(tokenSize(players[0]), QString());
}

TEST_F(HandCountAfterDrawTest, TokenForAnOpponentCountsTheirHandAfterYourDrawMode)
{
    Server_Card *spell = ready("Test Inscription", 0, 3);
    spell->setCastModes({QStringLiteral("DBDraw"), QStringLiteral("DBToken")});
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(tokenSize(players[1]), QString("3/3"));
    EXPECT_EQ(tokenSize(players[0]), QString());
}

TEST_F(HandCountAfterDrawTest, TokenForYouCountsTheCardsTheStepBeforeItDraws)
{
    Server_Card *spell = ready("Test Study", 1, 3);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenSize(players[0]), QString("3/3"));
}

TEST_F(HandCountAfterDrawTest, TokenWithoutADrawCountsTheHandAsItIs)
{
    Server_Card *spell = ready("Test Mirage", 2, 3);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenSize(players[0]), QString("2/2"));
}

TEST_F(HandCountAfterDrawTest, TokenForAnOpponentWithoutADrawCountsTheirHandAsItIs)
{
    Server_Card *spell = ready("Test Mirage", 2, 3);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenSize(players[1]), QString("3/3"));
}

TEST_F(HandCountAfterDrawTest, DamageCountsTheCardsTheTargetDrewFirst)
{
    Server_Card *spell = ready("Test Overload", 2, 1);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);
    const int before = life(players[1]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), 4);
    EXPECT_EQ(life(players[1]), before - 4);
}

TEST_F(HandCountAfterDrawTest, YourOwnHandCountsTheCardYouDrewFirst)
{
    Server_Card *spell = ready("Test Locthwain", 2, 0);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 3);
    EXPECT_EQ(life(players[0]), before - 3);
}

TEST_F(HandCountAfterDrawTest, CardsDiscardedInBetweenAreNotCounted)
{
    Server_Card *spell = ready("Test Loot", 0, 0); // the two drawn cards are all there is to discard
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(HandCountAfterDrawTest, ADiscardedHandIsReplacedByTheCardsDrawn)
{
    Server_Card *spell = ready("Test Wheel", 5, 0);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 3);
    EXPECT_EQ(life(players[0]), before - 3);
}

TEST_F(HandCountAfterDrawTest, ADrawnCardIsCountedOnceAcrossHandAndLibrary)
{
    Server_Card *spell = ready("Test Census", 1, 0);
    const int cards = handSize(players[0]) + int(zone(players[0], ZoneNames::DECK)->getCards().size());
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + cards);
}

} // namespace
