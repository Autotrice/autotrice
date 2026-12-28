/** @file prowess_test.cpp
 *  @brief K:Prowess expands to a noncreature SpellCast trigger that pumps its card (KW-PROWESS).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"double", "Name:Test Double Prowess\nManaCost:1 R\nTypes:Creature Monk\nPT:1/1\nK:Prowess\nK:Prowess\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Double Prowess", "Monastery Swiftspear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProwessTest : public ::testing::Test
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
    bool haveReal = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile swiftspear(folder + "/m/monastery_swiftspear.txt");
        if (!folder.isEmpty() && swiftspear.open(QIODevice::ReadOnly)) {
            server.library.addScript("swiftspear", QString::fromUtf8(swiftspear.readAll()));
            haveReal = true;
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
                if (cards[index]->getName() != name || from == to) {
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to,
                                   int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    /// Puts @p name on the battlefield through a client move so its P/T is set as in play.
    Server_Card *onTable(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        if (!card || moveCmd(player, card, ZoneNames::HAND, ZoneNames::TABLE) != Response::RespOk) {
            ADD_FAILURE() << "cannot put " << name.toStdString();
            return nullptr;
        }
        return card;
    }

    void send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        send(player, command);
    }

    void resolveOffer(Server_Player *player, Server_Card *offer)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        send(player, command);
    }
};

} // namespace

TEST(ProwessParse, KeywordExpandsToOneTriggerPerInstance)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:X\nTypes:Creature Monk\nPT:1/1\nK:Prowess\nK:Prowess\nK:Flying\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("SpellCast"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidCard")), QStringLiteral("Card.nonCreature"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidActivatingPlayer")), QStringLiteral("You"));
    EXPECT_NE(face.triggers[0].param(QStringLiteral("Execute")), face.triggers[1].param(QStringLiteral("Execute")));
    for (const rules::ScriptAbility &trigger : face.triggers) {
        EXPECT_TRUE(face.svars.contains(trigger.param(QStringLiteral("Execute"))));
    }
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 3);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_FALSE(support.keywordLines[2].parsed);
}

TEST_F(ProwessTest, NoncreatureSpellPumpsAndCreatureSpellDoesNot)
{
    startGame();
    Server_Card *monk = onTable(players[0], "Test Double Prowess");
    ASSERT_NE(monk, nullptr);
    ASSERT_EQ(monk->getPT(), "1/1");

    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature spell does nothing";

    ASSERT_EQ(cast(players[1], "Test Bolt"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's spell does nothing";

    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 2) << "two instances trigger separately";
    resolveOffer(players[0], mine[0]);
    EXPECT_EQ(monk->getPT(), "2/2");
    resolveOffer(players[0], offers(players[0])[0]);
    EXPECT_EQ(monk->getPT(), "3/3");

    game->setActivePlayer(1);
    EXPECT_EQ(monk->getPT(), "1/1") << "reverts at cleanup";
}

TEST_F(ProwessTest, UndoRestoresThePump)
{
    startGame();
    Server_Card *monk = onTable(players[0], "Test Double Prowess");
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    resolveOffer(players[0], offers(players[0])[0]);
    ASSERT_EQ(monk->getPT(), "2/2");
    undoResolve(players[0]);
    EXPECT_EQ(monk->getPT(), "1/1");
    EXPECT_EQ(offers(players[0]).size(), 2) << "the offer is back";
}

TEST_F(ProwessTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *monk = onTable(players[0], "Test Double Prowess");
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(ProwessTest, RealCardMonasterySwiftspear)
{
    if (!haveReal) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *monk = onTable(players[0], "Monastery Swiftspear");
    ASSERT_NE(monk, nullptr);
    ASSERT_EQ(monk->getPT(), "1/2");
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(cast(players[0], "Test Bolt"), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    resolveOffer(players[0], offers(players[0])[0]);
    EXPECT_EQ(monk->getPT(), "2/3");
    undoResolve(players[0]);
    EXPECT_EQ(monk->getPT(), "1/2");
    resolveOffer(players[0], offers(players[0])[0]);
    EXPECT_EQ(monk->getPT(), "2/3");
    game->setActivePlayer(1);
    EXPECT_EQ(monk->getPT(), "1/2");
}
