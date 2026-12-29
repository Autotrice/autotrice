/** @file library_position_n_test.cpp
 *  @brief CHANGEZONE-V7: `LibraryPosition$ N` (N >= 1) on a targeted battlefield-to-library ChangeZone: the card lands
 * N cards down in its owner's library, a too-large N puts it on the bottom, undo takes it back, and an X form stays
 * manual.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"push1",
     "Name:Test Push One\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 1 "
     "| SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"push2",
     "Name:Test Push Two\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 2\n"},
    {"push99",
     "Name:Test Push Far\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 99\n"},
    {"pushx",
     "Name:Test Push X\nManaCost:1 U\nTypes:Instant\nSVar:X:Count$xPaid\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | LibraryPosition$ X\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Push One", "Test Push Two", "Test Push Far", "Test Push X", "Test Bear", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LibraryPositionNTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }
};

} // namespace

namespace
{
QStringList names(Server_Player *player)
{
    QStringList out;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        out.append(card->getName());
    }
    return out;
}
} // namespace

TEST_F(LibraryPositionNTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base =
        QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | ValidTgts$ Creature | ");
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("LibraryPosition$ 1"))), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("LibraryPosition$ 2"))), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("LibraryPosition$ X"))).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + QStringLiteral("LibraryPosition$ -2"))).isEmpty());
}

TEST_F(LibraryPositionNTest, PositionOneIsSecondFromTheTopAndTheLifeGainResolves)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    QStringList expected = names(players[1]);
    expected.insert(1, QStringLiteral("Test Zombie"));
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push One"), victim), Response::RespOk);
    EXPECT_EQ(names(players[1]), expected);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().at(1)->getName(), QLatin1String("Test Zombie"));
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3);
}

TEST_F(LibraryPositionNTest, PositionTwoIsThirdFromTheTop)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    QStringList expected = names(players[1]);
    expected.insert(2, QStringLiteral("Test Zombie"));
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push Two"), victim), Response::RespOk);
    EXPECT_EQ(names(players[1]), expected);
}

TEST_F(LibraryPositionNTest, ALargerPositionThanTheLibraryPutsTheCardOnTheBottom)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    Server_CardZone *library = players[1]->getZones().value(ZoneNames::DECK);
    ASSERT_LT(library->getCards().size(), 99) << "the test needs a library shorter than the position";
    QStringList expected = names(players[1]);
    expected.append(QStringLiteral("Test Zombie"));
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push Far"), victim), Response::RespOk);
    EXPECT_EQ(names(players[1]), expected);
}

TEST_F(LibraryPositionNTest, TheCardGoesIntoItsOwnersLibraryNotTheCastersOrController)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    QStringList expected = names(players[1]);
    expected.insert(1, QStringLiteral("Test Zombie"));
    const QStringList casterLibrary = names(players[0]);
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push One"), victim), Response::RespOk);
    EXPECT_EQ(names(players[1]), expected);
    EXPECT_EQ(names(players[0]).size(), casterLibrary.size() - 1) << "only the spell left the caster's library";
}

TEST_F(LibraryPositionNTest, UndoPutsTheCardBackOnTheBattlefield)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    const QStringList before = names(players[1]);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push Two"), victim), Response::RespOk);
    ASSERT_NE(names(players[1]), before);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1]), before);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(LibraryPositionNTest, UndoAfterAShortLibraryTakesTheCardOffTheBottom)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    const QStringList before = names(players[1]);
    ASSERT_EQ(castAt(players[0], QStringLiteral("Test Push Far"), victim), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1]), before);
}

TEST_F(LibraryPositionNTest, AnXFormIsSupportedAndRefusedWhenXIsUnknown)
{
    startGame();
    Server_Card *victim = enter(players[1], QStringLiteral("Test Zombie"));
    ASSERT_NE(victim, nullptr);
    const QStringList before = names(players[1]);
    const auto lookup = server.library.find(QStringLiteral("Test Push X"));
    ASSERT_TRUE(lookup);
    EXPECT_TRUE(rules::checkSupport(lookup.script->faces[lookup.face]).abilities.first().supported);
    // The card is put on the stack without being cast, so its X is unknown: the server refuses rather than guess.
    (void)castAt(players[0], QStringLiteral("Test Push X"), victim);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1)
        << "nothing was moved by the server";
    EXPECT_EQ(names(players[1]).size(), before.size()) << "the library is unchanged";
}
