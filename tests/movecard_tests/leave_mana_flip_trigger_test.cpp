/** @file leave_mana_flip_trigger_test.cpp
 *  @brief Mode$ Sacrificed, TapsForMana and TurnFaceUp triggers (TRIG-MODES).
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

#include <QList>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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
    {"sac_watcher", "Name:Test Sac Watcher\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ Sacrificed | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mine", "Name:Test Mine\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ TapsForMana | ValidCard$ Land | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"morph", "Name:Test Morph\nManaCost:3\nTypes:Creature Illusion\nPT:2/2\n"
              "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sac Watcher", "Test Edict", "Test Bear", "Test Mine", "Test Watcher", "Test Morph"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ModeTriggerTest : public ::testing::Test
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
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    Response::ResponseCode flipCmd(Server_Player *player, Server_Card *card, bool faceDown)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(faceDown);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from hand to graveyard.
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
};

TEST_F(ModeTriggerTest, SacrificeEffectOffersSacrificed)
{
    startGame();
    place(players[0], "Test Sac Watcher", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Edict", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "the creature was sacrificed";
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(ModeTriggerTest, ManualDragToGraveyardIsNotASacrifice)
{
    startGame();
    place(players[0], "Test Sac Watcher", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ModeTriggerTest, SacrificedAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Sac Watcher", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Edict", ZoneNames::STACK);
    resolveCmd(players[0], spell);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ModeTriggerTest, TappingForManaOffersTapsForMana)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::TABLE);
    ASSERT_EQ(tapCmd(players[0], mine), Response::RespOk);
    EXPECT_TRUE(mine->getTapped());
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(ModeTriggerTest, ManualTapIsNotTappedForMana)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::TABLE);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(mine->getId());
    cmd->set_attribute(AttrTapped);
    cmd->set_attr_value("1");
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_TRUE(mine->getTapped());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ModeTriggerTest, TapsForManaAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::TABLE);
    tapCmd(players[0], mine);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ModeTriggerTest, TurningFaceUpOffersTurnFaceUp)
{
    startGame();
    Server_Card *morph = place(players[0], "Test Morph", ZoneNames::TABLE);
    ASSERT_EQ(flipCmd(players[0], morph, true), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "turning face down is not turning face up";
    ASSERT_EQ(flipCmd(players[0], morph, false), Response::RespOk);
    EXPECT_FALSE(morph->getFaceDown());
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(ModeTriggerTest, TurnFaceUpAutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *morph = place(players[0], "Test Morph", ZoneNames::TABLE);
    ASSERT_EQ(flipCmd(players[0], morph, true), Response::RespOk);
    ASSERT_EQ(flipCmd(players[0], morph, false), Response::RespOk);
    EXPECT_FALSE(morph->getFaceDown()) << "manual play still flips";
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
