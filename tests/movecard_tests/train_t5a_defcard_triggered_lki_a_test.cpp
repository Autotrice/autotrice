/** @file train_t5a_defcard_triggered_lki_a_test.cpp
 *  @brief LKI-TRIGGERED: the Triggered<Card/Attacker/Blocker>[LKICopy] forms name the event's object for every
 *         reader: a filtered card form keeps only matching cards, a Blocks trigger hands its blocker over, and a
 *         spell-cast trigger hands its spell over to a ChangeZone from the stack. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    // Put a counter on the blocker of its own Blocks trigger (the event's subject).
    {"watcher", "Name:Test Watcher\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ Blocks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredBlockerLKICopy | CounterType$ P1P1 | "
                "CounterNum$ 1\n"},
    // Put a counter on an entering creature only when it matches the filter after LKICopy.
    {"spider_watcher", "Name:Test Spider Watcher\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                       "TriggerZones$ Battlefield | Execute$ TrigCounter\n"
                       "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredCardLKICopy.Spider | CounterType$ P1P1 | "
                       "CounterNum$ 1\n"},
    // Exile the spell that set its SpellCast trigger off, from the stack.
    {"exiler", "Name:Test Exiler\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
               "Execute$ TrigExile\n"
               "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Origin$ Stack | Destination$ Exile\n"},
    {"attacker", "Name:Test Attacker\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"spider", "Name:Test Spider\nManaCost:1 G\nTypes:Creature Spider\nPT:1/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Watcher", "Test Spider Watcher", "Test Exiler"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Spider", "main");
    }
    deck.addCard("Test Attacker", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5DefcardTriggeredLkiAMoveTest : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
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

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_unconfirm(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

// A Blocks trigger's subject is the blocker: TriggeredBlockerLKICopy names it, and undo takes the counter back.
TEST_F(T5DefcardTriggeredLkiAMoveTest, BlocksTriggerNamesItsBlockerAndUndo)
{
    startGame();
    Server_Card *watcher = place(players[1], "Test Watcher", ZoneNames::TABLE);
    Server_Card *attacker = place(players[0], "Test Attacker", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], attacker, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], watcher, attacker), Response::RespOk);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    const int p1p1 = watcher->counterIdForType(QStringLiteral("P1P1"));
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(p1p1), 1);

    ASSERT_EQ(undoCmd(players[1]), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(p1p1), 0);
}

// The filtered LKICopy form keeps only matching cards: the Spider gets a counter, the Bear does not.
TEST_F(T5DefcardTriggeredLkiAMoveTest, FilteredTriggeredCardKeepsOnlyMatchingCards)
{
    startGame();
    place(players[0], "Test Spider Watcher", ZoneNames::TABLE);
    Server_Card *spider = place(players[0], "Test Spider", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], spider, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(spider->getCounter(spider->counterIdForType(QStringLiteral("P1P1"))), 1);

    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0)
        << "the filter kept the non-Spider out";
}

// A SpellCast trigger's TriggeredCardLKICopy is the spell: ChangeZone exiles it from the stack, undo returns it.
TEST_F(T5DefcardTriggeredLkiAMoveTest, SpellCastTriggerExilesTheSpellAndUndo)
{
    startGame();
    place(players[0], "Test Exiler", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::STACK));
}

} // namespace
