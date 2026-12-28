/** @file molten_impact_test.cpp
 *  @brief The number an Effect is given (`SetChosenNumber$ Excess`) is read by the trigger that Effect hosts (#2605).
 *         Plays Molten Impact from the damage to its next-spell trigger.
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
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    // The real script (forge-gui/res/cardsfolder/m/molten_impact.txt).
    {"impact",
     "Name:Molten Impact\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Select target creature or planeswalker | "
     "NumDmg$ 4 | ExcessSVar$ Excess | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ConditionCheckSVar$ Excess | SetChosenNumber$ Excess | Triggers$ NextSpell | "
     "Duration$ Permanent\n"
     "SVar:NextSpell:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
     "Execute$ TrigDamage | OneOff$ True | TriggerDescription$ When you cast your next instant or sorcery spell, "
     "CARDNAME deals damage equal to the excess to target creature or planeswalker an opponent controls.\n"
     "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Creature.OppCtrl,Planeswalker.OppCtrl | "
     "TgtPrompt$ Select target creature or planeswalker an opponent controls | NumDmg$ X\n"
     "SVar:X:Count$ChosenNumber\n"},
    {"trick", "Name:Test Trick\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"runt", "Name:Test Runt\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R R\nTypes:Creature Giant\nPT:5/5\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Molten Impact", "Test Trick", "Test Runt", "Test Giant"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MoltenImpactTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
                        // The server only knows P/T from the client's card database.
                        static const QMap<QString, QString> pts = {{"Test Runt", "1/1"}, {"Test Giant", "5/5"}};
                        card->setPT(pts.value(name));
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer response(0);
        GameEventStorage ges;
        return player->processGameCommand(command, response, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    static void target(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(from->getId());
        cmd->set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(to->getZone()->getName().toStdString());
        cmd->set_target_card_id(to->getId());
        EXPECT_EQ(run(player, command), Response::RespOk);
    }

    /// Player 0 casts @p name from the hand, as a client does.
    void cast(const QString &name)
    {
        const Server_Card *card = place(players[0], name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ASSERT_EQ(run(players[0], command), Response::RespOk);
    }

    /// Molten Impact deals its 4 damage to @p to.
    void impact(const Server_Card *to)
    {
        const Server_Card *spell = place(players[0], "Molten Impact", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        target(players[0], spell, to);
        ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    }
};

TEST_F(MoltenImpactTest, TheNextSpellDealsTheExcessAndUndoTakesItBack)
{
    startGame();
    impact(place(players[1], "Test Runt", ZoneNames::TABLE)); // 4 damage to a 1/1: 3 excess
    Server_Card *giant = place(players[2], "Test Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing was cast yet";
    ASSERT_NO_FATAL_FAILURE(cast("Test Trick"));
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    target(players[0], mine[0], giant);
    ASSERT_EQ(resolve(players[0], mine[0]), Response::RespOk);
    EXPECT_EQ(giant->getDamage(), 3);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(giant->getDamage(), 0);
}

TEST_F(MoltenImpactTest, OnlyTheNextSpellSetsItOff)
{
    startGame();
    impact(place(players[1], "Test Runt", ZoneNames::TABLE));
    ASSERT_NO_FATAL_FAILURE(cast("Test Trick"));
    ASSERT_NO_FATAL_FAILURE(cast("Test Trick"));
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(MoltenImpactTest, NoExcessMeansNoTrigger)
{
    startGame();
    Server_Card *giant = place(players[1], "Test Giant", ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    impact(giant); // 4 damage to a 5/5
    EXPECT_EQ(giant->getDamage(), 4);
    ASSERT_NO_FATAL_FAILURE(cast("Test Trick"));
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
