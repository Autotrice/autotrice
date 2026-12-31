/** @file t8_379_trigger_parameters_game_long_counter_p1_test.cpp
 *  @brief Trigger parameters of the game-long counter: `GameActivationLimit$` counts for the whole game (not per
 *         turn), and `OneOff$ True` spends one trigger of a multi-trigger Effect, not the Effect. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_support_offer_lifecycle.h"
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"game_limit_effect",
     "Name:Test Game Limit Effect\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ Effect | Cost$ 0 | Duration$ Permanent | Triggers$ EffectTrig\n"
     "SVar:EffectTrig:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Command | GameActivationLimit$ 1 | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"one_off_effect",
     "Name:Test One Off Effect\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ Effect | Cost$ 0 | Duration$ Permanent | Triggers$ OneOffTrig,RepeatTrig\n"
     "SVar:OneOffTrig:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Command | OneOff$ True | Execute$ "
     "TrigLife\n"
     "SVar:RepeatTrig:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Command | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Game Limit Effect", "Test One Off Effect"}) {
        for (int i = 0; i < 15; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class GameLongCounterTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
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

    /// Resolves the activated ability that makes the Effect @p name on the battlefield.
    void makeEffect(Server_Card *source)
    {
        ASSERT_NE(source, nullptr);
        ASSERT_EQ(activateCmd(players[0], source, 0), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);
    }

    ResponseContainer rc{0};
};

// Acrobatic Cheerleader / Jet Collector / Pearl Collector / Emerald Collector: "This ability triggers only once" is
// a game-long count. A per-turn ActivationLimit$ would offer again next turn.
TEST_F(GameLongCounterTest, GameActivationLimitIsNotResetByTheNextTurn)
{
    startGame();
    makeEffect(place(players[0], "Test Game Limit Effect", ZoneNames::TABLE));
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    // Already used in this turn.
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    // And the turn epoch changing does not give it back.
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "GameActivationLimit$ 1 lasts the whole game";
}

// The game-long use is recorded on the offer, so taking the offer back (the undo path) returns it.
TEST_F(GameLongCounterTest, WithdrawingTheOfferGivesTheGameLongUseBack)
{
    startGame();
    makeEffect(place(players[0], "Test Game Limit Effect", ZoneNames::TABLE));
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    GameEventStorage ges;
    effectsupport::withdrawOffers(game, {{players[0]->getPlayerId(), triggerOffers(players[0]).first()->getId()}}, ges);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "the withdrawn offer gave the game-long use back";
}

// Elkin Lair: one Effect carries two triggers, one of them `OneOff$ True`. Only that one is spent.
TEST_F(GameLongCounterTest, OneOffSpendsOnlyItsTrigger)
{
    startGame();
    makeEffect(place(players[0], "Test One Off Effect", ZoneNames::TABLE));
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 2) << "both triggers offered";
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 3) << "the one-off trigger is spent, the other still offers";
}

} // namespace
