/**
 * @file trigger_modes_3_test.cpp
 * @brief Mode$ Scry, Surveil, LandPlayed and CounterAddedOnce triggers (TRIGGER-MODES-3).
 *        Made-up cards in Forge syntax plus real-card scenarios (FORGE_CARDSFOLDER; skipped when unset).
 * @ingroup Tests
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

// RNG_Abstract *rng = nullptr; lives in server_test_helpers (defining it here is a duplicate symbol)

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
    {"scry_watcher", "Name:Test Scry Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"scry_num_watcher", "Name:Test Scry Num Watcher\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerCount$ScryNum\n"},
    {"surveil_watcher", "Name:Test Surveil Watcher\nManaCost:2\nTypes:Artifact\n"
                        "T:Mode$ Surveil | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_scry_watcher", "Name:Test Opp Scry Watcher\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ Scry | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"scry", "Name:Test Scry\nManaCost:U\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 1\n"},
    {"surveil", "Name:Test Surveil\nManaCost:B\nTypes:Sorcery\nA:SP$ Surveil | Amount$ 1\n"},
    {"land_watcher", "Name:Test Land Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ LandPlayed | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"exile_land_watcher",
     "Name:Test Exile Land Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ LandPlayed | Origin$ Exile | ValidCard$ Land.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"sa_land_watcher", "Name:Test SA Land Watcher\nManaCost:2\nTypes:Artifact\n"
                        "T:Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.MayPlaySource | TriggerZones$ "
                        "Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"grower", "Name:Test Grower\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ OIL | CounterNum$ 1\n"
               "T:Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
               "Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"anycounter",
     "Name:Test Any Counter\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"putter", "Name:Test Putter\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"you_counter_watcher",
     "Name:Test You Counter Watcher\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidCard$ Creature | ValidSource$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_counter_watcher",
     "Name:Test Opp Counter Watcher\nManaCost:2\nTypes:Enchantment\n"
     "T:Mode$ CounterAddedOnce | ValidCard$ Creature | ValidSource$ Opponent | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The real script of @p file ("f/flamespeaker_adept.txt") from FORGE_CARDSFOLDER, or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"f/flamespeaker_adept.txt", "adept"},
    {"d/dimir_spybug.txt", "spybug"},
    {"d/dirtcowl_wurm.txt", "wurm"},
    {"b/basking_broodscale.txt", "broodscale"},
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("f/flamespeaker_adept.txt").isEmpty()) {                                                            \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Scry Watcher", "Test Scry Num Watcher", "Test Surveil Watcher", "Test Opp Scry Watcher", "Test Scry",
          "Test Surveil", "Test Land Watcher", "Test Exile Land Watcher", "Test SA Land Watcher", "Test Grower",
          "Test Putter", "Test Any Counter", "Test You Counter Watcher", "Test Opp Counter Watcher", "Test Bear",
          "Flamespeaker Adept", "Dimir Spybug", "Dirtcowl Wurm", "Basking Broodscale"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerModes3Test : public ::testing::Test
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
        for (const auto &[file, key] : kRealScripts) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    /// Resolves @p card on the stack and answers an open pick prompt (the scry or surveil) with nothing chosen.
    void resolveAndAnswerLook(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                request = event.GetExtension(Event_PromptRequest::ext);
            }
        }
        ASSERT_NE(request.prompt().prompt_id(), 0u) << "the look asks which cards to move";
        ges.sendToGame(game);
        GameCommand answer;
        answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(request.prompt().prompt_id());
        GameEventStorage done;
        ASSERT_EQ(player->processGameCommand(answer, rc, done), Response::RespOk);
        done.sendToGame(game);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    Response::ResponseCode setCounterCmd(Server_Player *player, Server_Card *card, int counterId, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_id(counterId);
        cmd->set_counter_value(value);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }
};

TEST_F(TriggerModes3Test, ScryOffersScryToTheScryer)
{
    startGame();
    place(players[0], "Test Scry Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Scry", ZoneNames::STACK);
    resolveAndAnswerLook(players[0], spell);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, ScryNumIsReadByTheTriggerAndUndoRestoresTheLife)
{
    startGame();
    place(players[0], "Test Scry Num Watcher", ZoneNames::TABLE);
    const auto life = [&] { return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = life();
    resolveAndAnswerLook(players[0], place(players[0], "Test Scry", ZoneNames::STACK)); // scries one card
    const auto held = offers(players[0]);
    ASSERT_EQ(held.size(), 1) << "the trigger is offered only because TriggerCount$ScryNum is readable";
    ASSERT_EQ(resolveCmd(players[0], held[0]), Response::RespOk);
    EXPECT_EQ(life(), before + 1);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(life(), before);
}

TEST_F(TriggerModes3Test, ScryIsNotSurveil)
{
    startGame();
    place(players[0], "Test Surveil Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Scry", ZoneNames::STACK);
    resolveAndAnswerLook(players[0], spell);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, SurveilOffersSurveil)
{
    startGame();
    place(players[0], "Test Surveil Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Surveil", ZoneNames::STACK);
    resolveAndAnswerLook(players[0], spell);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, OpponentsScryOffersOnlyOpponentWatchers)
{
    startGame();
    place(players[0], "Test Scry Watcher", ZoneNames::TABLE);
    place(players[0], "Test Opp Scry Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[1], "Test Scry", ZoneNames::STACK);
    resolveAndAnswerLook(players[1], spell);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the opponent-scry watcher";
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(TriggerModes3Test, ScryAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Scry Watcher", ZoneNames::TABLE);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, PlayingALandFromHandOffersLandPlayed)
{
    startGame();
    place(players[0], "Test Land Watcher", ZoneNames::TABLE);
    place(players[0], "Test Exile Land Watcher", ZoneNames::TABLE);
    place(players[0], "Test SA Land Watcher", ZoneNames::TABLE);
    Server_Card *land = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1)
        << "the watcher with no Origin$; the exile one and the ValidSA$ one stay quiet";
}

TEST_F(TriggerModes3Test, ANonLandCardIsNotALandPlay)
{
    startGame();
    place(players[0], "Test Land Watcher", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, LandPlayedAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Land Watcher", ZoneNames::TABLE);
    Server_Card *land = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE)) << "manual play still works";
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, AbilityPuttingCountersOffersCounterAddedOnce)
{
    startGame();
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    activateAndResolve(players[0], grower, 0);
    EXPECT_EQ(grower->getCounter(Server_Card::canonicalCounterId("+1/+1")), 2);
    EXPECT_EQ(offers(players[0]).size(), 1) << "one offer however many counters";
}

TEST_F(TriggerModes3Test, OtherCounterKindsDoNotOfferAP1P1Trigger)
{
    startGame();
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    activateAndResolve(players[0], grower, 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, ATypeLessWatcherSeesAnyCounterOnYourCreature)
{
    startGame();
    place(players[0], "Test Any Counter", ZoneNames::TABLE);
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    activateAndResolve(players[0], grower, 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, ManualCounterClicksOfferNothing)
{
    startGame();
    place(players[0], "Test Any Counter", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int id = Server_Card::canonicalCounterId("+1/+1");
    ASSERT_EQ(setCounterCmd(players[0], bear, id, 3), Response::RespOk);
    EXPECT_EQ(bear->getCounter(id), 3);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a hand-set counter is not an effect putting counters on";
    ASSERT_EQ(setCounterCmd(players[0], bear, id, 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, CounterAddedOnceAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Any Counter", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(setCounterCmd(players[0], bear, Server_Card::canonicalCounterId("+1/+1"), 2), Response::RespOk);
    EXPECT_EQ(bear->getCounter(Server_Card::canonicalCounterId("+1/+1")), 2) << "manual play still works";
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, RealFlamespeakerAdeptSeesItsControllersScry)
{
    NEED_SCRIPTS();
    startGame();
    place(players[0], "Flamespeaker Adept", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Scry", ZoneNames::STACK);
    resolveAndAnswerLook(players[0], spell);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, RealFlamespeakerAdeptIgnoresAnOpponentsScry)
{
    NEED_SCRIPTS();
    startGame();
    place(players[0], "Flamespeaker Adept", ZoneNames::TABLE);
    Server_Card *spell = place(players[1], "Test Scry", ZoneNames::STACK);
    resolveAndAnswerLook(players[1], spell);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes3Test, RealDimirSpybugSeesItsControllersSurveil)
{
    NEED_SCRIPTS();
    startGame();
    place(players[0], "Dimir Spybug", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Surveil", ZoneNames::STACK);
    resolveAndAnswerLook(players[0], spell);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, RealDirtcowlWurmSeesOnlyAnOpponentsLand)
{
    NEED_SCRIPTS();
    startGame();
    place(players[0], "Dirtcowl Wurm", ZoneNames::TABLE);
    Server_Card *own = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], own, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "its own controller's land";
    // The turn is player 0's, but the move command does not check whose turn it is: the opponent plays a land.
    Server_Card *theirs = place(players[1], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], theirs, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, RealBaskingBroodscaleSeesItsAdaptCounters)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *scale = place(players[0], "Basking Broodscale", ZoneNames::TABLE);
    activateAndResolve(players[0], scale, 0);
    EXPECT_EQ(scale->getCounter(Server_Card::canonicalCounterId("+1/+1")), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes3Test, CounterAddedOnceValidSourceYouMatchesPutterAndUndoes)
{
    startGame();
    place(players[0], "Test You Counter Watcher", ZoneNames::TABLE);
    Server_Card *ownPutter = place(players[0], "Test Putter", ZoneNames::TABLE);
    Server_Card *oppPutter = place(players[1], "Test Putter", ZoneNames::TABLE);

    activateAndResolve(players[0], ownPutter, 0);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());

    activateAndResolve(players[1], oppPutter, 0);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty()) << "opponent putting counters should not match ValidSource$ You";
}

TEST_F(TriggerModes3Test, CounterAddedOnceValidSourceOpponentMatchesOpponentPutterAndUndoes)
{
    startGame();
    place(players[0], "Test Opp Counter Watcher", ZoneNames::TABLE);
    Server_Card *ownPutter = place(players[0], "Test Putter", ZoneNames::TABLE);
    Server_Card *oppPutter = place(players[1], "Test Putter", ZoneNames::TABLE);

    activateAndResolve(players[0], ownPutter, 0);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty()) << "controller putting counters should not match ValidSource$ Opponent";

    activateAndResolve(players[1], oppPutter, 0);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[1]), Response::RespOk);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

} // namespace
