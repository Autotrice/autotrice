/** @file valid_negated_shares_test.cpp
 *  @brief Q1b: selector properties used negated and shares-with references (65 cards): Q1b: selector properties used
 * negated and shares-with references (65 cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Q1b: `TriggeredCard` names the event's card, so only the entering bear is tapped.
    {"trigger_tapper",
     "Name:Test Trigger Tapper\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigTap\n"
     "SVar:TrigTap:DB$ TapAll | ValidCards$ TriggeredCard\n"},
    // Q1b: the generic `!` negation of the same property: every other creature is tapped instead.
    {"trigger_untapper",
     "Name:Test Trigger Untapper\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigTapRest\n"
     "SVar:TrigTapRest:DB$ TapAll | ValidCards$ Creature.!TriggeredCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Trigger Tapper", "main");
    deck.addCard("Test Trigger Untapper", "main");
    return deck.writeToString_Native().toStdString();
}

class ValidNegatedSharesTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (qstrcmp(from, to) == 0) {
                continue;
            }
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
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

    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(ValidNegatedSharesTest, FirstTurnControlledReadsSummoningSickness)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const rules::ValidSelector plain = rules::ValidSelector::parse("Creature.firstTurnControlled");
    const rules::ValidSelector negated = rules::ValidSelector::parse("Creature.!firstTurnControlled");
    ASSERT_TRUE(plain.isSupported());
    ASSERT_TRUE(negated.isSupported());

    // It just arrived: summoning sick, so not controlled since its controller's turn began.
    ASSERT_TRUE(bear->getSummoningSick());
    rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_TRUE(facts.controlledSinceTurnKnown);
    EXPECT_EQ(plain.matches(facts), rules::Match::No);
    EXPECT_EQ(negated.matches(facts), rules::Match::Yes);

    // Their turn began with it on the battlefield.
    bear->setSummoningSick(false);
    facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_EQ(plain.matches(facts), rules::Match::Yes);
    EXPECT_EQ(negated.matches(facts), rules::Match::No);

    // Off the battlefield the flag is not read: Unknown, never a guess.
    Server_Card *inHand = zone(players[0], ZoneNames::HAND)->getCards().value(0, nullptr);
    if (inHand) {
        facts = serverrules::factsOf(server.library, inHand, true);
        EXPECT_EQ(plain.matches(facts), rules::Match::Unknown);
    }
}

TEST_F(ValidNegatedSharesTest, TriggeredCardPropertyNamesTheTriggersCard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Trigger Tapper"), nullptr);
    Server_Card *bystander = put(players[0], "Test Bear");
    ASSERT_NE(bystander, nullptr);
    game->takeTriggerEvents(); // the setup moves are not the trigger under test

    Server_Card *entering = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(entering, nullptr);
    ASSERT_EQ(moveCmd(players[0], entering, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], triggerOffers(players[0]).first()), Response::RespOk);

    EXPECT_TRUE(entering->getTapped()) << "the entering bear is the trigger's card";
    EXPECT_FALSE(bystander->getTapped()) << "another bear is not the trigger's card";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_FALSE(entering->getTapped());
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "the offer comes back";
}

TEST_F(ValidNegatedSharesTest, NegatedTriggeredCardMatchesEveryOtherCard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Trigger Untapper"), nullptr);
    Server_Card *bystander = put(players[0], "Test Bear");
    ASSERT_NE(bystander, nullptr);
    game->takeTriggerEvents();

    Server_Card *entering = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(entering, nullptr);
    ASSERT_EQ(moveCmd(players[0], entering, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], triggerOffers(players[0]).first()), Response::RespOk);

    EXPECT_FALSE(entering->getTapped()) << "the trigger's card is excluded by !TriggeredCard";
    EXPECT_TRUE(bystander->getTapped()) << "every other creature matches !TriggeredCard";
}

} // namespace
