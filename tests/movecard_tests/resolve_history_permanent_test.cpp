/** @file resolve_history_permanent_test.cpp
 *  @brief A permanent spell with no enters effect (a vanilla creature, a plain artifact) is recorded in the undo history when it resolves; undo returns it to the stack. The history keeps the 50 most recent records.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};


std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Vanilla", "main");
        deck.addCard("Test Rock", "main");
        deck.addCard("Test Etb", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ResolveHistoryPermanentTest : public ::testing::Test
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
        server.library.addScript("vanilla", "Name:Test Vanilla\nManaCost:1\nTypes:Creature Test\nPT:2/2\n");
        server.library.addScript("etb",
                                 "Name:Test Etb\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                                 "Execute$ TrigDraw | TriggerDescription$ When CARDNAME enters, draw a card.\n"
                                 "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n");
        server.library.addScript("rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    Server_Card *toStack(const QString &name)
    {
        Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    GameCommand resolveCommand(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return command;
    }

    Response::ResponseCode send(const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    int zoneCount(const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : players[0]->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Moves @p spell from player 0's stack to @p targetPlayer's battlefield with the placement @p fill sets.
    template <class Fill> Response::ResponseCode moveToTable(const Server_Card *spell, int targetPlayer, Fill fill)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(0);
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_target_player_id(targetPlayer);
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        CardToMove *card = cmd->mutable_cards_to_move()->add_card();
        card->set_card_id(spell->getId());
        fill(*card);
        return send(command);
    }

    Server_Card *onTable(int player, const QString &name)
    {
        for (Server_Card *card : players[player]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    void undoOnce()
    {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(undo), Response::RespOk);
    }

    void expectRecordedAndUndone(const QString &name)
    {
        Server_Card *spell = toStack(name);
        ASSERT_NE(spell, nullptr);
        ASSERT_FALSE(game->hasResolveHistory());
        ASSERT_EQ(send(resolveCommand(spell)), Response::RespOk);
        EXPECT_EQ(zoneCount(ZoneNames::TABLE, name), 1);
        ASSERT_TRUE(game->hasResolveHistory());
        const ResolveRecord &record = game->lastResolveRecord();
        EXPECT_EQ(record.spellName, name);
        EXPECT_FALSE(record.noSpell); // published as a spell resolution
        EXPECT_FALSE(record.steps.isEmpty());

        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(undo), Response::RespOk);
        EXPECT_EQ(zoneCount(ZoneNames::TABLE, name), 0);
        EXPECT_EQ(zoneCount(ZoneNames::STACK, name), 1); // back on the stack, as for any other spell
        EXPECT_FALSE(game->hasResolveHistory());
    }
};
} // namespace

TEST_F(ResolveHistoryPermanentTest, VanillaCreatureIsRecordedAndUndoneToTheStack)
{
    expectRecordedAndUndone(QStringLiteral("Test Vanilla"));
}

TEST_F(ResolveHistoryPermanentTest, PlainArtifactIsRecordedAndUndoneToTheStack)
{
    expectRecordedAndUndone(QStringLiteral("Test Rock"));
}

TEST_F(ResolveHistoryPermanentTest, DraggingItToTheBattlefieldIsRecordedToo)
{
    Server_Card *spell = toStack(QStringLiteral("Test Vanilla"));
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(0);
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_target_player_id(0);
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
    ASSERT_EQ(send(command), Response::RespOk);
    EXPECT_EQ(zoneCount(ZoneNames::TABLE, QStringLiteral("Test Vanilla")), 1);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("Test Vanilla"));
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(undo), Response::RespOk);
    EXPECT_EQ(zoneCount(ZoneNames::STACK, QStringLiteral("Test Vanilla")), 1);
}

TEST_F(ResolveHistoryPermanentTest, HistoryKeepsTheFiftyMostRecent)
{
    for (int i = 0; i < 60; ++i) {
        ResolveRecord record;
        record.spellName = QStringLiteral("Spell %1").arg(i);
        record.casterPlayerId = 0;
        game->pushResolveRecord(record);
    }
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("Spell 59"));
    int kept = 0;
    while (game->hasResolveHistory()) {
        game->popResolveRecord();
        ++kept;
    }
    EXPECT_EQ(kept, 50);
}

TEST_F(ResolveHistoryPermanentTest, MoveOntoAnOpponentsBattlefieldLandsThereAndIsRecorded)
{
    const QString name = QStringLiteral("Test Vanilla");
    Server_Card *spell = toStack(name);
    ASSERT_EQ(moveToTable(spell, 1, [](CardToMove &) {}), Response::RespOk);
    EXPECT_NE(onTable(1, name), nullptr);
    EXPECT_EQ(onTable(0, name), nullptr);
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().spellName, name);
    undoOnce();
    EXPECT_EQ(onTable(1, name), nullptr);
    EXPECT_EQ(zoneCount(ZoneNames::STACK, name), 1); // back on the mover's stack
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(ResolveHistoryPermanentTest, TappedPlacementStaysTapped)
{
    const QString name = QStringLiteral("Test Vanilla");
    Server_Card *spell = toStack(name);
    ASSERT_EQ(moveToTable(spell, 0, [](CardToMove &c) { c.set_tapped(true); }), Response::RespOk);
    ASSERT_NE(onTable(0, name), nullptr);
    EXPECT_TRUE(onTable(0, name)->getTapped());
    EXPECT_TRUE(game->hasResolveHistory());
}

TEST_F(ResolveHistoryPermanentTest, FaceDownPlacementStaysFaceDown)
{
    const QString name = QStringLiteral("Test Vanilla");
    Server_Card *spell = toStack(name);
    ASSERT_EQ(moveToTable(spell, 0, [](CardToMove &c) { c.set_face_down(true); }), Response::RespOk);
    ASSERT_NE(onTable(0, name), nullptr);
    EXPECT_TRUE(onTable(0, name)->getFaceDown());
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("a face-down spell"));
    undoOnce();
    EXPECT_EQ(zoneCount(ZoneNames::STACK, name), 1);
}

TEST_F(ResolveHistoryPermanentTest, GridAndFreePlacementAreKept)
{
    const QString name = QStringLiteral("Test Vanilla");
    Server_Card *spell = toStack(name);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(0);
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_target_player_id(0);
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(3);
    cmd->set_y(1);
    CardToMove *card = cmd->mutable_cards_to_move()->add_card();
    card->set_card_id(spell->getId());
    card->set_free_x(250);
    card->set_free_y(750);
    ASSERT_EQ(send(command), Response::RespOk);
    const Server_Card *placed = onTable(0, name);
    ASSERT_NE(placed, nullptr);
    EXPECT_EQ(placed->getX(), 3);
    EXPECT_EQ(placed->getY(), 1);
    EXPECT_EQ(placed->getFreeX(), 250);
    EXPECT_EQ(placed->getFreeY(), 750);
    EXPECT_TRUE(game->hasResolveHistory());
}

TEST_F(ResolveHistoryPermanentTest, CreatureWithAnEnterTriggerGetsExactlyOneRecord)
{
    const QString name = QStringLiteral("Test Etb");
    Server_Card *spell = toStack(name);
    const int before = game->getResolvesRecorded();
    ASSERT_EQ(moveToTable(spell, 0, [](CardToMove &) {}), Response::RespOk);
    EXPECT_EQ(game->getResolvesRecorded() - before, 1);
    EXPECT_EQ(game->lastResolveRecord().spellName, name);
    undoOnce();
    EXPECT_EQ(onTable(0, name), nullptr);
    EXPECT_EQ(zoneCount(ZoneNames::STACK, name), 1);
}
